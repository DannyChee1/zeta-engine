#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "board.h"
#include "rules.h"
#include "state.h"

namespace zeta {

enum class NnueSeatGroup : int {
  PiecesBuilt,
  BuildingTiles,
  RobberBuildings,
  Production,
  Ports,
  OpenSpots,
  Resources,
  HandSize,
  DevCards,
  DevCardsBought,
  KnightsPlayed,
  VictoryPoints,
  Holders,
  RoadLength,
  CurrentPlayer,
  PendingDiscard,
  SevensLead,
  SevensStreak,
  FriendlyRobber,
  Unused,
  SecureExpansion,
  Count
};

enum class NnueGlobalGroup : int {
  RobberTile,
  Phase,
  TurnFlags,
  DicePairsDrawn,
  RecentRolls,
  DevDeck,
  Unused,
  Count
};

inline constexpr std::array<int, 14> kNnueProductionLevels{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 14, 17, 20};
inline constexpr std::array<int, 7> kNnueHandSizeLevels{2, 4, 6, 8, 10, 12, 15};
inline constexpr std::array<int, 6> kNnueDevDeckLevels{1, 3, 6, 10, 15, 20};
inline constexpr std::array<int, 10> kNnueSecurePipLevels{2, 4, 6, 7, 8, 9, 10, 11, 12, 13};
inline constexpr int kNnuePipValues = 5;
inline constexpr int kNnueTileKinds = kNumResources * kNnuePipValues;
inline constexpr int kNnuePortKinds = 1 + kNumResources;
inline constexpr int kNnueBuildingTileLevels = 3;
inline constexpr int kNnueRobberBuildingLevels = 3;
inline constexpr int kNnueOpenSpotLevels = 3;
inline constexpr int kNnueResourceLevels = 5;
inline constexpr int kNnueDevCardLevels = 3;
inline constexpr int kNnueKnightLevels = 5;
inline constexpr int kNnueVictoryPointLevels = 15;
inline constexpr int kNnueRoadLengthLevels = 12;
inline constexpr int kNnueSevensLevels = 3;
inline constexpr int kNnueRecentRollLevels = 2;
inline constexpr int kNnueUnusedSeatInputs = 31;
inline constexpr int kNnueUnusedGlobalInputs = 7;
inline constexpr int kNumDiceTotals = 11;
inline constexpr int kNumPhases = static_cast<int>(Phase::GameOver) + 1;

inline constexpr std::array<int, static_cast<int>(NnueSeatGroup::Count)> kNnueSeatGroupSizes{
    kMaxSettlements + kMaxCities + kMaxRoads,
    2 * kNnueTileKinds * kNnueBuildingTileLevels,
    2 * kNnueRobberBuildingLevels,
    kNumResources * static_cast<int>(kNnueProductionLevels.size()),
    kNnuePortKinds,
    kNnueOpenSpotLevels,
    kNumResources * kNnueResourceLevels,
    static_cast<int>(kNnueHandSizeLevels.size()),
    kNumDevCardTypes * kNnueDevCardLevels,
    kNumDevCardTypes,
    kNnueKnightLevels,
    kNnueVictoryPointLevels,
    2,
    kNnueRoadLengthLevels,
    1,
    1,
    kNnueSevensLevels,
    kNnueSevensLevels,
    1,
    kNnueUnusedSeatInputs,
    static_cast<int>(kNnueSecurePipLevels.size()) + 1};

inline constexpr std::array<int, static_cast<int>(NnueGlobalGroup::Count)> kNnueGlobalGroupSizes{
    1 + kNnueTileKinds,
    kNumPhases,
    4,
    36,
    kNumDiceTotals * kNnueRecentRollLevels,
    static_cast<int>(kNnueDevDeckLevels.size()),
    kNnueUnusedGlobalInputs};

namespace detail {

template <std::size_t Groups>
constexpr std::array<int, Groups + 1> group_starts(const std::array<int, Groups>& sizes) {
  std::array<int, Groups + 1> starts{};
  for (std::size_t g = 0; g < Groups; ++g) starts[g + 1] = starts[g] + sizes[g];
  return starts;
}

}

inline constexpr auto kNnueSeatGroupStarts = detail::group_starts(kNnueSeatGroupSizes);
inline constexpr auto kNnueGlobalGroupStarts = detail::group_starts(kNnueGlobalGroupSizes);
inline constexpr int kNnueSeatFeatures = kNnueSeatGroupStarts[static_cast<int>(NnueSeatGroup::Count)];
inline constexpr int kNnueGlobalFeatures = kNnueGlobalGroupStarts[static_cast<int>(NnueGlobalGroup::Count)];
inline constexpr int kNumNnueFeatures = 2 * kNnueSeatFeatures + kNnueGlobalFeatures;

constexpr int nnue_seat_feature(int seat, NnueSeatGroup group, int index) {
  return seat * kNnueSeatFeatures + kNnueSeatGroupStarts[static_cast<int>(group)] + index;
}

constexpr int nnue_global_feature(NnueGlobalGroup group, int index) {
  return 2 * kNnueSeatFeatures + kNnueGlobalGroupStarts[static_cast<int>(group)] + index;
}

constexpr int nnue_input(int feature, int perspective) {
  if (perspective == 0 || feature >= 2 * kNnueSeatFeatures) return feature;
  return feature < kNnueSeatFeatures ? feature + kNnueSeatFeatures : feature - kNnueSeatFeatures;
}

std::vector<int> nnue_used_inputs();

struct NnueFeatureList {
  std::array<std::uint16_t, kNumNnueFeatures> items{};
  int size = 0;

  void clear() { size = 0; }
  void push_back(int feature) { items[size++] = static_cast<std::uint16_t>(feature); }
  const std::uint16_t* begin() const { return items.data(); }
  const std::uint16_t* end() const { return items.data() + size; }
};

struct NnueInputBits {
  std::array<std::uint64_t, (kNumNnueFeatures + 63) / 64> words{};
  void set(int input) { words[input >> 6] |= std::uint64_t{1} << (input & 63); }
  void set_pattern(int first, std::uint64_t pattern) {
    const int word = first >> 6, offset = first & 63;
    words[word] |= pattern << offset;
    if (offset != 0 && (pattern >> (64 - offset)) != 0) words[word + 1] |= pattern >> (64 - offset);
  }
  void clear_range(int begin, int end);
  void to_list(NnueFeatureList& out) const;
};

struct NnueFeatureDelta {
  NnueFeatureList removed;
  NnueFeatureList added;
};

void nnue_input_bits(const GameConfig& config, const State& s, NnueInputBits& out);

void nnue_update_input_bits(const GameConfig& config, const State& from, const State& to, NnueInputBits& bits,
                            NnueFeatureDelta& delta);

}
