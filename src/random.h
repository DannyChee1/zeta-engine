#pragma once

#include <cstddef>
#include <cstdint>
#include <random>
#include <stdexcept>
#include <utility>

#include "actions.h"

namespace zeta {

constexpr std::uint64_t splitmix64(std::uint64_t x) {
  x += 0x9E3779B97F4A7C15ULL;
  x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
  x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
  return x ^ (x >> 31);
}

class Rng {
 public:
  explicit Rng(std::uint64_t seed) : engine_(seed) {}

  std::uint64_t below(std::uint64_t bound) {
    const std::uint64_t rejected_below = (0 - bound) % bound;
    std::uint64_t value = engine_();
    while (value < rejected_below) value = engine_();
    return value % bound;
  }

  template <class Items>
  void shuffle(Items& items) {
    for (std::size_t i = items.size(); i > 1; --i) std::swap(items[i - 1], items[below(i)]);
  }

 private:
  std::mt19937_64 engine_;
};

inline Action sample_outcome(const OutcomeList& outcomes, Rng& rng) {
  std::uint64_t pick = rng.below(outcomes.front().denominator);
  for (const ChanceOutcome& outcome : outcomes) {
    if (pick < outcome.numerator) return outcome.action;
    pick -= outcome.numerator;
  }
  throw std::logic_error("chance outcomes do not add up to their denominator");
}

}
