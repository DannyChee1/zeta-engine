#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "types.h"

namespace zeta {

enum class ActionType : std::uint8_t {
  PlaceSettlement,
  PlaceRoad,
  Roll,
  BuildRoad,
  BuildSettlement,
  BuildCity,
  BuyDevCard,
  PlayKnight,
  PlayRoadBuilding,
  PlayYearOfPlenty,
  PlayMonopoly,
  MoveRobber,
  Discard,
  Trade,
  EndTurn,
  DiceTotal,
  DevCardDrawn,
  ResourceStolen,
};

class Action {
 public:
  static constexpr Action place_settlement(int vertex) { return make(ActionType::PlaceSettlement, vertex); }
  static constexpr Action place_road(int edge) { return make(ActionType::PlaceRoad, edge); }
  static constexpr Action roll() { return make(ActionType::Roll); }
  static constexpr Action build_road(int edge) { return make(ActionType::BuildRoad, edge); }
  static constexpr Action build_settlement(int vertex) { return make(ActionType::BuildSettlement, vertex); }
  static constexpr Action build_city(int vertex) { return make(ActionType::BuildCity, vertex); }
  static constexpr Action buy_dev_card() { return make(ActionType::BuyDevCard); }
  static constexpr Action play_knight() { return make(ActionType::PlayKnight); }
  static constexpr Action play_road_building() { return make(ActionType::PlayRoadBuilding); }
  static constexpr Action play_year_of_plenty(Resource first, Resource second) {
    return make(ActionType::PlayYearOfPlenty, first, second);
  }
  static constexpr Action play_monopoly(Resource resource) { return make(ActionType::PlayMonopoly, resource); }
  static constexpr Action move_robber(int hex, int victim) { return make(ActionType::MoveRobber, hex, victim); }
  static constexpr Action discard(const std::array<std::uint8_t, kNumResources>& counts) {
    std::uint32_t bits = static_cast<std::uint32_t>(ActionType::Discard);
    for (int r = 0; r < kNumResources; ++r) bits |= static_cast<std::uint32_t>(counts[r]) << (kTypeBits + 5 * r);
    return Action(bits);
  }
  static constexpr Action trade(Resource give, Resource get) { return make(ActionType::Trade, give, get); }
  static constexpr Action end_turn() { return make(ActionType::EndTurn); }
  static constexpr Action dice_total(int total) { return make(ActionType::DiceTotal, total); }
  static constexpr Action dev_card_drawn(DevCard card) { return make(ActionType::DevCardDrawn, card); }
  static constexpr Action resource_stolen(Resource resource) { return make(ActionType::ResourceStolen, resource); }

  constexpr ActionType type() const { return static_cast<ActionType>(bits_ & kTypeMask); }
  constexpr int vertex() const { return field(0); }
  constexpr int edge() const { return field(0); }
  constexpr int hex() const { return field(0); }
  constexpr int victim() const { return field(1); }
  constexpr Resource resource() const { return static_cast<Resource>(field(0)); }
  constexpr Resource second_resource() const { return static_cast<Resource>(field(1)); }
  constexpr Resource give() const { return static_cast<Resource>(field(0)); }
  constexpr Resource get() const { return static_cast<Resource>(field(1)); }
  constexpr int dice_total() const { return field(0); }
  constexpr DevCard dev_card() const { return static_cast<DevCard>(field(0)); }
  constexpr int discard_count(int resource) const { return (bits_ >> (kTypeBits + 5 * resource)) & 31; }
  constexpr std::uint32_t bits() const { return bits_; }

  constexpr bool operator==(const Action&) const = default;

 private:
  static constexpr int kTypeBits = 5;
  static constexpr std::uint32_t kTypeMask = (1u << kTypeBits) - 1;

  constexpr explicit Action(std::uint32_t bits) : bits_(bits) {}

  static constexpr Action make(ActionType type, int first = 0, int second = 0) {
    return Action(static_cast<std::uint32_t>(type) | static_cast<std::uint32_t>(first) << kTypeBits |
                  static_cast<std::uint32_t>(second) << (kTypeBits + 8));
  }
  constexpr int field(int i) const { return (bits_ >> (kTypeBits + 8 * i)) & 0xFF; }

  std::uint32_t bits_;
};

using ActionList = std::vector<Action>;

struct ChanceOutcome {
  Action action;
  std::uint64_t numerator;
  std::uint64_t denominator;
};

using OutcomeList = std::vector<ChanceOutcome>;

}
