#pragma once

#include <string>

#include "bot.h"

namespace zeta {

std::string draw_board(const GameConfig& config, const State& s);
std::string draw_board_indices();
std::string describe_action(Action action, int actor);
std::string describe_step_for(const State& before, Action action, int viewer);
std::string describe_view(const PublicView& view);

}
