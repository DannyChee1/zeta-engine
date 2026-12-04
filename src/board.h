#pragma once

#include <array>
#include <cstdint>

#include "random.h"
#include "topology.h"
#include "types.h"

namespace zeta {

struct Board {
  std::array<Resource, kNumHexes> hex_resource{};
  std::array<std::uint8_t, kNumHexes> hex_number{};
  std::array<Resource, kNumPorts> port_resource{};
  bool operator==(const Board&) const = default;
};

struct GameConfig {
  Board board;
  int desert_hex = 0;
  std::array<IndexList<2>, 13> hexes_with_number{};
  std::array<std::uint64_t, kNumResources> two_to_one_port_vertices{};
  std::uint64_t three_to_one_port_vertices = 0;
};

Board random_board(Rng& rng);

GameConfig make_game_config(const Board& board);

}
