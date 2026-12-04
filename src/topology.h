#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace zeta {

inline constexpr int kNumHexes = 19;
inline constexpr int kNumVertices = 54;
inline constexpr int kNumEdges = 72;
inline constexpr int kNumPorts = 9;

template <int Capacity>
struct IndexList {
  std::array<std::uint8_t, Capacity> items{};
  std::uint8_t size = 0;

  constexpr void push_back(int index) { items[size++] = static_cast<std::uint8_t>(index); }
  constexpr const std::uint8_t* begin() const { return items.data(); }
  constexpr const std::uint8_t* end() const { return items.data() + size; }
};

struct HexCoord {
  int q = 0;
  int r = 0;
};

struct Point {
  int x = 0;
  int y = 0;
  constexpr bool operator==(const Point&) const = default;
};

struct Topology {
  std::array<HexCoord, kNumHexes> hex_coord{};
  std::array<std::array<std::uint8_t, 6>, kNumHexes> hex_vertices{};
  std::array<IndexList<6>, kNumHexes> hex_neighbors{};
  std::array<Point, kNumVertices> vertex_point{};
  std::array<IndexList<3>, kNumVertices> vertex_hexes{};
  std::array<IndexList<3>, kNumVertices> vertex_vertices{};
  std::array<IndexList<3>, kNumVertices> vertex_edges{};
  std::array<std::array<std::uint8_t, 2>, kNumEdges> edge_vertices{};
  std::array<std::array<std::uint8_t, 2>, kNumPorts> port_vertices{};
  std::array<std::uint64_t, kNumHexes> hex_vertex_mask{};
  std::array<std::uint64_t, kNumVertices> vertex_and_neighbors_mask{};
  std::array<std::array<std::uint64_t, 2>, kNumVertices> vertex_edge_mask{};
};

namespace detail {

inline constexpr std::array<Point, 6> kCornerOffsets{
    {{0, -2}, {1, -1}, {1, 1}, {0, 2}, {-1, 1}, {-1, -1}}};
inline constexpr std::array<HexCoord, 6> kSideSteps{
    {{1, -1}, {1, 0}, {0, 1}, {-1, 1}, {-1, 0}, {0, -1}}};
inline constexpr std::array<std::array<int, 2>, kNumPorts> kPortSides{
    {{0, 5}, {1, 0}, {6, 0}, {11, 1}, {15, 2}, {17, 2}, {16, 3}, {12, 4}, {3, 4}}};

constexpr Point hex_center(HexCoord hex) { return {2 * hex.q + hex.r, 3 * hex.r}; }

constexpr bool row_major_less(Point a, Point b) { return a.y != b.y ? a.y < b.y : a.x < b.x; }

consteval Topology build_topology() {
  Topology t;

  int num_hexes = 0;
  for (int r = -2; r <= 2; ++r)
    for (int q = -2; q <= 2; ++q)
      if (-2 <= q + r && q + r <= 2) t.hex_coord[num_hexes++] = {q, r};

  auto corner_point = [&](int hex, int corner) {
    const Point center = hex_center(t.hex_coord[hex]);
    return Point{center.x + kCornerOffsets[corner].x, center.y + kCornerOffsets[corner].y};
  };

  int num_vertices = 0;
  for (int h = 0; h < kNumHexes; ++h)
    for (int c = 0; c < 6; ++c) {
      const Point p = corner_point(h, c);
      const auto known_end = t.vertex_point.begin() + num_vertices;
      if (std::find(t.vertex_point.begin(), known_end, p) == known_end) t.vertex_point[num_vertices++] = p;
    }
  if (num_vertices != kNumVertices) throw "wrong vertex count";
  std::sort(t.vertex_point.begin(), t.vertex_point.end(), row_major_less);

  for (int h = 0; h < kNumHexes; ++h)
    for (int c = 0; c < 6; ++c) {
      const auto it = std::find(t.vertex_point.begin(), t.vertex_point.end(), corner_point(h, c));
      const int v = static_cast<int>(it - t.vertex_point.begin());
      t.hex_vertices[h][c] = static_cast<std::uint8_t>(v);
      t.vertex_hexes[v].push_back(h);
    }

  int num_edges = 0;
  for (const auto& corners : t.hex_vertices)
    for (int c = 0; c < 6; ++c) {
      const std::uint8_t u = corners[c], w = corners[(c + 1) % 6];
      const std::array<std::uint8_t, 2> edge{std::min(u, w), std::max(u, w)};
      const auto known_end = t.edge_vertices.begin() + num_edges;
      if (std::find(t.edge_vertices.begin(), known_end, edge) == known_end) t.edge_vertices[num_edges++] = edge;
    }
  if (num_edges != kNumEdges) throw "wrong edge count";
  auto doubled_midpoint = [&](const std::array<std::uint8_t, 2>& edge) {
    const Point a = t.vertex_point[edge[0]], b = t.vertex_point[edge[1]];
    return Point{a.x + b.x, a.y + b.y};
  };
  std::sort(t.edge_vertices.begin(), t.edge_vertices.end(), [&](const auto& e, const auto& f) {
    return row_major_less(doubled_midpoint(e), doubled_midpoint(f));
  });

  for (int e = 0; e < kNumEdges; ++e) {
    const auto [a, b] = t.edge_vertices[e];
    t.vertex_vertices[a].push_back(b);
    t.vertex_vertices[b].push_back(a);
    t.vertex_edges[a].push_back(e);
    t.vertex_edges[b].push_back(e);
  }

  for (int h = 0; h < kNumHexes; ++h)
    for (const HexCoord& step : kSideSteps)
      for (int n = 0; n < kNumHexes; ++n)
        if (t.hex_coord[n].q == t.hex_coord[h].q + step.q && t.hex_coord[n].r == t.hex_coord[h].r + step.r)
          t.hex_neighbors[h].push_back(n);

  for (int p = 0; p < kNumPorts; ++p) {
    const auto [hex, side] = kPortSides[p];
    const std::uint8_t u = t.hex_vertices[hex][side], w = t.hex_vertices[hex][(side + 1) % 6];
    t.port_vertices[p] = {std::min(u, w), std::max(u, w)};
  }

  for (int h = 0; h < kNumHexes; ++h)
    for (const int v : t.hex_vertices[h]) t.hex_vertex_mask[h] |= std::uint64_t{1} << v;
  for (int v = 0; v < kNumVertices; ++v) {
    t.vertex_and_neighbors_mask[v] = std::uint64_t{1} << v;
    for (const int n : t.vertex_vertices[v]) t.vertex_and_neighbors_mask[v] |= std::uint64_t{1} << n;
    for (const int e : t.vertex_edges[v]) t.vertex_edge_mask[v][e >> 6] |= std::uint64_t{1} << (e & 63);
  }
  return t;
}

}

inline constexpr Topology kTopology = detail::build_topology();

}
