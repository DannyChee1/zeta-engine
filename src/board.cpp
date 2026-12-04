#include "board.h"

#include <algorithm>
#include <vector>

namespace zeta {
namespace {

constexpr std::array<int, kNumResources + 1> kHexCounts{3, 4, 4, 4, 3, 1};
constexpr std::array<int, kNumResources + 1> kPortCounts{1, 1, 1, 1, 1, 4};
constexpr std::array<int, 13> kNumberCounts{1, 0, 1, 2, 2, 2, 2, 0, 2, 2, 2, 2, 1};

bool is_red(int number) { return number == 6 || number == 8; }

bool red_hexes_touch(const Board& board) {
  for (int h = 0; h < kNumHexes; ++h)
    for (const int n : kTopology.hex_neighbors[h])
      if (is_red(board.hex_number[h]) && is_red(board.hex_number[n])) return true;
  return false;
}

std::vector<Resource> repeated(const std::array<int, kNumResources + 1>& counts) {
  std::vector<Resource> values;
  for (int r = 0; r <= kNumResources; ++r) values.insert(values.end(), counts[r], static_cast<Resource>(r));
  return values;
}

}

Board random_board(Rng& rng) {
  Board board;
  std::vector<Resource> hexes = repeated(kHexCounts);
  rng.shuffle(hexes);
  std::copy(hexes.begin(), hexes.end(), board.hex_resource.begin());

  std::vector<std::uint8_t> numbers;
  for (int n = 1; n <= 12; ++n) numbers.insert(numbers.end(), kNumberCounts[n], static_cast<std::uint8_t>(n));
  do {
    rng.shuffle(numbers);
    for (int h = 0, next = 0; h < kNumHexes; ++h)
      board.hex_number[h] = board.hex_resource[h] == kNoResource ? 0 : numbers[next++];
  } while (red_hexes_touch(board));

  std::vector<Resource> ports = repeated(kPortCounts);
  rng.shuffle(ports);
  std::copy(ports.begin(), ports.end(), board.port_resource.begin());
  return board;
}

GameConfig make_game_config(const Board& board) {
  GameConfig config{board};
  for (int h = 0; h < kNumHexes; ++h) {
    if (board.hex_resource[h] == kNoResource) config.desert_hex = h;
    if (board.hex_number[h] != 0) config.hexes_with_number[board.hex_number[h]].push_back(h);
  }
  for (int p = 0; p < kNumPorts; ++p) {
    std::uint64_t vertices = 0;
    for (const int v : kTopology.port_vertices[p]) vertices |= std::uint64_t{1} << v;
    if (board.port_resource[p] == kNoResource)
      config.three_to_one_port_vertices |= vertices;
    else
      config.two_to_one_port_vertices[board.port_resource[p]] |= vertices;
  }
  return config;
}

}
