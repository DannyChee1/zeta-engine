#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <stdexcept>

#include "actions.h"
#include "rules.h"
#include "state.h"

namespace zeta {

inline constexpr int kDiceRefillBelow = 13;
inline constexpr std::uint32_t kRecentRollsMask = 0xFFFFF;

inline int remaining_dice_pairs(const DiceState& dice) {
  int pairs = 0;
  for (const int count : dice.remaining_pairs) pairs += count;
  return pairs;
}

inline void add_dice_outcomes(const DiceState& dice, int roller, OutcomeList& out) {
  const bool refill = remaining_dice_pairs(dice) < kDiceRefillBelow;
  const std::int64_t players_rolled = std::popcount(dice.has_rolled);
  std::int64_t total_sevens = 0;
  for (const int count : dice.sevens) total_sevens += count;
  const std::int64_t streak =
      dice.streak_holder == kNoPlayer ? 0 : (dice.streak_holder == roller ? -2 : 2) * dice.streak_count;

  std::int64_t adjust_numerator = 0, adjust_denominator = 0;
  if (total_sevens < players_rolled || total_sevens == 0) {
    adjust_numerator = std::clamp<std::int64_t>(5 + streak, 0, 10);
    adjust_denominator = 5;
  } else {
    adjust_numerator = std::clamp<std::int64_t>(
        5 * (2 * total_sevens - players_rolled * dice.sevens[roller]) + streak * total_sevens, 0, 10 * total_sevens);
    adjust_denominator = 5 * total_sevens;
  }

  std::array<int, 16> times_recent{};
  for (int slot = 0; slot < 5; ++slot) ++times_recent[(dice.recent_rolls >> (4 * slot)) & 0xF];

  std::array<std::int64_t, 13> weight{};
  std::int64_t sum = 0;
  for (int total = 2; total <= 12; ++total) {
    const std::int64_t pairs = refill ? kStandardDicePairs[total - 2] : dice.remaining_pairs[total - 2];
    const std::int64_t penalty = std::max<std::int64_t>(0, 50 - 17 * times_recent[total]);
    weight[total] = pairs * penalty * (total == 7 ? adjust_numerator : adjust_denominator);
    sum += weight[total];
  }
  for (int total = 2; total <= 12; ++total)
    if (weight[total] > 0)
      out.push_back({Action::dice_total(total), static_cast<std::uint64_t>(weight[total]),
                     static_cast<std::uint64_t>(sum)});
}

inline void record_dice_roll(State& s, int total) {
  const int roller = s.current_player;
  if (remaining_dice_pairs(s.dice) < kDiceRefillBelow)
    for (int t = 2; t <= 12; ++t) s.set_remaining_pairs(t, kStandardDicePairs[t - 2]);
  s.set_remaining_pairs(total, s.dice.remaining_pairs[total - 2] - 1);
  s.set_recent_rolls(((s.dice.recent_rolls << 4) | static_cast<std::uint32_t>(total)) & kRecentRollsMask);
  s.set_has_rolled(s.dice.has_rolled | (1 << roller));
  if (total != 7) return;
  s.set_sevens(roller, s.dice.sevens[roller] + 1);
  s.set_streak(roller, s.dice.streak_holder == roller ? s.dice.streak_count + 1 : 1);
}

inline void chance_outcomes(const State& s, OutcomeList& out) {
  out.clear();
  switch (s.phase) {
    case Phase::DiceRoll:
      add_dice_outcomes(s.dice, s.current_player, out);
      return;
    case Phase::DevCardDraw: {
      std::uint64_t deck_cards = 0;
      for (const int count : s.dev_deck) deck_cards += count;
      for (int c = 0; c < kNumDevCardTypes; ++c)
        if (s.dev_deck[c] > 0) out.push_back({Action::dev_card_drawn(DevCard(c)), s.dev_deck[c], deck_cards});
      return;
    }
    case Phase::Steal: {
      const PlayerState& victim = s.players[s.steal_victim];
      const auto cards = static_cast<std::uint64_t>(hand_size(victim));
      for (int r = 0; r < kNumResources; ++r)
        if (victim.resources[r] > 0) out.push_back({Action::resource_stolen(Resource(r)), victim.resources[r], cards});
      return;
    }
    default:
      throw std::logic_error("chance_outcomes called at a decision or terminal node");
  }
}

}
