#pragma once

#include <cstdint>

namespace zeta {

enum Resource : std::uint8_t { kBrick, kWood, kSheep, kWheat, kOre };
inline constexpr int kNumResources = 5;
inline constexpr Resource kNoResource = static_cast<Resource>(kNumResources);

enum DevCard : std::uint8_t { kKnight, kVictoryPoint, kRoadBuilding, kYearOfPlenty, kMonopoly };
inline constexpr int kNumDevCardTypes = 5;

inline constexpr int kNumPlayers = 2;
inline constexpr std::uint8_t kNoPlayer = 0xFF;
inline constexpr std::uint8_t kNoVertex = 0xFF;

}
