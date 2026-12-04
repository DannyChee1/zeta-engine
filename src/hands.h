#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "bot.h"

namespace zeta {

using DevCardCounts = std::array<std::uint8_t, kNumDevCardTypes>;

struct WeightedHand {
  DevCardCounts cards{};
  double weight = 0;
};

std::vector<WeightedHand> possible_hands(const PublicView& view);

std::vector<WeightedHand> sample_by_weight(const std::vector<WeightedHand>& hands, int draws, Rng& rng);

State world_with_hand(const PublicView& view, const DevCardCounts& hand);

struct DevCardSwings {
  bool knight_takes_largest_army = false;
  bool road_building_takes_longest_road = false;
};

DevCardSwings dev_card_swings(const State& s, int player);

bool hand_wins_next_turn(const State& s, int player, const DevCardCounts& hand, const DevCardSwings& swings);

}
