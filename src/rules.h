#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstdlib>

#include "board.h"
#include "state.h"
#include "topology.h"
#include "types.h"

namespace zeta {

inline constexpr int kVpToWin = 15;
inline constexpr int kMostCardsKeptOnSeven = 9;
inline constexpr int kFriendlyRobberProtectsUpToVisibleVp = 2;
inline constexpr int kBankPerResource = 19;
inline constexpr std::array<std::uint8_t, kNumDevCardTypes> kDevDeck{14, 5, 2, 2, 2};

inline constexpr int kMaxRoads = 15;
inline constexpr int kMaxSettlements = 5;
inline constexpr int kMaxCities = 4;
inline constexpr int kLongestRoadMinimum = 5;
inline constexpr int kLargestArmyMinimum = 3;

using ResourceCounts = std::array<std::uint8_t, kNumResources>;
inline constexpr ResourceCounts kRoadCost{1, 1, 0, 0, 0};
inline constexpr ResourceCounts kSettlementCost{1, 1, 1, 1, 0};
inline constexpr ResourceCounts kCityCost{0, 0, 0, 2, 3};
inline constexpr ResourceCounts kDevCardCost{0, 0, 1, 1, 1};

constexpr std::uint64_t bit(int index) { return std::uint64_t{1} << index; }
constexpr bool has_bit(std::uint64_t mask, int index) { return (mask >> index) & 1; }

inline int pips(int number) { return number == 0 ? 0 : 6 - std::abs(7 - number); }

inline bool has_road(const PlayerState& player, int edge) { return has_bit(player.roads[edge >> 6], edge & 63); }
inline int road_count(const PlayerState& player) {
  return std::popcount(player.roads[0]) + std::popcount(player.roads[1]);
}
inline std::uint64_t buildings(const PlayerState& player) { return player.settlements | player.cities; }
inline int total_vp(const PlayerState& player) { return player.visible_vp + player.dev_cards[kVictoryPoint]; }

inline int hand_size(const PlayerState& player) {
  int cards = 0;
  for (const int count : player.resources) cards += count;
  return cards;
}

inline bool can_afford(const PlayerState& player, const ResourceCounts& cost) {
  for (int r = 0; r < kNumResources; ++r)
    if (player.resources[r] < cost[r]) return false;
  return true;
}

inline int trade_ratio(const GameConfig& config, const PlayerState& player, int give) {
  const std::uint64_t mine = buildings(player);
  if (mine & config.two_to_one_port_vertices[give]) return 2;
  if (mine & config.three_to_one_port_vertices) return 3;
  return 4;
}

inline std::uint64_t all_buildings(const State& s) {
  std::uint64_t taken = 0;
  for (const PlayerState& player : s.players) taken |= buildings(player);
  return taken;
}

inline bool road_taken(const State& s, int edge) {
  for (const PlayerState& player : s.players)
    if (has_road(player, edge)) return true;
  return false;
}

using EdgeMask = std::array<std::uint64_t, 2>;

inline bool any_edge(const EdgeMask& edges) { return (edges[0] | edges[1]) != 0; }

inline bool settlement_spot_free(std::uint64_t taken, int vertex) {
  return (taken & kTopology.vertex_and_neighbors_mask[vertex]) == 0;
}

inline std::uint64_t free_settlement_spots(const State& s) {
  std::uint64_t no_settlement = 0;
  for (std::uint64_t taken = all_buildings(s); taken != 0; taken &= taken - 1)
    no_settlement |= kTopology.vertex_and_neighbors_mask[std::countr_zero(taken)];
  return ~no_settlement & ((std::uint64_t{1} << kNumVertices) - 1);
}

inline int roads_at(const PlayerState& player, int vertex) {
  const EdgeMask& edges = kTopology.vertex_edge_mask[vertex];
  return std::popcount(player.roads[0] & edges[0]) + std::popcount(player.roads[1] & edges[1]);
}

inline std::uint64_t road_vertices(const PlayerState& player) {
  std::uint64_t vertices = 0;
  for (int word = 0; word < 2; ++word)
    for (std::uint64_t left = player.roads[word]; left != 0; left &= left - 1) {
      const auto [a, b] = kTopology.edge_vertices[64 * word + std::countr_zero(left)];
      vertices |= bit(a) | bit(b);
    }
  return vertices;
}

inline EdgeMask placeable_roads(const State& s, int player) {
  const PlayerState& me = s.players[player];
  EdgeMask taken{};
  for (const PlayerState& other : s.players) {
    taken[0] |= other.roads[0];
    taken[1] |= other.roads[1];
  }
  const std::uint64_t blocked = all_buildings(s) & ~buildings(me);
  EdgeMask reachable{};
  for (std::uint64_t left = buildings(me) | (road_vertices(me) & ~blocked); left != 0; left &= left - 1) {
    const EdgeMask& edges = kTopology.vertex_edge_mask[std::countr_zero(left)];
    reachable[0] |= edges[0];
    reachable[1] |= edges[1];
  }
  return {reachable[0] & ~taken[0], reachable[1] & ~taken[1]};
}

namespace detail {

class RoadTrails {
 public:
  RoadTrails(const EdgeMask& roads, std::uint64_t blocked) : blocked_(blocked) {
    index_.fill(0xFF);
    int count = 0;
    for (int word = 0; word < 2; ++word)
      for (std::uint64_t left = roads[word]; left != 0; left &= left - 1)
        index_[64 * word + std::countr_zero(left)] = static_cast<std::uint8_t>(count++);
  }

  int longest_from(int start) const {
    int best = 0;
    extend(start, 0u, 0, best);
    return best;
  }

 private:
  void extend(int vertex, std::uint32_t used, int length, int& best) const {
    best = std::max(best, length);
    if (length > 0 && has_bit(blocked_, vertex)) return;
    for (const int e : kTopology.vertex_edges[vertex]) {
      const int i = index_[e];
      if (i == 0xFF || ((used >> i) & 1)) continue;
      const auto [a, b] = kTopology.edge_vertices[e];
      extend(a == vertex ? b : a, used | (1u << i), length + 1, best);
    }
  }

  std::array<std::uint8_t, kNumEdges> index_;
  std::uint64_t blocked_;
};

inline bool linked_by_roads(const EdgeMask& roads, std::uint64_t blocked, int from, int to) {
  std::uint64_t reached = bit(from), frontier = bit(from);
  while (frontier != 0) {
    std::uint64_t next = 0;
    for (std::uint64_t left = frontier & ~blocked; left != 0; left &= left - 1) {
      const int v = std::countr_zero(left);
      const EdgeMask& edges = kTopology.vertex_edge_mask[v];
      for (int word = 0; word < 2; ++word)
        for (std::uint64_t own = roads[word] & edges[word]; own != 0; own &= own - 1) {
          const auto [a, b] = kTopology.edge_vertices[64 * word + std::countr_zero(own)];
          next |= bit(a == v ? b : a);
        }
    }
    frontier = next & ~reached;
    reached |= frontier;
  }
  return has_bit(reached, to);
}

}

inline int longest_road(const State& s, int player) {
  const PlayerState& me = s.players[player];
  const std::uint64_t blocked = all_buildings(s) & ~buildings(me);
  std::array<std::uint8_t, kNumVertices> degree{};
  std::array<std::uint8_t, kNumVertices> parent{};
  auto root = [&](int v) {
    while (parent[v] != v) {
      parent[v] = parent[parent[v]];
      v = parent[v];
    }
    return v;
  };
  std::uint64_t touched = 0;
  for (int word = 0; word < 2; ++word)
    for (std::uint64_t left = me.roads[word]; left != 0; left &= left - 1) {
      const auto [a, b] = kTopology.edge_vertices[64 * word + std::countr_zero(left)];
      for (const int v : {static_cast<int>(a), static_cast<int>(b)}) {
        if (!has_bit(touched, v)) parent[v] = static_cast<std::uint8_t>(v);
        touched |= bit(v);
        ++degree[v];
      }
      parent[root(a)] = static_cast<std::uint8_t>(root(b));
    }

  std::uint64_t starts = 0, covered_roots = 0;
  for (std::uint64_t left = touched; left != 0; left &= left - 1) {
    const int v = std::countr_zero(left);
    if ((degree[v] & 1) || has_bit(blocked, v)) {
      starts |= bit(v);
      covered_roots |= bit(root(v));
    }
  }
  for (std::uint64_t left = touched; left != 0; left &= left - 1) {
    const int v = std::countr_zero(left);
    if (has_bit(covered_roots, root(v))) continue;
    starts |= bit(v);
    covered_roots |= bit(root(v));
  }

  const detail::RoadTrails trails(me.roads, blocked);
  int best = 0;
  for (; starts != 0; starts &= starts - 1) best = std::max(best, trails.longest_from(std::countr_zero(starts)));
  return best;
}

inline int longest_road_with_new_road(const State& s, int player, int new_road, int length_before) {
  const PlayerState& me = s.players[player];
  const std::uint64_t blocked = all_buildings(s) & ~buildings(me);
  EdgeMask others = me.roads;
  others[new_road >> 6] &= ~bit(new_road & 63);
  const auto [a, b] = kTopology.edge_vertices[new_road];
  const bool a_open = !has_bit(blocked, a), b_open = !has_bit(blocked, b);
  if (a_open && b_open && detail::linked_by_roads(others, blocked, a, b)) return longest_road(s, player);
  const detail::RoadTrails trails(others, blocked);
  const int through = 1 + (a_open ? trails.longest_from(a) : 0) + (b_open ? trails.longest_from(b) : 0);
  return std::max(length_before, through);
}

inline int playable_dev_cards(const State& s, DevCard card) {
  if (s.dev_cards_played >= 1) return 0;
  return s.players[s.current_player].dev_cards[card] - s.bought_this_turn[card];
}

inline bool protected_by_friendly_robber(const State& s, int player) {
  return s.players[player].visible_vp <= kFriendlyRobberProtectsUpToVisibleVp;
}

inline State initial_state(const GameConfig& config) {
  State s;
  s.bank.fill(kBankPerResource);
  s.dev_deck = kDevDeck;
  s.robber_hex = static_cast<std::uint8_t>(config.desert_hex);
  s.hash = compute_hash(s);
  return s;
}

}
