#include "nnue.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>

#if defined(__ARM_FEATURE_DOTPROD)
#include <arm_neon.h>
#elif defined(__AVX2__)
#include <immintrin.h>
#endif

#include "json.h"

namespace zeta {
namespace {

constexpr int kInputsCacheEntries = 1 << 14;

constexpr std::array<std::uint64_t, kNumNnueFeatures> kInputKeys = [] {
  std::array<std::uint64_t, kNumNnueFeatures> keys{};
  for (std::uint64_t i = 0; i < keys.size(); ++i) keys[i] = splitmix64(i * 0x9E3779B97F4A7C15ULL);
  return keys;
}();
constexpr std::uint64_t kSeatOneToActKey = 0xd6e8feb86659fd93ULL;

struct DenseLayer {
  int inputs = 0, outputs = 0;
  std::vector<float> weights;
  std::vector<float> bias;
};

std::vector<float> float_rows(const JsonValue& rows, int expected_rows, int expected_columns, const std::string& name) {
  if (static_cast<int>(rows.items().size()) != expected_rows)
    throw std::runtime_error("zeta.json: " + name + " needs " + std::to_string(expected_rows) + " rows");
  std::vector<float> flat;
  flat.reserve(static_cast<std::size_t>(expected_rows) * expected_columns);
  for (const JsonValue& row : rows.items()) {
    if (static_cast<int>(row.items().size()) != expected_columns)
      throw std::runtime_error("zeta.json: " + name + " needs " + std::to_string(expected_columns) + " columns");
    for (const JsonValue& value : row.items()) flat.push_back(static_cast<float>(value.number()));
  }
  return flat;
}

std::vector<float> float_list(const JsonValue& values, int expected_size, const std::string& name) {
  if (static_cast<int>(values.items().size()) != expected_size)
    throw std::runtime_error("zeta.json: " + name + " needs " + std::to_string(expected_size) + " values");
  std::vector<float> flat;
  for (const JsonValue& value : values.items()) flat.push_back(static_cast<float>(value.number()));
  return flat;
}

DenseLayer dense_layer(const JsonValue& layer, int inputs, int outputs, const std::string& name) {
  return {inputs, outputs, float_rows(layer.at("weights"), inputs, outputs, name + " weights"),
          float_list(layer.at("bias"), outputs, name + " bias")};
}

double largest_magnitude(const std::vector<float>& values) {
  double largest = 0;
  for (const float value : values) largest = std::max(largest, std::abs(static_cast<double>(value)));
  return largest;
}

NnueQuantizedLayer quantize_layer(const DenseLayer& layer) {
  constexpr int kMostShift = 20;
  const double most_weight = largest_magnitude(layer.weights), most_bias = largest_magnitude(layer.bias);
  const auto fits = [&](int shift) {
    return std::lround(most_weight * (1 << shift)) <= 127 &&
           most_bias * kNnueActivationOne * (1 << shift) <= double{1 << 30};
  };
  if (!fits(0)) throw std::runtime_error("zeta.json: dense weights too large for int8");
  NnueQuantizedLayer quantized;
  quantized.inputs = layer.inputs;
  while (quantized.shift < kMostShift && fits(quantized.shift + 1)) ++quantized.shift;
  const double scale = 1 << quantized.shift;
  const int outputs = layer.outputs;
  quantized.weights.resize(static_cast<std::size_t>(layer.inputs) * outputs);
  for (int input = 0; input < layer.inputs; ++input)
    for (int output = 0; output < outputs; ++output)
      quantized.weights[(static_cast<std::size_t>(input / 4) * outputs + output) * 4 + input % 4] =
          static_cast<std::int8_t>(std::lround(layer.weights[static_cast<std::size_t>(input) * outputs + output] *
                                               scale));
  for (int output = 0; output < outputs; ++output)
    quantized.bias.push_back(static_cast<std::int32_t>(std::lround(layer.bias[output] * kNnueActivationOne * scale)));
  return quantized;
}

int accumulator_shift(const std::vector<float>& feature_weights, const std::vector<float>& feature_bias) {
  constexpr int kMostShift = 8;
  const std::vector<int> inputs = nnue_used_inputs();
  const auto fits = [&](int shift) {
    const double scale = kNnueActivationOne << shift;
    for (int lane = 0; lane < kNnueWidth; ++lane) {
      double bound = std::abs(std::round(feature_bias[lane] * scale));
      for (const int input : inputs)
        bound += std::abs(std::round(feature_weights[static_cast<std::size_t>(input) * kNnueWidth + lane] * scale));
      if (bound > std::numeric_limits<std::int16_t>::max()) return false;
    }
    return true;
  };
  if (!fits(0)) throw std::runtime_error("zeta.json: feature weights too large for an int16 accumulator");
  int shift = 0;
  while (shift < kMostShift && fits(shift + 1)) ++shift;
  return shift;
}

std::int16_t quantize(float value, double scale) { return static_cast<std::int16_t>(std::lround(value * scale)); }

void clip_accumulator(const std::int16_t* sums, int shift, std::uint8_t* out) {
#if defined(__ARM_FEATURE_DOTPROD)
  const int16x8_t shift_right = vdupq_n_s16(static_cast<std::int16_t>(-shift));
  for (int i = 0; i < kNnueWidth; i += 16) {
    const int16x8_t low = vshlq_s16(vld1q_s16(sums + i), shift_right);
    const int16x8_t high = vshlq_s16(vld1q_s16(sums + i + 8), shift_right);
    vst1q_u8(out + i, vminq_u8(vcombine_u8(vqmovun_s16(low), vqmovun_s16(high)), vdupq_n_u8(kNnueActivationOne)));
  }
#else
  for (int i = 0; i < kNnueWidth; ++i)
    out[i] = static_cast<std::uint8_t>(std::clamp(sums[i] >> shift, 0, kNnueActivationOne));
#endif
}

template <int Inputs>
double output_layer(const std::vector<float>& weights, float bias, const std::uint8_t* in) {
  std::array<float, 4> partial{};
  for (int i = 0; i < Inputs; ++i) partial[i % 4] += weights[i] * in[i];
  return bias + (partial[0] + partial[1]) + (partial[2] + partial[3]);
}

template <int Outputs>
void quantized_layer(const NnueQuantizedLayer& layer, const std::uint8_t* in, std::uint8_t* out) {
#if defined(__ARM_FEATURE_DOTPROD)
  constexpr int kVectors = Outputs / 4;
  int32x4_t sums[kVectors];
  for (int k = 0; k < kVectors; ++k) sums[k] = vld1q_s32(layer.bias.data() + 4 * k);
  const std::int8_t* weights = layer.weights.data();
  for (int first = 0; first < layer.inputs; first += 16) {
    const int8x16_t sixteen = vreinterpretq_s8_u8(vld1q_u8(in + first));
    for (int k = 0; k < kVectors; ++k) sums[k] = vdotq_laneq_s32(sums[k], vld1q_s8(weights + 16 * k), sixteen, 0);
    for (int k = 0; k < kVectors; ++k)
      sums[k] = vdotq_laneq_s32(sums[k], vld1q_s8(weights + 4 * Outputs + 16 * k), sixteen, 1);
    for (int k = 0; k < kVectors; ++k)
      sums[k] = vdotq_laneq_s32(sums[k], vld1q_s8(weights + 8 * Outputs + 16 * k), sixteen, 2);
    for (int k = 0; k < kVectors; ++k)
      sums[k] = vdotq_laneq_s32(sums[k], vld1q_s8(weights + 12 * Outputs + 16 * k), sixteen, 3);
    weights += 16 * Outputs;
  }
  const int32x4_t shift_right = vdupq_n_s32(-layer.shift);
  std::array<std::int32_t, Outputs> clipped;
  for (int k = 0; k < kVectors; ++k)
    vst1q_s32(clipped.data() + 4 * k, vminq_s32(vmaxq_s32(vshlq_s32(sums[k], shift_right), vdupq_n_s32(0)),
                                                vdupq_n_s32(kNnueActivationOne)));
#elif defined(__AVX2__)
  constexpr int kVectors = Outputs / 8;
  __m256i sums[kVectors];
  for (int k = 0; k < kVectors; ++k)
    sums[k] = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(layer.bias.data() + 8 * k));
  const __m256i ones = _mm256_set1_epi16(1);
  const std::int8_t* weights = layer.weights.data();
  for (int group = 0; group < layer.inputs / 4; ++group, weights += 4 * Outputs) {
    std::int32_t four;
    std::memcpy(&four, in + 4 * group, sizeof four);
    const __m256i inputs = _mm256_set1_epi32(four);
    for (int k = 0; k < kVectors; ++k) {
      const __m256i w = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(weights + 32 * k));
      sums[k] = _mm256_add_epi32(sums[k], _mm256_madd_epi16(_mm256_maddubs_epi16(inputs, w), ones));
    }
  }
  const __m128i shift = _mm_cvtsi32_si128(layer.shift);
  std::array<std::int32_t, Outputs> clipped;
  for (int k = 0; k < kVectors; ++k)
    _mm256_storeu_si256(reinterpret_cast<__m256i*>(clipped.data() + 8 * k),
                        _mm256_min_epi32(_mm256_max_epi32(_mm256_sra_epi32(sums[k], shift), _mm256_setzero_si256()),
                                         _mm256_set1_epi32(kNnueActivationOne)));
#else
  std::array<std::int32_t, Outputs> clipped;
  std::ranges::copy(layer.bias, clipped.begin());
  const std::int8_t* weights = layer.weights.data();
  for (int group = 0; group < layer.inputs / 4; ++group, weights += 4 * Outputs)
    for (int output = 0; output < Outputs; ++output)
      for (int j = 0; j < 4; ++j) clipped[output] += weights[4 * output + j] * in[4 * group + j];
  for (int output = 0; output < Outputs; ++output)
    clipped[output] = std::clamp(clipped[output] >> layer.shift, 0, kNnueActivationOne);
#endif
  for (int output = 0; output < Outputs; ++output) out[output] = static_cast<std::uint8_t>(clipped[output]);
}

void accumulate(const NnueModel& model, const NnueFeatureList& removed, const NnueFeatureList& added,
                NnueAccumulator& accumulator) {
  for (int p = 0; p < 2; ++p) {
    std::array<std::int16_t, kNnueWidth> block = accumulator[p];
    for (const int feature : removed) {
      const std::int16_t* row = model.feature_row(nnue_input(feature, p));
      for (int i = 0; i < kNnueWidth; ++i) block[i] = static_cast<std::int16_t>(block[i] - row[i]);
    }
    for (const int feature : added) {
      const std::int16_t* row = model.feature_row(nnue_input(feature, p));
      for (int i = 0; i < kNnueWidth; ++i) block[i] = static_cast<std::int16_t>(block[i] + row[i]);
    }
    accumulator[p] = block;
  }
}

class IncrementalEvaluator {
 public:
  double logit_for_side_to_act(const GameConfig& config, const State& s, const NnueModel& model) {
    if (board_ == config.board) {
      const CachedLogit& cached = cache_[s.hash % cache_.size()];
      if (cached.hash == s.hash && s.hash != 0) return cached.logit;
      nnue_update_input_bits(config, last_, s, bits_, delta_);
      if (delta_.removed.size == 0 && delta_.added.size == 0 && s.to_act == last_.to_act) {
        last_ = s;
        return remember(s, last_logit_);
      }
      for (const int feature : delta_.removed) inputs_hash_ ^= kInputKeys[feature];
      for (const int feature : delta_.added) inputs_hash_ ^= kInputKeys[feature];
    } else {
      nnue_input_bits(config, s, bits_);
      NnueFeatureList features;
      bits_.to_list(features);
      inputs_hash_ = 0;
      for (const int feature : features) inputs_hash_ ^= kInputKeys[feature];
      accumulator_ = {model.feature_bias(), model.feature_bias()};
      accumulate(model, NnueFeatureList{}, features, accumulator_);
      accumulated_ = bits_;
      board_ = config.board;
      cache_.fill(CachedLogit{});
    }
    last_ = s;
    const std::uint64_t key = inputs_hash_ ^ (s.to_act == 1 ? kSeatOneToActKey : 0);
    CachedLogit& known = by_inputs_[key % by_inputs_.size()];
    if (known.hash == key && key != 0) {
      last_logit_ = known.logit;
    } else {
      delta_.removed.clear();
      delta_.added.clear();
      for (int word = 0; word < static_cast<int>(bits_.words.size()); ++word) {
        const std::uint64_t flipped = accumulated_.words[word] ^ bits_.words[word];
        for (std::uint64_t off = flipped & accumulated_.words[word]; off != 0; off &= off - 1)
          delta_.removed.push_back(64 * word + std::countr_zero(off));
        for (std::uint64_t on = flipped & bits_.words[word]; on != 0; on &= on - 1)
          delta_.added.push_back(64 * word + std::countr_zero(on));
      }
      accumulate(model, delta_.removed, delta_.added, accumulator_);
      accumulated_ = bits_;
      last_logit_ = model.logit(accumulator_, s.to_act);
      known = {key, last_logit_};
    }
    return remember(s, last_logit_);
  }

 private:
  struct CachedLogit {
    std::uint64_t hash = 0;
    double logit = 0;
  };

  double remember(const State& s, double logit) {
    cache_[s.hash % cache_.size()] = {s.hash, logit};
    return logit;
  }

  Board board_;
  State last_;
  double last_logit_ = 0;
  NnueInputBits bits_;
  std::uint64_t inputs_hash_ = 0;
  NnueInputBits accumulated_;
  NnueAccumulator accumulator_{};
  NnueFeatureDelta delta_;
  std::array<CachedLogit, 1024> cache_{};
  std::array<CachedLogit, kInputsCacheEntries> by_inputs_{};
};

}

NnueModel::NnueModel(const std::string& path) {
  std::ifstream in(path);
  if (!in) throw std::runtime_error("cannot open " + path + "; run zeta from the folder that holds it");
  std::stringstream text;
  text << in.rdbuf();
  const JsonValue json = JsonValue::parse(text.str());
  if (static_cast<int>(json.at("features").number()) != kNumNnueFeatures ||
      static_cast<int>(json.at("width").number()) != kNnueWidth || json.at("activation").text() != "crelu" ||
      json.at("corrects_base").boolean() || json.at("stacks").items().size() != 1)
    throw std::runtime_error(path + " is not the Zeta network");

  const std::vector<float> feature_weights =
      float_rows(json.at("feature_weights"), kNumNnueFeatures, kNnueWidth, "feature_weights");
  const std::vector<float> feature_bias = float_list(json.at("feature_bias"), kNnueWidth, "feature_bias");
  accumulator_shift_ = accumulator_shift(feature_weights, feature_bias);
  const double accumulator_scale = kNnueActivationOne << accumulator_shift_;
  for (const float weight : feature_weights) feature_weights_.push_back(quantize(weight, accumulator_scale));
  for (int lane = 0; lane < kNnueWidth; ++lane) feature_bias_[lane] = quantize(feature_bias[lane], accumulator_scale);

  const JsonValue& stack = json.at("stacks").items().front();
  hidden_ = quantize_layer(dense_layer(stack.at("hidden"), 2 * kNnueWidth, kNnueHidden, "hidden"));
  second_ = quantize_layer(dense_layer(stack.at("second"), kNnueHidden, kNnueSecond, "second"));
  const DenseLayer output = dense_layer(stack.at("output"), kNnueSecond, 1, "output");
  for (int i = 0; i < kNnueSecond; ++i) output_weights_.push_back(output.weights[i] / kNnueActivationOne);
  output_bias_ = output.bias[0];
}

double NnueModel::logit(const NnueAccumulator& accumulator, int to_act) const {
  alignas(16) std::array<std::uint8_t, 2 * kNnueWidth> input;
  for (int half = 0; half < 2; ++half)
    clip_accumulator(accumulator[half == 0 ? to_act : 1 - to_act].data(), accumulator_shift_,
                     input.data() + half * kNnueWidth);
  alignas(16) std::array<std::uint8_t, kNnueHidden> hidden;
  alignas(16) std::array<std::uint8_t, kNnueSecond> second;
  quantized_layer<kNnueHidden>(hidden_, input.data(), hidden.data());
  quantized_layer<kNnueSecond>(second_, hidden.data(), second.data());
  return output_layer<kNnueSecond>(output_weights_, output_bias_, second.data());
}

double nnue_logit_for_side_to_act(const GameConfig& config, const State& s, const NnueModel& model) {
  thread_local IncrementalEvaluator evaluator;
  return evaluator.logit_for_side_to_act(config, s, model);
}

}
