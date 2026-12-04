#pragma once

#include <algorithm>
#include <bit>
#include <stdexcept>

#include "actions.h"
#include "board.h"
#include "rules.h"
#include "state.h"

namespace zeta {

enum class NodeType : std::uint8_t { Decision, Chance, Terminal };

inline NodeType node_type(const State& s) {
  switch (s.phase) {
    case Phase::DevCardDraw:
      return s.dev_draw[s.current_player] >= DevDraw::ChosenByPlayer0 ? NodeType::Decision : NodeType::Chance;
    case Phase::DiceRoll:
    case Phase::Steal:
      return NodeType::Chance;
    case Phase::GameOver:
      return NodeType::Terminal;
    default:
      return NodeType::Decision;
  }
}

inline int winner(const State& s) {
  for (int i = 0; i < kNumPlayers; ++i) {
    const int p = (s.current_player + i) % kNumPlayers;
    if (total_vp(s.players[p]) >= kVpToWin) return p;
  }
  throw std::logic_error("game over without a winner");
}

namespace detail {

inline void add_edges(const EdgeMask& edges, Action (*make)(int), ActionList& out) {
  for (int word = 0; word < 2; ++word)
    for (std::uint64_t left = edges[word]; left != 0; left &= left - 1)
      out.push_back(make(64 * word + std::countr_zero(left)));
}

inline void add_dev_card_plays(const State& s, ActionList& out) {
  const int p = s.current_player;
  const auto& cards = s.players[p].dev_cards;
  if (s.dev_cards_played >= 1 || cards[kKnight] + cards[kRoadBuilding] + cards[kYearOfPlenty] + cards[kMonopoly] == 0)
    return;
  if (playable_dev_cards(s, kKnight) > 0) out.push_back(Action::play_knight());
  if (playable_dev_cards(s, kRoadBuilding) > 0 && road_count(s.players[p]) < kMaxRoads &&
      any_edge(placeable_roads(s, p)))
    out.push_back(Action::play_road_building());
  if (playable_dev_cards(s, kYearOfPlenty) > 0) {
    int bank_cards = 0;
    for (const int count : s.bank) bank_cards += count;
    for (int first = 0; first < kNumResources; ++first) {
      if (s.bank[first] == 0) continue;
      if (bank_cards == 1) out.push_back(Action::play_year_of_plenty(Resource(first), kNoResource));
      for (int second = first; second < kNumResources; ++second)
        if (s.bank[second] >= (second == first ? 2 : 1))
          out.push_back(Action::play_year_of_plenty(Resource(first), Resource(second)));
    }
  }
  if (playable_dev_cards(s, kMonopoly) > 0)
    for (int r = 0; r < kNumResources; ++r) out.push_back(Action::play_monopoly(Resource(r)));
}

inline void add_discards(const State& s, ActionList& out) {
  const PlayerState& me = s.players[s.to_act];
  ResourceCounts counts{};
  auto choose = [&](auto&& self, int resource, int remaining) -> void {
    if (resource == kNumResources - 1) {
      if (remaining > me.resources[resource]) return;
      counts[resource] = static_cast<std::uint8_t>(remaining);
      out.push_back(Action::discard(counts));
      return;
    }
    for (int n = std::min<int>(remaining, me.resources[resource]); n >= 0; --n) {
      counts[resource] = static_cast<std::uint8_t>(n);
      self(self, resource + 1, remaining - n);
    }
  };
  choose(choose, 0, hand_size(me) / 2);
}

inline void add_robber_moves(const GameConfig& config, const State& s, ActionList& out) {
  std::uint64_t protected_buildings = 0;
  std::array<std::uint64_t, kNumPlayers> robbable_buildings{};
  for (int p = 0; p < kNumPlayers; ++p) {
    if (protected_by_friendly_robber(s, p))
      protected_buildings |= buildings(s.players[p]);
    else if (p != s.current_player && hand_size(s.players[p]) > 0)
      robbable_buildings[p] = buildings(s.players[p]);
  }

  std::array<std::uint8_t, kNumHexes> hexes{};
  int count = 0;
  for (int h = 0; h < kNumHexes; ++h)
    if (h != s.robber_hex && (kTopology.hex_vertex_mask[h] & protected_buildings) == 0)
      hexes[count++] = static_cast<std::uint8_t>(h);
  if (count == 0) hexes[count++] = static_cast<std::uint8_t>(config.desert_hex);

  for (int i = 0; i < count; ++i) {
    const int hex = hexes[i];
    bool has_victim = false;
    for (int p = 0; p < kNumPlayers; ++p) {
      if ((robbable_buildings[p] & kTopology.hex_vertex_mask[hex]) == 0) continue;
      out.push_back(Action::move_robber(hex, p));
      has_victim = true;
    }
    if (!has_victim) out.push_back(Action::move_robber(hex, kNoPlayer));
  }
}

inline void add_main_actions(const GameConfig& config, const State& s, ActionList& out) {
  const int p = s.current_player;
  const PlayerState& me = s.players[p];

  if (can_afford(me, kRoadCost) && road_count(me) < kMaxRoads)
    add_edges(placeable_roads(s, p), Action::build_road, out);
  if (can_afford(me, kSettlementCost) && std::popcount(me.settlements) < kMaxSettlements) {
    const std::uint64_t taken = all_buildings(s);
    for (std::uint64_t left = road_vertices(me); left != 0; left &= left - 1) {
      const int v = std::countr_zero(left);
      if (settlement_spot_free(taken, v)) out.push_back(Action::build_settlement(v));
    }
  }
  if (can_afford(me, kCityCost) && std::popcount(me.cities) < kMaxCities)
    for (std::uint64_t left = me.settlements; left != 0; left &= left - 1)
      out.push_back(Action::build_city(std::countr_zero(left)));
  int deck_cards = 0;
  for (const int count : s.dev_deck) deck_cards += count;
  if (can_afford(me, kDevCardCost) && deck_cards > s.reserved_dev_cards) out.push_back(Action::buy_dev_card());

  add_dev_card_plays(s, out);

  for (int give = 0; give < kNumResources; ++give) {
    if (me.resources[give] < trade_ratio(config, me, give)) continue;
    for (int get = 0; get < kNumResources; ++get)
      if (get != give && s.bank[get] > 0) out.push_back(Action::trade(Resource(give), Resource(get)));
  }
  out.push_back(Action::end_turn());
}

}

inline void legal_actions(const GameConfig& config, const State& s, ActionList& out) {
  out.clear();
  switch (s.phase) {
    case Phase::SetupSettlement: {
      const std::uint64_t taken = all_buildings(s);
      for (int v = 0; v < kNumVertices; ++v)
        if (settlement_spot_free(taken, v)) out.push_back(Action::place_settlement(v));
      return;
    }
    case Phase::SetupRoad:
      for (const int e : kTopology.vertex_edges[s.setup_vertex])
        if (!road_taken(s, e)) out.push_back(Action::place_road(e));
      return;
    case Phase::PreRoll:
      out.push_back(Action::roll());
      detail::add_dev_card_plays(s, out);
      return;
    case Phase::Discard:
      detail::add_discards(s, out);
      return;
    case Phase::MoveRobber:
      detail::add_robber_moves(config, s, out);
      return;
    case Phase::Main:
      detail::add_main_actions(config, s, out);
      return;
    case Phase::RoadBuilding:
      detail::add_edges(placeable_roads(s, s.current_player), Action::place_road, out);
      return;
    case Phase::DevCardDraw:
      for (int c = 0; c < kNumDevCardTypes; ++c)
        if (s.dev_deck[c] > 0) out.push_back(Action::dev_card_drawn(DevCard(c)));
      return;
    default:
      throw std::logic_error("legal_actions called at a chance or terminal node");
  }
}

}
