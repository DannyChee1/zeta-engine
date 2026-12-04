#pragma once

#include <algorithm>
#include <array>
#include <bit>

#include "actions.h"
#include "board.h"
#include "chance.h"
#include "movegen.h"
#include "rules.h"
#include "state.h"

namespace zeta {
namespace detail {

inline void bank_to_player(State& s, int player, int resource, int amount) {
  s.set_bank(resource, s.bank[resource] - amount);
  s.set_resource(player, resource, s.players[player].resources[resource] + amount);
}

inline void pay(State& s, int player, const ResourceCounts& cost) {
  for (int r = 0; r < kNumResources; ++r) bank_to_player(s, player, r, -cost[r]);
}

inline void return_to_turn(State& s) {
  s.set_phase(s.rolled ? Phase::Main : Phase::PreRoll);
  s.set_to_act(s.current_player);
}

inline void start_robber(State& s) {
  s.set_phase(Phase::MoveRobber);
  s.set_to_act(s.current_player);
}

inline int next_pending_discard(const State& s) {
  for (int i = 0; i < kNumPlayers; ++i) {
    const int p = (s.current_player + i) % kNumPlayers;
    if ((s.pending_discards >> p) & 1) return p;
  }
  return kNoPlayer;
}

inline void update_longest_road(State& s, int previous_holder_length) {
  int longest = 0, players_at_longest = 0, leader = kNoPlayer;
  for (int p = 0; p < kNumPlayers; ++p) {
    const int length = s.players[p].road_length;
    if (length > longest) {
      longest = length;
      players_at_longest = 1;
      leader = p;
    } else if (length == longest) {
      ++players_at_longest;
    }
  }
  const int holder = s.longest_road_holder;
  int new_holder = longest >= kLongestRoadMinimum && players_at_longest == 1 ? leader : kNoPlayer;
  if (holder != kNoPlayer) {
    const int holder_length = s.players[holder].road_length;
    if (holder_length >= previous_holder_length)
      new_holder = longest > holder_length ? leader : holder;
    else if (holder_length == longest && longest >= kLongestRoadMinimum)
      new_holder = holder;
  }
  if (new_holder == holder) return;
  if (holder != kNoPlayer) s.players[holder].visible_vp -= 2;
  if (new_holder != kNoPlayer) s.players[new_holder].visible_vp += 2;
  s.set_longest_road_holder(new_holder);
}

inline void refresh_road_lengths(State& s, unsigned players) {
  const int holder = s.longest_road_holder;
  const int previous_holder_length = holder == kNoPlayer ? 0 : s.players[holder].road_length;
  for (int p = 0; p < kNumPlayers; ++p)
    if ((players >> p) & 1) s.players[p].road_length = static_cast<std::uint8_t>(longest_road(s, p));
  update_longest_road(s, previous_holder_length);
}

inline void update_largest_army(State& s, int player) {
  const int holder = s.largest_army_holder;
  const int knights = s.players[player].knights_played;
  if (holder == player || knights < kLargestArmyMinimum) return;
  if (holder != kNoPlayer && knights <= s.players[holder].knights_played) return;
  if (holder != kNoPlayer) s.players[holder].visible_vp -= 2;
  s.players[player].visible_vp += 2;
  s.set_largest_army_holder(player);
}

inline void place_road_piece(State& s, int player, int edge) {
  const int holder = s.longest_road_holder;
  const int previous_holder_length = holder == kNoPlayer ? 0 : s.players[holder].road_length;
  s.toggle_road(player, edge);
  s.players[player].road_length =
      static_cast<std::uint8_t>(longest_road_with_new_road(s, player, edge, s.players[player].road_length));
  update_longest_road(s, previous_holder_length);
}

inline void place_settlement_piece(State& s, int player, int vertex) {
  s.toggle_settlement(player, vertex);
  s.players[player].visible_vp += 1;
  unsigned split = 0;
  for (int q = 0; q < kNumPlayers; ++q)
    if (q != player && roads_at(s.players[q], vertex) >= 2) split |= 1u << q;
  if (split != 0) refresh_road_lengths(s, split);
}

inline void finish_setup_placement(State& s) {
  int placed = 0;
  for (const PlayerState& player : s.players) placed += road_count(player);
  s.set_setup_vertex(kNoVertex);
  if (placed < 2 * kNumPlayers) {
    const int next = placed < kNumPlayers ? placed : 2 * kNumPlayers - 1 - placed;
    s.set_current_player(next);
    s.set_to_act(next);
    s.set_phase(Phase::SetupSettlement);
  } else {
    s.set_current_player(0);
    s.set_to_act(0);
    s.set_phase(Phase::PreRoll);
  }
}

inline void produce(const GameConfig& config, State& s, int dice_total) {
  std::array<std::array<int, kNumResources>, kNumPlayers> owed{};
  for (const int h : config.hexes_with_number[dice_total]) {
    if (h == s.robber_hex) continue;
    const int resource = config.board.hex_resource[h];
    const std::uint64_t corners = kTopology.hex_vertex_mask[h];
    for (int p = 0; p < kNumPlayers; ++p)
      owed[p][resource] +=
          std::popcount(s.players[p].settlements & corners) + 2 * std::popcount(s.players[p].cities & corners);
  }
  for (int r = 0; r < kNumResources; ++r) {
    int total_owed = 0, recipients = 0, recipient = 0;
    for (int p = 0; p < kNumPlayers; ++p) {
      if (owed[p][r] == 0) continue;
      total_owed += owed[p][r];
      ++recipients;
      recipient = p;
    }
    if (total_owed == 0) continue;
    if (total_owed <= s.bank[r]) {
      for (int p = 0; p < kNumPlayers; ++p)
        if (owed[p][r] > 0) bank_to_player(s, p, r, owed[p][r]);
    } else if (recipients == 1) {
      bank_to_player(s, recipient, r, s.bank[r]);
    }
  }
}

inline void resolve_dice_total(const GameConfig& config, State& s, int dice_total) {
  record_dice_roll(s, dice_total);
  s.set_rolled(true);
  if (dice_total != 7) {
    produce(config, s, dice_total);
    s.set_phase(Phase::Main);
    return;
  }
  unsigned pending = 0;
  for (int p = 0; p < kNumPlayers; ++p)
    if (hand_size(s.players[p]) > kMostCardsKeptOnSeven) pending |= 1u << p;
  s.set_pending_discards(static_cast<int>(pending));
  if (pending == 0) {
    start_robber(s);
    return;
  }
  s.set_phase(Phase::Discard);
  s.set_to_act(next_pending_discard(s));
}

inline void draw_dev_card(State& s, int player) {
  const DevDraw rule = s.dev_draw[player];
  if (rule == DevDraw::Chance || rule >= DevDraw::ChosenByPlayer0) {
    s.set_phase(Phase::DevCardDraw);
    if (rule != DevDraw::Chance) s.set_to_act(static_cast<int>(rule) - static_cast<int>(DevDraw::ChosenByPlayer0));
    return;
  }
  s.set_reserved_dev_cards(s.reserved_dev_cards + 1);
  if (rule == DevDraw::Worthless) return;
  for (int c = 0; c < kNumDevCardTypes; ++c) {
    if (s.players[player].dev_cards[c] >= s.dev_deck[c]) continue;
    s.set_dev_cards(player, c, s.players[player].dev_cards[c] + 1);
    s.set_bought_this_turn(c, s.bought_this_turn[c] + 1);
  }
}

inline void use_dev_card(State& s, DevCard card) {
  const int p = s.current_player;
  s.set_dev_cards(p, card, s.players[p].dev_cards[card] - 1);
  s.set_dev_cards_played(s.dev_cards_played + 1);
}

inline void check_for_winner(State& s) {
  if (s.phase == Phase::GameOver) return;
  if (total_vp(s.players[s.current_player]) >= kVpToWin) s.set_phase(Phase::GameOver);
}

}

inline void apply(const GameConfig& config, State& s, Action action) {
  const int p = s.to_act;
  switch (action.type()) {
    case ActionType::PlaceSettlement: {
      const int v = action.vertex();
      detail::place_settlement_piece(s, p, v);
      if (std::popcount(s.players[p].settlements) == 2)
        for (const int h : kTopology.vertex_hexes[v])
          if (config.board.hex_resource[h] != kNoResource) detail::bank_to_player(s, p, config.board.hex_resource[h], 1);
      s.set_setup_vertex(v);
      s.set_phase(Phase::SetupRoad);
      break;
    }
    case ActionType::PlaceRoad:
      detail::place_road_piece(s, p, action.edge());
      if (s.phase == Phase::SetupRoad) {
        detail::finish_setup_placement(s);
        break;
      }
      s.set_free_roads(s.free_roads - 1);
      if (s.free_roads == 0 || road_count(s.players[p]) >= kMaxRoads || !any_edge(placeable_roads(s, p))) {
        s.set_free_roads(0);
        detail::return_to_turn(s);
      }
      break;
    case ActionType::Roll:
      s.set_phase(Phase::DiceRoll);
      break;
    case ActionType::BuildRoad:
      detail::pay(s, p, kRoadCost);
      detail::place_road_piece(s, p, action.edge());
      break;
    case ActionType::BuildSettlement:
      detail::pay(s, p, kSettlementCost);
      detail::place_settlement_piece(s, p, action.vertex());
      break;
    case ActionType::BuildCity:
      detail::pay(s, p, kCityCost);
      s.toggle_settlement(p, action.vertex());
      s.toggle_city(p, action.vertex());
      s.players[p].visible_vp += 1;
      break;
    case ActionType::BuyDevCard:
      detail::pay(s, p, kDevCardCost);
      detail::draw_dev_card(s, p);
      break;
    case ActionType::PlayKnight:
      detail::use_dev_card(s, kKnight);
      s.set_knights_played(p, s.players[p].knights_played + 1);
      detail::update_largest_army(s, p);
      detail::start_robber(s);
      break;
    case ActionType::PlayRoadBuilding:
      detail::use_dev_card(s, kRoadBuilding);
      s.set_free_roads(std::min(2, kMaxRoads - road_count(s.players[p])));
      s.set_phase(Phase::RoadBuilding);
      break;
    case ActionType::PlayYearOfPlenty:
      detail::use_dev_card(s, kYearOfPlenty);
      detail::bank_to_player(s, p, action.resource(), 1);
      if (action.second_resource() != kNoResource) detail::bank_to_player(s, p, action.second_resource(), 1);
      break;
    case ActionType::PlayMonopoly: {
      detail::use_dev_card(s, kMonopoly);
      const int r = action.resource();
      for (int q = 0; q < kNumPlayers; ++q) {
        if (q == p) continue;
        const int taken = s.players[q].resources[r];
        s.set_resource(q, r, 0);
        s.set_resource(p, r, s.players[p].resources[r] + taken);
      }
      break;
    }
    case ActionType::MoveRobber:
      s.set_robber_hex(action.hex());
      if (action.victim() == kNoPlayer) {
        detail::return_to_turn(s);
      } else {
        s.set_steal_victim(action.victim());
        s.set_phase(Phase::Steal);
      }
      break;
    case ActionType::Discard: {
      for (int r = 0; r < kNumResources; ++r) detail::bank_to_player(s, p, r, -action.discard_count(r));
      s.set_pending_discards(s.pending_discards & ~(1u << p));
      if (s.pending_discards == 0)
        detail::start_robber(s);
      else
        s.set_to_act(detail::next_pending_discard(s));
      break;
    }
    case ActionType::Trade:
      detail::bank_to_player(s, p, action.give(), -trade_ratio(config, s.players[p], action.give()));
      detail::bank_to_player(s, p, action.get(), 1);
      break;
    case ActionType::EndTurn: {
      for (int c = 0; c < kNumDevCardTypes; ++c) s.set_bought_this_turn(c, 0);
      s.set_dev_cards_played(0);
      s.set_rolled(false);
      const int next = (s.current_player + 1) % kNumPlayers;
      s.set_current_player(next);
      s.set_to_act(next);
      s.set_phase(Phase::PreRoll);
      break;
    }
    case ActionType::DiceTotal:
      detail::resolve_dice_total(config, s, action.dice_total());
      break;
    case ActionType::DevCardDrawn: {
      const DevCard card = action.dev_card();
      s.set_dev_deck(card, s.dev_deck[card] - 1);
      s.set_dev_cards(s.current_player, card, s.players[s.current_player].dev_cards[card] + 1);
      s.set_bought_this_turn(card, s.bought_this_turn[card] + 1);
      s.set_phase(Phase::Main);
      s.set_to_act(s.current_player);
      break;
    }
    case ActionType::ResourceStolen: {
      const int r = action.resource();
      const int victim = s.steal_victim;
      s.set_resource(victim, r, s.players[victim].resources[r] - 1);
      s.set_resource(p, r, s.players[p].resources[r] + 1);
      s.set_steal_victim(kNoPlayer);
      detail::return_to_turn(s);
      break;
    }
  }
  detail::check_for_winner(s);
}

}
