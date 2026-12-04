#pragma once

#include <array>
#include <bit>
#include <cstdint>

#include "random.h"
#include "types.h"

namespace zeta {

enum class Phase : std::uint8_t {
  SetupSettlement,
  SetupRoad,
  PreRoll,
  DiceRoll,
  Discard,
  MoveRobber,
  Steal,
  Main,
  DevCardDraw,
  RoadBuilding,
  GameOver,
};

struct PlayerState {
  std::uint64_t settlements = 0;
  std::uint64_t cities = 0;
  std::array<std::uint64_t, 2> roads{};
  std::array<std::uint8_t, kNumResources> resources{};
  std::array<std::uint8_t, kNumDevCardTypes> dev_cards{};
  std::uint8_t knights_played = 0;
  std::uint8_t visible_vp = 0;
  std::uint8_t road_length = 0;
};

enum class DevDraw : std::uint8_t {
  Chance,
  Worthless,
  OneOfEach,
  ChosenByPlayer0,
};

inline constexpr DevDraw dev_draw_chosen_by(int player) {
  return static_cast<DevDraw>(static_cast<int>(DevDraw::ChosenByPlayer0) + player);
}

inline constexpr std::array<std::uint8_t, 11> kStandardDicePairs{1, 2, 3, 4, 5, 6, 5, 4, 3, 2, 1};

struct DiceState {
  std::array<std::uint8_t, 11> remaining_pairs = kStandardDicePairs;
  std::uint32_t recent_rolls = 0;
  std::array<std::uint16_t, kNumPlayers> sevens{};
  std::uint8_t has_rolled = 0;
  std::uint8_t streak_holder = kNoPlayer;
  std::uint8_t streak_count = 0;
};

enum class HashFeature : std::uint8_t {
  Settlement,
  City,
  Road,
  Resource,
  DevCards,
  KnightsPlayed,
  Bank,
  DevDeck,
  BoughtThisTurn,
  Phase,
  CurrentPlayer,
  ToAct,
  RobberHex,
  Rolled,
  DevCardsPlayed,
  LongestRoadHolder,
  LargestArmyHolder,
  PendingDiscards,
  FreeRoads,
  SetupVertex,
  StealVictim,
  RemainingPairs,
  RecentRolls,
  Sevens,
  HasRolled,
  StreakHolder,
  StreakCount,
  DevDraw,
  ReservedDevCards,
};

constexpr std::uint64_t zobrist_key(HashFeature feature, int index, std::uint32_t value) {
  return splitmix64(static_cast<std::uint64_t>(feature) << 56 ^ static_cast<std::uint64_t>(index) << 32 ^ value);
}

struct State {
  std::array<PlayerState, kNumPlayers> players{};
  std::uint64_t hash = 0;
  DiceState dice{};
  std::array<std::uint8_t, kNumResources> bank{};
  std::array<std::uint8_t, kNumDevCardTypes> dev_deck{};
  std::array<std::uint8_t, kNumDevCardTypes> bought_this_turn{};
  Phase phase = Phase::SetupSettlement;
  std::uint8_t current_player = 0;
  std::uint8_t to_act = 0;
  std::uint8_t robber_hex = 0;
  bool rolled = false;
  std::uint8_t dev_cards_played = 0;
  std::uint8_t longest_road_holder = kNoPlayer;
  std::uint8_t largest_army_holder = kNoPlayer;
  std::uint8_t pending_discards = 0;
  std::uint8_t free_roads = 0;
  std::uint8_t setup_vertex = kNoVertex;
  std::uint8_t steal_victim = kNoPlayer;
  std::uint8_t reserved_dev_cards = 0;
  std::array<DevDraw, kNumPlayers> dev_draw{};

  void toggle_settlement(int player, int vertex) {
    toggle_bit(HashFeature::Settlement, player, players[player].settlements, vertex, vertex);
  }
  void toggle_city(int player, int vertex) {
    toggle_bit(HashFeature::City, player, players[player].cities, vertex, vertex);
  }
  void toggle_road(int player, int edge) {
    toggle_bit(HashFeature::Road, player, players[player].roads[edge >> 6], edge & 63, edge);
  }
  void set_resource(int player, int resource, int count) {
    replace(HashFeature::Resource, player * 8 + resource, players[player].resources[resource], u8(count));
  }
  void set_dev_cards(int player, int card, int count) {
    replace(HashFeature::DevCards, player * 8 + card, players[player].dev_cards[card], u8(count));
  }
  void set_knights_played(int player, int count) {
    replace(HashFeature::KnightsPlayed, player, players[player].knights_played, u8(count));
  }
  void set_bank(int resource, int count) { replace(HashFeature::Bank, resource, bank[resource], u8(count)); }
  void set_dev_deck(int card, int count) { replace(HashFeature::DevDeck, card, dev_deck[card], u8(count)); }
  void set_bought_this_turn(int card, int count) {
    replace(HashFeature::BoughtThisTurn, card, bought_this_turn[card], u8(count));
  }
  void set_phase(Phase value) { replace(HashFeature::Phase, 0, phase, value); }
  void set_current_player(int player) { replace(HashFeature::CurrentPlayer, 0, current_player, u8(player)); }
  void set_to_act(int player) { replace(HashFeature::ToAct, 0, to_act, u8(player)); }
  void set_robber_hex(int hex) { replace(HashFeature::RobberHex, 0, robber_hex, u8(hex)); }
  void set_rolled(bool value) { replace(HashFeature::Rolled, 0, rolled, value); }
  void set_dev_cards_played(int count) { replace(HashFeature::DevCardsPlayed, 0, dev_cards_played, u8(count)); }
  void set_longest_road_holder(int player) {
    replace(HashFeature::LongestRoadHolder, 0, longest_road_holder, u8(player));
  }
  void set_largest_army_holder(int player) {
    replace(HashFeature::LargestArmyHolder, 0, largest_army_holder, u8(player));
  }
  void set_pending_discards(int seat_mask) {
    replace(HashFeature::PendingDiscards, 0, pending_discards, u8(seat_mask));
  }
  void set_free_roads(int count) { replace(HashFeature::FreeRoads, 0, free_roads, u8(count)); }
  void set_setup_vertex(int vertex) { replace(HashFeature::SetupVertex, 0, setup_vertex, u8(vertex)); }
  void set_steal_victim(int player) { replace(HashFeature::StealVictim, 0, steal_victim, u8(player)); }
  void set_remaining_pairs(int total, int count) {
    replace(HashFeature::RemainingPairs, total, dice.remaining_pairs[total - 2], u8(count));
  }
  void set_recent_rolls(std::uint32_t packed) { replace(HashFeature::RecentRolls, 0, dice.recent_rolls, packed); }
  void set_sevens(int player, int count) {
    replace(HashFeature::Sevens, player, dice.sevens[player], static_cast<std::uint16_t>(count));
  }
  void set_has_rolled(int seat_mask) { replace(HashFeature::HasRolled, 0, dice.has_rolled, u8(seat_mask)); }
  void set_reserved_dev_cards(int count) {
    replace(HashFeature::ReservedDevCards, 0, reserved_dev_cards, u8(count));
  }
  void set_streak(int holder, int count) {
    replace(HashFeature::StreakHolder, 0, dice.streak_holder, u8(holder));
    replace(HashFeature::StreakCount, 0, dice.streak_count, u8(count));
  }

 private:
  static std::uint8_t u8(int value) { return static_cast<std::uint8_t>(value); }

  template <class Field>
  void replace(HashFeature feature, int index, Field& field, Field value) {
    if (field == value) return;
    hash ^= zobrist_key(feature, index, static_cast<std::uint32_t>(field)) ^
            zobrist_key(feature, index, static_cast<std::uint32_t>(value));
    field = value;
  }
  void toggle_bit(HashFeature feature, int player, std::uint64_t& mask, int bit, int key_value) {
    mask ^= std::uint64_t{1} << bit;
    hash ^= zobrist_key(feature, player, static_cast<std::uint32_t>(key_value));
  }
};

inline std::uint64_t compute_hash(const State& s) {
  std::uint64_t hash = 0;
  auto add = [&](HashFeature feature, int index, std::uint32_t value) { hash ^= zobrist_key(feature, index, value); };
  auto add_bits = [&](HashFeature feature, int player, std::uint64_t mask, int first_index) {
    for (; mask != 0; mask &= mask - 1)
      add(feature, player, static_cast<std::uint32_t>(first_index + std::countr_zero(mask)));
  };

  for (int p = 0; p < kNumPlayers; ++p) {
    const PlayerState& player = s.players[p];
    add_bits(HashFeature::Settlement, p, player.settlements, 0);
    add_bits(HashFeature::City, p, player.cities, 0);
    add_bits(HashFeature::Road, p, player.roads[0], 0);
    add_bits(HashFeature::Road, p, player.roads[1], 64);
    for (int r = 0; r < kNumResources; ++r) add(HashFeature::Resource, p * 8 + r, player.resources[r]);
    for (int c = 0; c < kNumDevCardTypes; ++c) add(HashFeature::DevCards, p * 8 + c, player.dev_cards[c]);
    add(HashFeature::KnightsPlayed, p, player.knights_played);
    add(HashFeature::Sevens, p, s.dice.sevens[p]);
    add(HashFeature::DevDraw, p, static_cast<std::uint32_t>(s.dev_draw[p]));
  }
  add(HashFeature::ReservedDevCards, 0, s.reserved_dev_cards);
  for (int r = 0; r < kNumResources; ++r) add(HashFeature::Bank, r, s.bank[r]);
  for (int c = 0; c < kNumDevCardTypes; ++c) {
    add(HashFeature::DevDeck, c, s.dev_deck[c]);
    add(HashFeature::BoughtThisTurn, c, s.bought_this_turn[c]);
  }
  add(HashFeature::Phase, 0, static_cast<std::uint32_t>(s.phase));
  add(HashFeature::CurrentPlayer, 0, s.current_player);
  add(HashFeature::ToAct, 0, s.to_act);
  add(HashFeature::RobberHex, 0, s.robber_hex);
  add(HashFeature::Rolled, 0, s.rolled);
  add(HashFeature::DevCardsPlayed, 0, s.dev_cards_played);
  add(HashFeature::LongestRoadHolder, 0, s.longest_road_holder);
  add(HashFeature::LargestArmyHolder, 0, s.largest_army_holder);
  add(HashFeature::PendingDiscards, 0, s.pending_discards);
  add(HashFeature::FreeRoads, 0, s.free_roads);
  add(HashFeature::SetupVertex, 0, s.setup_vertex);
  add(HashFeature::StealVictim, 0, s.steal_victim);
  for (int total = 2; total <= 12; ++total) add(HashFeature::RemainingPairs, total, s.dice.remaining_pairs[total - 2]);
  add(HashFeature::RecentRolls, 0, s.dice.recent_rolls);
  add(HashFeature::HasRolled, 0, s.dice.has_rolled);
  add(HashFeature::StreakHolder, 0, s.dice.streak_holder);
  add(HashFeature::StreakCount, 0, s.dice.streak_count);
  return hash;
}

}
