#include "hands.h"

#include <algorithm>
#include <bit>
#include <map>
#include <stdexcept>

namespace zeta {
namespace {

double binomial(int n, int k) {
  if (k < 0 || k > n) return 0;
  double result = 1;
  for (int i = 1; i <= k; ++i) result = result * (n - k + i) / i;
  return result;
}

int total_cards(const DevCardCounts& counts) {
  int total = 0;
  for (const int count : counts) total += count;
  return total;
}

void add_hands(const DevCardCounts& pool, int type, int left, double ways, double all_ways, DevCardCounts& hand,
               std::vector<WeightedHand>& out) {
  if (type == kNumDevCardTypes - 1) {
    if (left > pool[type]) return;
    hand[type] = static_cast<std::uint8_t>(left);
    out.push_back({hand, ways * binomial(pool[type], left) / all_ways});
    return;
  }
  for (int take = 0; take <= std::min<int>(left, pool[type]); ++take) {
    hand[type] = static_cast<std::uint8_t>(take);
    add_hands(pool, type + 1, left - take, ways * binomial(pool[type], take), all_ways, hand, out);
  }
}

std::vector<WeightedHand> enumerate_hands(const DevCardCounts& pool, int size) {
  std::vector<WeightedHand> hands;
  DevCardCounts hand{};
  add_hands(pool, 0, size, 1.0, binomial(total_cards(pool), size), hand, hands);
  return hands;
}

int longest_road_with_extra_roads(const State& s, int player, int extra_roads) {
  int best = longest_road(s, player);
  if (extra_roads == 0) return best;
  const EdgeMask placeable = placeable_roads(s, player);
  for (int word = 0; word < 2; ++word)
    for (std::uint64_t left = placeable[word]; left != 0; left &= left - 1) {
      State extended = s;
      extended.toggle_road(player, 64 * word + std::countr_zero(left));
      best = std::max(best, longest_road_with_extra_roads(extended, player, extra_roads - 1));
    }
  return best;
}

}

std::vector<WeightedHand> possible_hands(const PublicView& view) {
  const int opponent = 1 - view.viewer;
  const int visible_vp = view.state.players[opponent].visible_vp;
  std::vector<WeightedHand> hands = enumerate_hands(view.unseen_dev_cards, view.hidden_dev_card_count[opponent]);
  std::erase_if(hands, [&](const WeightedHand& hand) { return visible_vp + hand.cards[kVictoryPoint] >= kVpToWin; });
  if (hands.empty()) throw std::runtime_error("every hand the opponent could hold would already have won");
  double total = 0;
  for (const WeightedHand& hand : hands) total += hand.weight;
  for (WeightedHand& hand : hands) hand.weight /= total;
  return hands;
}

std::vector<WeightedHand> sample_by_weight(const std::vector<WeightedHand>& hands, int draws, Rng& rng) {
  constexpr std::uint64_t kSteps = std::uint64_t{1} << 53;
  std::map<DevCardCounts, int> seen;
  for (int draw = 0; draw < draws; ++draw) {
    double pick = static_cast<double>(rng.below(kSteps)) / static_cast<double>(kSteps);
    const WeightedHand* chosen = &hands.back();
    for (const WeightedHand& hand : hands) {
      if (pick < hand.weight) {
        chosen = &hand;
        break;
      }
      pick -= hand.weight;
    }
    ++seen[chosen->cards];
  }
  std::vector<WeightedHand> sampled;
  for (const auto& [hand, count] : seen) sampled.push_back({hand, static_cast<double>(count) / draws});
  return sampled;
}

State world_with_hand(const PublicView& view, const DevCardCounts& hand) {
  State world = view.state;
  const int opponent = 1 - view.viewer;
  for (int card = 0; card < kNumDevCardTypes; ++card) {
    world.set_dev_deck(card, view.unseen_dev_cards[card] - hand[card]);
    world.set_dev_cards(opponent, card, hand[card]);
  }
  return world;
}

DevCardSwings dev_card_swings(const State& s, int player) {
  const int other = 1 - player;
  DevCardSwings swings;
  const int knights = s.players[player].knights_played + 1;
  const int holder = s.largest_army_holder;
  swings.knight_takes_largest_army = holder != player && knights >= kLargestArmyMinimum &&
                                     (holder == kNoPlayer || knights > s.players[holder].knights_played);
  const int roads_left = kMaxRoads - road_count(s.players[player]);
  if (s.longest_road_holder != player && roads_left > 0) {
    const int length = longest_road_with_extra_roads(s, player, std::min(2, roads_left));
    swings.road_building_takes_longest_road = length >= kLongestRoadMinimum && length > s.players[other].road_length;
  }
  return swings;
}

bool hand_wins_next_turn(const State& s, int player, const DevCardCounts& hand, const DevCardSwings& swings) {
  const int points = s.players[player].visible_vp + hand[kVictoryPoint];
  if (points >= kVpToWin) return true;
  if (points + 2 < kVpToWin) return false;
  return (hand[kKnight] > 0 && swings.knight_takes_largest_army) ||
         (hand[kRoadBuilding] > 0 && swings.road_building_takes_longest_road);
}

}
