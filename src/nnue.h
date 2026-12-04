#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "board.h"
#include "nnue_features.h"
#include "state.h"

namespace zeta {

inline constexpr int kNnueWidth = 64;
inline constexpr int kNnueHidden = 64;
inline constexpr int kNnueSecond = 32;
inline constexpr int kNnueActivationOne = 127;

using NnueAccumulator = std::array<std::array<std::int16_t, kNnueWidth>, 2>;

struct NnueQuantizedLayer {
  int inputs = 0;
  int shift = 0;
  std::vector<std::int8_t> weights;
  std::vector<std::int32_t> bias;
};

class NnueModel {
 public:
  explicit NnueModel(const std::string& path);

  const std::int16_t* feature_row(int input) const {
    return feature_weights_.data() + static_cast<std::size_t>(input) * kNnueWidth;
  }
  const std::array<std::int16_t, kNnueWidth>& feature_bias() const { return feature_bias_; }
  double logit(const NnueAccumulator& accumulator, int to_act) const;

 private:
  int accumulator_shift_ = 0;
  std::vector<std::int16_t> feature_weights_;
  std::array<std::int16_t, kNnueWidth> feature_bias_{};
  NnueQuantizedLayer hidden_;
  NnueQuantizedLayer second_;
  std::vector<float> output_weights_;
  float output_bias_ = 0;
};

double nnue_logit_for_side_to_act(const GameConfig& config, const State& s, const NnueModel& model);

}
