#pragma once

#include <optional>

#include "bot.h"
#include "search.h"

namespace zeta {

std::optional<Action> proven_move(const GameConfig& config, const PublicView& view, TranspositionTable& table);

}
