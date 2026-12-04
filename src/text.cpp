#include "text.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace zeta {
namespace {

constexpr std::array<std::string_view, kNumResources> kResourceNames{"brick", "wood", "sheep", "wheat", "ore"};
constexpr std::array<std::string_view, kNumDevCardTypes> kDevCardNames{"knight", "victory_point", "road_building",
                                                                       "year_of_plenty", "monopoly"};
constexpr std::array<std::string_view, 11> kPhaseNames{"setup_settlement", "setup_road", "pre_roll", "dice_roll",
                                                       "discard", "move_robber", "steal", "main",
                                                       "dev_card_draw", "road_building", "game_over"};

constexpr int kMarginRows = 3;
constexpr int kMarginCols = 8;
constexpr int kRows = 32 + 2 * kMarginRows + 1;
constexpr int kCols = 40 + 2 * kMarginCols + 1;

struct Cell {
  int row;
  int col;
};

Cell cell_at(Point p) { return {(p.y + 8) * 2 + kMarginRows, (p.x + 5) * 4 + kMarginCols}; }

class Canvas {
 public:
  void put(Cell at, std::string_view text) {
    if (at.row < 0 || at.row >= kRows) return;
    for (std::size_t i = 0; i < text.size(); ++i) {
      const int col = at.col + static_cast<int>(i);
      if (0 <= col && col < kCols) rows_[at.row][col] = text[i];
    }
  }

  void put_centered(Cell at, std::string_view text) {
    put({at.row, at.col - static_cast<int>(text.size()) / 2}, text);
  }

  std::string str() const {
    std::string out;
    for (const std::string& row : rows_) {
      out += row.substr(0, row.find_last_not_of(' ') + 1);
      out += '\n';
    }
    return out;
  }

 private:
  std::vector<std::string> rows_ = std::vector<std::string>(kRows, std::string(kCols, ' '));
};

std::string_view resource_name(Resource resource) { return kResourceNames.at(resource); }

std::string seat(int player) { return "P" + std::to_string(player); }

std::string draw(const GameConfig* config, const State* s) {
  Canvas canvas;

  for (int e = 0; e < kNumEdges; ++e) {
    const auto [a, b] = kTopology.edge_vertices[e];
    const Point pa = kTopology.vertex_point[a], pb = kTopology.vertex_point[b];
    const Cell ca = cell_at(pa), cb = cell_at(pb);
    const Cell middle{(ca.row + cb.row) / 2, (ca.col + cb.col) / 2};
    char owner = '\0';
    if (s)
      for (int p = 0; p < kNumPlayers; ++p)
        if (has_road(s->players[p], e)) owner = static_cast<char>('0' + p);
    if (pa.x == pb.x) {
      for (int row = std::min(ca.row, cb.row) + 1; row < std::max(ca.row, cb.row); ++row)
        canvas.put({row, ca.col}, std::string(1, owner ? owner : '|'));
    } else if (s) {
      const char shape = (pb.x - pa.x) * (pb.y - pa.y) > 0 ? '\\' : '/';
      canvas.put(middle, std::string(1, owner ? owner : shape));
    }
    if (!s) canvas.put_centered(middle, "e" + std::to_string(e));
  }

  for (int v = 0; v < kNumVertices; ++v) {
    std::string text = s ? "." : std::to_string(v);
    if (s)
      for (int p = 0; p < kNumPlayers; ++p) {
        if (has_bit(s->players[p].settlements, v)) text = {'s', static_cast<char>('0' + p)};
        if (has_bit(s->players[p].cities, v)) text = {'c', static_cast<char>('0' + p)};
      }
    canvas.put(cell_at(kTopology.vertex_point[v]), text);
  }

  for (int h = 0; h < kNumHexes; ++h) {
    const Cell center = cell_at(detail::hex_center(kTopology.hex_coord[h]));
    if (!s) {
      canvas.put_centered(center, "h" + std::to_string(h));
      continue;
    }
    const Resource resource = config->board.hex_resource[h];
    if (resource != kNoResource)
      canvas.put_centered({center.row - 1, center.col}, std::to_string(config->board.hex_number[h]));
    canvas.put_centered(center, resource == kNoResource ? "desert" : resource_name(resource));
    if (h == s->robber_hex) canvas.put_centered({center.row + 1, center.col}, "robber");
  }

  if (!s) return canvas.str();
  for (int p = 0; p < kNumPorts; ++p) {
    const auto [land_hex, side] = detail::kPortSides[p];
    const HexCoord land = kTopology.hex_coord[land_hex];
    const HexCoord step = detail::kSideSteps[side];
    const Cell sea = cell_at(detail::hex_center({land.q + step.q, land.r + step.r}));
    const Resource resource = config->board.port_resource[p];
    canvas.put_centered(sea, resource == kNoResource ? "3:1" : "2:1");
    if (resource != kNoResource) canvas.put_centered({sea.row + 1, sea.col}, resource_name(resource));
  }
  return canvas.str();
}

}

std::string draw_board(const GameConfig& config, const State& s) { return draw(&config, &s); }

std::string draw_board_indices() { return draw(nullptr, nullptr); }

std::string describe_action(Action action, int actor) {
  const std::string who = seat(actor);
  switch (action.type()) {
    case ActionType::PlaceSettlement: return who + " places a settlement on vertex " + std::to_string(action.vertex());
    case ActionType::PlaceRoad: return who + " places a road on edge " + std::to_string(action.edge());
    case ActionType::Roll: return who + " rolls";
    case ActionType::BuildRoad: return who + " builds a road on edge " + std::to_string(action.edge());
    case ActionType::BuildSettlement: return who + " builds a settlement on vertex " + std::to_string(action.vertex());
    case ActionType::BuildCity: return who + " builds a city on vertex " + std::to_string(action.vertex());
    case ActionType::BuyDevCard: return who + " buys a dev card";
    case ActionType::PlayKnight: return who + " plays a knight";
    case ActionType::PlayRoadBuilding: return who + " plays road building";
    case ActionType::PlayYearOfPlenty: {
      std::string text = who + " plays year of plenty for " + std::string(resource_name(action.resource()));
      if (action.second_resource() != kNoResource) text += " and " + std::string(resource_name(action.second_resource()));
      return text;
    }
    case ActionType::PlayMonopoly: return who + " plays monopoly on " + std::string(resource_name(action.resource()));
    case ActionType::MoveRobber: {
      std::string text = who + " moves the robber to hex " + std::to_string(action.hex());
      if (action.victim() != kNoPlayer) text += " and robs " + seat(action.victim());
      return text;
    }
    case ActionType::Discard: {
      std::string text = who + " discards";
      for (int r = 0; r < kNumResources; ++r)
        if (action.discard_count(r) > 0)
          text += " " + std::string(resource_name(Resource(r))) + " " + std::to_string(action.discard_count(r));
      return text;
    }
    case ActionType::Trade:
      return who + " trades " + std::string(resource_name(action.give())) + " for " +
             std::string(resource_name(action.get()));
    case ActionType::EndTurn: return who + " ends the turn";
    case ActionType::DiceTotal: return "dice: " + std::to_string(action.dice_total());
    case ActionType::DevCardDrawn: return who + " draws " + std::string(kDevCardNames.at(action.dev_card()));
    case ActionType::ResourceStolen: return who + " steals " + std::string(resource_name(action.resource()));
  }
  throw std::logic_error("unknown action type");
}

std::string describe_step_for(const State& before, Action action, int viewer) {
  if (action.type() == ActionType::DevCardDrawn && before.to_act != viewer)
    return seat(before.to_act) + " draws a dev card";
  return describe_action(action, before.to_act);
}

std::string describe_view(const PublicView& view) {
  const State& s = view.state;
  std::string text;
  for (int p = 0; p < kNumPlayers; ++p) {
    const PlayerState& player = s.players[p];
    const bool own = p == view.viewer;
    text += seat(p) + " (" + (own ? "you" : "zeta") + "): " +
            std::to_string(player.visible_vp + (own ? player.dev_cards[kVictoryPoint] : 0)) +
            (own ? " VP" : " visible VP") + ", road " + std::to_string(player.road_length) + ", knights " +
            std::to_string(player.knights_played) + "; hand";
    for (int r = 0; r < kNumResources; ++r)
      if (player.resources[r] > 0)
        text += " " + std::string(resource_name(Resource(r))) + " " + std::to_string(player.resources[r]);
    if (own) {
      text += "; dev cards";
      for (int c = 0; c < kNumDevCardTypes; ++c)
        if (player.dev_cards[c] > 0)
          text += " " + std::string(kDevCardNames.at(c)) + " " + std::to_string(player.dev_cards[c]);
    } else {
      text += "; " + std::to_string(view.hidden_dev_card_count[p]) + " unrevealed dev cards";
    }
    text += "\n";
  }
  const auto holder = [](int player) { return player == kNoPlayer ? std::string("nobody") : seat(player); };
  return text + "Longest Road: " + holder(s.longest_road_holder) + ", Largest Army: " +
         holder(s.largest_army_holder) + ", phase " + std::string(kPhaseNames.at(static_cast<int>(s.phase))) + "\n";
}

}
