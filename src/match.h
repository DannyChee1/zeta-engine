#pragma once

#include <array>
#include <cstdint>

#include "bot.h"

namespace zeta {

inline constexpr int kMaxActionsPerGame = 10000;

int play_game(const GameConfig& config, const std::array<Bot*, 2>& seats, Rng& rng);

std::array<double, 2> play_pair(std::uint64_t seed, int index, Bot& first, Bot& second);

}
