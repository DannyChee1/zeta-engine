#include "nnue_features.h"

#include <algorithm>
#include <bit>
#include <stdexcept>

namespace zeta {
namespace {

using G = NnueSeatGroup;
using GG = NnueGlobalGroup;

constexpr std::uint32_t group_bit(G group) { return std::uint32_t{1} << static_cast<int>(group); }
constexpr std::uint32_t group_bit(GG group) { return std::uint32_t{1} << static_cast<int>(group); }

constexpr std::uint32_t kAllSeatGroups =
    ((std::uint32_t{1} << static_cast<int>(G::Count)) - 1) & ~group_bit(G::Unused);
constexpr std::uint32_t kAllGlobalGroups =
    ((std::uint32_t{1} << static_cast<int>(GG::Count)) - 1) & ~group_bit(GG::Unused);
constexpr std::uint32_t kLayoutGroups = group_bit(G::OpenSpots) | group_bit(G::SecureExpansion);

struct GroupMasks {
  std::array<std::uint32_t, 2> seat_groups{};
  std::uint32_t global_groups = 0;
};

std::uint64_t thermometer(int count, int levels) { return (std::uint64_t{1} << std::clamp(count, 0, levels)) - 1; }

void add_count(NnueInputBits& out, int first, int count, int levels) {
  if (count > 0) out.set_pattern(first, thermometer(count, levels));
}

template <std::size_t Levels>
void add_levels(NnueInputBits& out, int first, int value, const std::array<int, Levels>& levels) {
  const auto reached = std::upper_bound(levels.begin(), levels.end(), value) - levels.begin();
  if (reached > 0) out.set_pattern(first, thermometer(static_cast<int>(reached), static_cast<int>(Levels)));
}

template <std::size_t Size>
void add_counts(NnueInputBits& out, int first, const std::array<int, Size>& counts, int levels) {
  for (std::size_t i = 0; i < Size; ++i) add_count(out, first + static_cast<int>(i) * levels, counts[i], levels);
}

std::array<int, kNumResources> production_pips(const GameConfig& config, const State& s, int seat) {
  const PlayerState& me = s.players[seat];
  std::array<int, kNumResources> production{};
  for (int yield = 1; yield <= 2; ++yield)
    for (std::uint64_t left = yield == 1 ? me.settlements : me.cities; left != 0; left &= left - 1)
      for (const int h : kTopology.vertex_hexes[std::countr_zero(left)]) {
        const Resource resource = config.board.hex_resource[h];
        if (resource != kNoResource && h != s.robber_hex)
          production[resource] += yield * pips(config.board.hex_number[h]);
      }
  return production;
}

int tile_kind(const GameConfig& config, int hex) {
  const Resource resource = config.board.hex_resource[hex];
  if (resource == kNoResource) return -1;
  return resource * kNnuePipValues + pips(config.board.hex_number[hex]) - 1;
}

using Reach = std::array<std::uint64_t, 3>;

std::array<Reach, 2> reach_within(const State& s) {
  const std::uint64_t taken_spots = all_buildings(s);
  const std::array<std::uint64_t, 2> road_ends{road_vertices(s.players[0]), road_vertices(s.players[1])};
  std::array<Reach, 2> within;
  for (int seat = 0; seat < 2; ++seat) {
    const PlayerState& me = s.players[seat];
    const EdgeMask& their_roads = s.players[1 - seat].roads;
    const std::uint64_t blocked = taken_spots & ~buildings(me);
    std::uint64_t frontier = buildings(me) | (road_ends[seat] & ~blocked);
    std::uint64_t reached = frontier;
    within[seat].fill(reached);
    const int most = std::min(2, kMaxRoads - road_count(me));
    for (int step = 1; step <= most; ++step) {
      std::uint64_t next = 0;
      for (std::uint64_t left = frontier & ~road_ends[1 - seat]; left != 0; left &= left - 1)
        next |= kTopology.vertex_and_neighbors_mask[std::countr_zero(left)];
      for (std::uint64_t left = frontier & road_ends[1 - seat]; left != 0; left &= left - 1) {
        const int v = std::countr_zero(left);
        const IndexList<3>& edges = kTopology.vertex_edges[v];
        for (int i = 0; i < edges.size; ++i) {
          const int e = edges.items[i];
          if (!has_bit(their_roads[e >> 6], e & 63)) next |= bit(kTopology.vertex_vertices[v].items[i]);
        }
      }
      frontier = next & ~reached & ~blocked;
      reached |= frontier;
      for (int k = step; k < 3; ++k) within[seat][k] = reached;
    }
  }
  return within;
}

struct SecureExpansion {
  int pips = 0;
  bool best_lost = false;
};

struct LayoutFacts {
  std::array<int, 2> open_spots{};
  std::array<SecureExpansion, 2> secure{};
};

constexpr std::uint8_t kSecureResultUnknown = 255;

struct alignas(64) SecureEntry {
  std::array<std::uint64_t, 6> pieces{};
  std::uint64_t board = 0;
  bool filled = false;
  std::array<std::uint8_t, 2> open_spots{};
  std::array<std::array<std::uint8_t, 4>, kNumHexes> results{};
  std::array<std::uint64_t, 2> reachable{};
  std::array<std::array<std::uint64_t, 2>, 2> lost{};
};

struct SecureCache {
  std::uint64_t board = 0;
  std::array<std::uint8_t, kNumHexes> numbers{};
  std::array<std::uint8_t, kNumVertices> vertex_pips{};
  SecureEntry* last = nullptr;
  std::array<SecureEntry, 1024> entries;
};

void fill_secure_entry(const State& s, const std::array<std::uint64_t, 6>& pieces, SecureEntry& entry) {
  const std::uint64_t free_spots = free_settlement_spots(s);
  const std::array<Reach, 2> reach = reach_within(s);
  entry.pieces = pieces;
  entry.filled = true;
  entry.board = 0;
  for (int seat = 0; seat < 2; ++seat) {
    const Reach &mine = reach[seat], &theirs = reach[1 - seat];
    entry.reachable[seat] = mine[2] & free_spots;
    entry.open_spots[seat] = static_cast<std::uint8_t>(std::popcount(road_vertices(s.players[seat]) & free_spots));
    for (const bool moves_first : {false, true}) {
      std::uint64_t lost = 0;
      for (int k = 0; k < 3; ++k) {
        const std::uint64_t first_reached = mine[k] & ~(k > 0 ? mine[k - 1] : 0);
        const std::uint64_t theirs_sooner = moves_first ? (k > 0 ? theirs[k - 1] : 0) : theirs[k];
        lost |= first_reached & theirs_sooner;
      }
      entry.lost[seat][moves_first] = lost;
    }
  }
}

SecureCache& secure_cache() {
  thread_local SecureCache cache;
  return cache;
}

SecureEntry& secure_entry(const GameConfig& config, const State& s, SecureCache& cache) {
  if (cache.board == 0 || cache.numbers != config.board.hex_number) {
    ++cache.board;
    cache.numbers = config.board.hex_number;
    for (int v = 0; v < kNumVertices; ++v) {
      int total = 0;
      for (const int h : kTopology.vertex_hexes[v]) total += pips(config.board.hex_number[h]);
      cache.vertex_pips[v] = static_cast<std::uint8_t>(total);
    }
  }
  std::array<std::uint64_t, 6> pieces;
  for (int p = 0; p < 2; ++p) {
    const PlayerState& player = s.players[p];
    pieces[3 * p] = buildings(player);
    pieces[3 * p + 1] = player.roads[0];
    pieces[3 * p + 2] = player.roads[1];
  }
  if (cache.last == nullptr || cache.last->pieces != pieces) {
    std::uint64_t hash = 0;
    for (const std::uint64_t word : pieces) hash = (hash ^ word) * 0x9e3779b97f4a7c15ULL;
    cache.last = &cache.entries[hash >> 54];
    if (!cache.last->filled || cache.last->pieces != pieces) fill_secure_entry(s, pieces, *cache.last);
  }
  SecureEntry& entry = *cache.last;
  if (entry.board != cache.board) {
    entry.board = cache.board;
    for (std::array<std::uint8_t, 4>& of_hex : entry.results) of_hex.fill(kSecureResultUnknown);
  }
  return entry;
}

SecureExpansion secure_expansion(const GameConfig& config, const State& s, int seat, const SecureCache& cache,
                                 SecureEntry& entry) {
  if (std::popcount(s.players[seat].settlements) == kMaxSettlements) return {};
  const bool moves_first = s.current_player == seat;
  std::uint8_t& result = entry.results[s.robber_hex][2 * seat + moves_first];
  if (result != kSecureResultUnknown) return {result & 127, result >= 128};
  const std::uint64_t lost = entry.lost[seat][moves_first];
  const std::uint64_t robbed = kTopology.hex_vertex_mask[s.robber_hex];
  const int robber_pips = pips(config.board.hex_number[s.robber_hex]);
  int best_secure = 0, best_lost = 0;
  for (std::uint64_t spots = entry.reachable[seat]; spots != 0; spots &= spots - 1) {
    const int v = std::countr_zero(spots);
    const int total = cache.vertex_pips[v] - (has_bit(robbed, v) ? robber_pips : 0);
    int& best = has_bit(lost, v) ? best_lost : best_secure;
    best = std::max(best, total);
  }
  result = static_cast<std::uint8_t>(best_secure + (best_lost > best_secure ? 128 : 0));
  return {best_secure, best_lost > best_secure};
}

LayoutFacts layout_facts(const GameConfig& config, const State& s) {
  SecureCache& cache = secure_cache();
  SecureEntry& entry = secure_entry(config, s, cache);
  return {{entry.open_spots[0], entry.open_spots[1]},
          {secure_expansion(config, s, 0, cache, entry), secure_expansion(config, s, 1, cache, entry)}};
}

void add_layout_groups(NnueInputBits& out, int seat, std::uint32_t groups, const LayoutFacts& facts) {
  if (groups & group_bit(G::OpenSpots))
    add_count(out, nnue_seat_feature(seat, G::OpenSpots, 0), facts.open_spots[seat], kNnueOpenSpotLevels);
  if (groups & group_bit(G::SecureExpansion)) {
    const int first = nnue_seat_feature(seat, G::SecureExpansion, 0);
    add_levels(out, first, facts.secure[seat].pips, kNnueSecurePipLevels);
    if (facts.secure[seat].best_lost) out.set(first + static_cast<int>(kNnueSecurePipLevels.size()));
  }
}

void add_seat_group(const GameConfig& config, const State& s, int seat, G group, NnueInputBits& out) {
  const PlayerState& me = s.players[seat];
  const int first = nnue_seat_feature(seat, group, 0);
  switch (group) {
    case G::PiecesBuilt:
      add_count(out, first, std::popcount(me.settlements), kMaxSettlements);
      add_count(out, first + kMaxSettlements, std::popcount(me.cities), kMaxCities);
      add_count(out, first + kMaxSettlements + kMaxCities, road_count(me), kMaxRoads);
      break;
    case G::BuildingTiles: {
      std::array<int, 2 * kNnueTileKinds> building_tiles{};
      for (int kind = 0; kind < 2; ++kind)
        for (std::uint64_t left = kind == 0 ? me.settlements : me.cities; left != 0; left &= left - 1)
          for (const int h : kTopology.vertex_hexes[std::countr_zero(left)])
            if (const int tile = tile_kind(config, h); tile >= 0) ++building_tiles[kind * kNnueTileKinds + tile];
      add_counts(out, first, building_tiles, kNnueBuildingTileLevels);
      break;
    }
    case G::RobberBuildings: {
      const std::uint64_t robber_corners = kTopology.hex_vertex_mask[s.robber_hex];
      add_count(out, first, std::popcount(me.settlements & robber_corners), kNnueRobberBuildingLevels);
      add_count(out, first + kNnueRobberBuildingLevels, std::popcount(me.cities & robber_corners),
                kNnueRobberBuildingLevels);
      break;
    }
    case G::Production: {
      const std::array<int, kNumResources> production = production_pips(config, s, seat);
      for (int r = 0; r < kNumResources; ++r)
        add_levels(out, first + r * static_cast<int>(kNnueProductionLevels.size()), production[r],
                   kNnueProductionLevels);
      break;
    }
    case G::Ports: {
      const std::uint64_t mine = buildings(me);
      if (mine & config.three_to_one_port_vertices) out.set(first);
      for (int r = 0; r < kNumResources; ++r)
        if (mine & config.two_to_one_port_vertices[r]) out.set(first + 1 + r);
      break;
    }
    case G::Resources:
      for (int r = 0; r < kNumResources; ++r)
        add_count(out, first + r * kNnueResourceLevels, me.resources[r], kNnueResourceLevels);
      break;
    case G::HandSize:
      add_levels(out, first, hand_size(me), kNnueHandSizeLevels);
      break;
    case G::DevCards:
      for (int c = 0; c < kNumDevCardTypes; ++c)
        add_count(out, first + c * kNnueDevCardLevels, me.dev_cards[c], kNnueDevCardLevels);
      break;
    case G::DevCardsBought:
      if (s.current_player == seat)
        for (int c = 0; c < kNumDevCardTypes; ++c)
          if (s.bought_this_turn[c] > 0) out.set(first + c);
      break;
    case G::KnightsPlayed:
      add_count(out, first, me.knights_played, kNnueKnightLevels);
      break;
    case G::VictoryPoints:
      add_count(out, first, total_vp(me), kNnueVictoryPointLevels);
      break;
    case G::Holders:
      if (s.longest_road_holder == seat) out.set(first);
      if (s.largest_army_holder == seat) out.set(first + 1);
      break;
    case G::RoadLength:
      add_count(out, first, me.road_length, kNnueRoadLengthLevels);
      break;
    case G::CurrentPlayer:
      if (s.current_player == seat) out.set(first);
      break;
    case G::PendingDiscard:
      if ((s.pending_discards >> seat) & 1) out.set(first);
      break;
    case G::SevensLead:
      add_count(out, first, s.dice.sevens[seat] - s.dice.sevens[1 - seat], kNnueSevensLevels);
      break;
    case G::SevensStreak:
      if (s.dice.streak_holder == seat) add_count(out, first, s.dice.streak_count, kNnueSevensLevels);
      break;
    case G::FriendlyRobber:
      if (protected_by_friendly_robber(s, seat)) out.set(first);
      break;
    default:
      throw std::logic_error("nnue: this seat group is not computed here");
  }
}

void add_global_group(const GameConfig& config, const State& s, GG group, NnueInputBits& out) {
  const int first = nnue_global_feature(group, 0);
  switch (group) {
    case GG::RobberTile:
      out.set(first + 1 + tile_kind(config, s.robber_hex));
      break;
    case GG::Phase:
      out.set(first + static_cast<int>(s.phase));
      break;
    case GG::TurnFlags:
      if (s.rolled) out.set(first);
      if (s.dev_cards_played > 0) out.set(first + 1);
      add_count(out, first + 2, s.free_roads, 2);
      break;
    case GG::DicePairsDrawn: {
      int total_start = first;
      for (int t = 0; t < kNumDiceTotals; ++t) {
        add_count(out, total_start, kStandardDicePairs[t] - s.dice.remaining_pairs[t], kStandardDicePairs[t]);
        total_start += kStandardDicePairs[t];
      }
      break;
    }
    case GG::RecentRolls: {
      std::array<int, 16> times_recent{};
      for (int slot = 0; slot < 5; ++slot) ++times_recent[(s.dice.recent_rolls >> (4 * slot)) & 0xF];
      for (int total = 2; total <= 12; ++total)
        add_count(out, first + (total - 2) * kNnueRecentRollLevels, times_recent[total], kNnueRecentRollLevels);
      break;
    }
    case GG::DevDeck: {
      int deck = 0;
      for (const int count : s.dev_deck) deck += count;
      add_levels(out, first, deck, kNnueDevDeckLevels);
      break;
    }
    default:
      throw std::logic_error("nnue: this global group is not computed here");
  }
}

void add_groups(const GameConfig& config, const State& s, const GroupMasks& groups, NnueInputBits& out) {
  std::array<std::uint32_t, 2> rest = groups.seat_groups;
  if (((rest[0] | rest[1]) & kLayoutGroups) != 0) {
    const LayoutFacts facts = layout_facts(config, s);
    for (int seat = 0; seat < 2; ++seat) {
      add_layout_groups(out, seat, rest[seat], facts);
      rest[seat] &= ~kLayoutGroups;
    }
  }
  for (int seat = 0; seat < 2; ++seat)
    for (std::uint32_t left = rest[seat]; left != 0; left &= left - 1)
      add_seat_group(config, s, seat, static_cast<G>(std::countr_zero(left)), out);
  for (std::uint32_t left = groups.global_groups; left != 0; left &= left - 1)
    add_global_group(config, s, static_cast<GG>(std::countr_zero(left)), out);
}

GroupMasks changed_groups(const State& from, const State& to) {
  std::array<bool, 2> buildings_changed{}, roads_changed{};
  for (int p = 0; p < 2; ++p) {
    buildings_changed[p] = buildings(from.players[p]) != buildings(to.players[p]) ||
                           from.players[p].cities != to.players[p].cities;
    roads_changed[p] = from.players[p].roads != to.players[p].roads;
  }
  const bool any_buildings = buildings_changed[0] || buildings_changed[1];
  const bool robber = from.robber_hex != to.robber_hex;
  const bool turn = from.current_player != to.current_player;
  GroupMasks changed;
  for (int p = 0; p < 2; ++p) {
    const PlayerState& before = from.players[p];
    const PlayerState& after = to.players[p];
    std::uint32_t mask = 0;
    const auto mark = [&mask](G group, bool when) {
      if (when) mask |= group_bit(group);
    };
    mark(G::PiecesBuilt, (buildings_changed[p] || roads_changed[p]) &&
                             (std::popcount(before.settlements) != std::popcount(after.settlements) ||
                              std::popcount(before.cities) != std::popcount(after.cities) ||
                              road_count(before) != road_count(after)));
    mark(G::BuildingTiles, buildings_changed[p]);
    mark(G::RobberBuildings, buildings_changed[p] || robber);
    mark(G::Production, buildings_changed[p] || robber);
    mark(G::Ports, buildings_changed[p]);
    mark(G::OpenSpots, roads_changed[p] || any_buildings);
    mark(G::Resources, before.resources != after.resources);
    mark(G::HandSize, before.resources != after.resources);
    mark(G::DevCards, before.dev_cards != after.dev_cards);
    mark(G::DevCardsBought, turn || from.bought_this_turn != to.bought_this_turn);
    mark(G::KnightsPlayed, before.knights_played != after.knights_played);
    mark(G::VictoryPoints, before.visible_vp != after.visible_vp ||
                               before.dev_cards[kVictoryPoint] != after.dev_cards[kVictoryPoint]);
    mark(G::Holders, from.longest_road_holder != to.longest_road_holder ||
                         from.largest_army_holder != to.largest_army_holder);
    mark(G::RoadLength, before.road_length != after.road_length);
    mark(G::CurrentPlayer, turn);
    mark(G::PendingDiscard, from.pending_discards != to.pending_discards);
    mark(G::SevensLead, from.dice.sevens != to.dice.sevens);
    mark(G::SevensStreak, from.dice.streak_holder != to.dice.streak_holder ||
                              from.dice.streak_count != to.dice.streak_count);
    mark(G::FriendlyRobber, before.visible_vp != after.visible_vp);
    mark(G::SecureExpansion, any_buildings || roads_changed[0] || roads_changed[1] || robber || turn);
    changed.seat_groups[p] = mask;
  }
  std::uint32_t global = 0;
  const auto mark = [&global](GG group, bool when) {
    if (when) global |= group_bit(group);
  };
  mark(GG::RobberTile, robber);
  mark(GG::Phase, from.phase != to.phase);
  mark(GG::TurnFlags, from.rolled != to.rolled || from.dev_cards_played != to.dev_cards_played ||
                          from.free_roads != to.free_roads);
  mark(GG::DicePairsDrawn, from.dice.remaining_pairs != to.dice.remaining_pairs);
  mark(GG::RecentRolls, from.dice.recent_rolls != to.dice.recent_rolls);
  mark(GG::DevDeck, from.dev_deck != to.dev_deck);
  changed.global_groups = global;
  return changed;
}

std::uint64_t range_mask(int word, int begin, int end) {
  const int low = std::max(begin - 64 * word, 0), high = std::min(end - 64 * word, 64);
  const std::uint64_t below_high = high == 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << high) - 1;
  return below_high & ~((std::uint64_t{1} << low) - 1);
}

}

std::vector<int> nnue_used_inputs() {
  std::vector<int> inputs;
  for (int seat = 0; seat < 2; ++seat)
    for (int g = 0; g < static_cast<int>(G::Count); ++g)
      if (kAllSeatGroups & group_bit(static_cast<G>(g)))
        for (int i = 0; i < kNnueSeatGroupSizes[g]; ++i) inputs.push_back(nnue_seat_feature(seat, static_cast<G>(g), i));
  for (int g = 0; g < static_cast<int>(GG::Count); ++g)
    if (kAllGlobalGroups & group_bit(static_cast<GG>(g)))
      for (int i = 0; i < kNnueGlobalGroupSizes[g]; ++i) inputs.push_back(nnue_global_feature(static_cast<GG>(g), i));
  return inputs;
}

void NnueInputBits::clear_range(int begin, int end) {
  for (int word = begin >> 6; word <= (end - 1) >> 6; ++word) words[word] &= ~range_mask(word, begin, end);
}

void NnueInputBits::to_list(NnueFeatureList& out) const {
  out.clear();
  for (int word = 0; word < static_cast<int>(words.size()); ++word)
    for (std::uint64_t left = words[word]; left != 0; left &= left - 1)
      out.push_back(64 * word + std::countr_zero(left));
}

void nnue_input_bits(const GameConfig& config, const State& s, NnueInputBits& out) {
  out = NnueInputBits{};
  add_groups(config, s, {{kAllSeatGroups, kAllSeatGroups}, kAllGlobalGroups}, out);
}

void nnue_update_input_bits(const GameConfig& config, const State& from, const State& to, NnueInputBits& bits,
                            NnueFeatureDelta& delta) {
  const GroupMasks changed = changed_groups(from, to);
  const NnueInputBits before = bits;
  std::uint32_t touched_words = 0;
  const auto clear = [&](int begin, int end) {
    bits.clear_range(begin, end);
    touched_words |= ((std::uint32_t{2} << ((end - 1) >> 6)) - 1) & ~((std::uint32_t{1} << (begin >> 6)) - 1);
  };
  for (int seat = 0; seat < 2; ++seat)
    for (std::uint32_t left = changed.seat_groups[seat]; left != 0; left &= left - 1) {
      const int g = std::countr_zero(left);
      const int begin = nnue_seat_feature(seat, static_cast<G>(g), 0);
      clear(begin, begin + kNnueSeatGroupSizes[g]);
    }
  for (std::uint32_t left = changed.global_groups; left != 0; left &= left - 1) {
    const int g = std::countr_zero(left);
    const int begin = nnue_global_feature(static_cast<GG>(g), 0);
    clear(begin, begin + kNnueGlobalGroupSizes[g]);
  }
  add_groups(config, to, changed, bits);
  delta.removed.clear();
  delta.added.clear();
  for (; touched_words != 0; touched_words &= touched_words - 1) {
    const int word = std::countr_zero(touched_words);
    const std::uint64_t flipped = before.words[word] ^ bits.words[word];
    for (std::uint64_t off = flipped & before.words[word]; off != 0; off &= off - 1)
      delta.removed.push_back(64 * word + std::countr_zero(off));
    for (std::uint64_t on = flipped & bits.words[word]; on != 0; on &= on - 1)
      delta.added.push_back(64 * word + std::countr_zero(on));
  }
}

}
