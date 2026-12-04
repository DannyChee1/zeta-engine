#include "search.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace zeta {
namespace {

int ordering_rank(Action action) {
  switch (action.type()) {
    case ActionType::BuildCity:
      return 0;
    case ActionType::BuildSettlement:
    case ActionType::PlaceSettlement:
      return 1;
    case ActionType::Roll:
    case ActionType::PlayKnight:
    case ActionType::PlayRoadBuilding:
    case ActionType::PlayYearOfPlenty:
    case ActionType::PlayMonopoly:
      return 2;
    case ActionType::BuyDevCard:
    case ActionType::MoveRobber:
      return 3;
    case ActionType::BuildRoad:
    case ActionType::PlaceRoad:
      return 4;
    case ActionType::EndTurn:
      return 6;
    default:
      return 5;
  }
}

bool ends_turn(Phase phase, Action action) {
  return action == Action::end_turn() || (phase == Phase::SetupRoad && action.type() == ActionType::PlaceRoad);
}

bool is_build_or_trade(Action action) {
  const ActionType type = action.type();
  return type == ActionType::BuildRoad || type == ActionType::BuildSettlement || type == ActionType::BuildCity ||
         type == ActionType::Trade;
}

bool commute(Action first, Action second) {
  if (!is_build_or_trade(first) || !is_build_or_trade(second)) return false;
  const auto is = [&](ActionType a, ActionType b) { return first.type() == a && second.type() == b; };
  return !is(ActionType::Trade, ActionType::BuildSettlement) && !is(ActionType::BuildSettlement, ActionType::Trade);
}

std::uint64_t table_key(const State& s, std::optional<Action> first_action) {
  return first_action ? s.hash ^ (first_action->bits() + 1) * 0x9e3779b97f4a7c15ULL : s.hash;
}

std::optional<Action> opens_turn(const State& s, const Horizon& horizon, Action action, bool useful_trades_only) {
  if (s.phase != Phase::Main || horizon.main_actions != 0 || !is_build_or_trade(action)) return std::nullopt;
  if (useful_trades_only && action.type() == ActionType::Trade) return std::nullopt;
  return action;
}

struct BuildSpots {
  bool road = false, settlement = false, city = false, dev_card = false;
};

BuildSpots build_spots(const State& s, int player) {
  const PlayerState& me = s.players[player];
  BuildSpots spots;
  const EdgeMask roads = placeable_roads(s, player);
  spots.road = road_count(me) < kMaxRoads && any_edge(roads);
  if (std::popcount(me.settlements) < kMaxSettlements) {
    const std::uint64_t taken = all_buildings(s);
    for (std::uint64_t left = road_vertices(me); left != 0 && !spots.settlement; left &= left - 1)
      spots.settlement = settlement_spot_free(taken, std::countr_zero(left));
  }
  spots.city = me.settlements != 0 && std::popcount(me.cities) < kMaxCities;
  for (const int count : s.dev_deck) spots.dev_card |= count > 0;
  return spots;
}

int affordable_builds(const PlayerState& me, const BuildSpots& spots) {
  return (spots.road && can_afford(me, kRoadCost)) | (spots.settlement && can_afford(me, kSettlementCost)) << 1 |
         (spots.city && can_afford(me, kCityCost)) << 2 | (spots.dev_card && can_afford(me, kDevCardCost)) << 3;
}

void order_actions(ActionList& actions, const TranspositionTable::Entry* entry) {
  std::stable_sort(actions.begin(), actions.end(),
                   [](Action a, Action b) { return ordering_rank(a) < ordering_rank(b); });
  if (entry == nullptr) return;
  const auto known_best = std::find(actions.begin(), actions.end(), entry->best);
  if (known_best != actions.end()) std::rotate(actions.begin(), known_best, known_best + 1);
}

}

Horizon horizon_after(const Horizon& horizon, Phase phase, Action action) {
  if (ends_turn(phase, action)) return {horizon.turns - 1, 0};
  if (phase != Phase::Main) return horizon;
  return {horizon.turns, horizon.main_actions + 1};
}

void drop_useless_trades(const GameConfig& config, const State& s, ActionList& actions) {
  if (s.phase != Phase::Main) return;
  const PlayerState& me = s.players[s.to_act];
  const BuildSpots spots = build_spots(s, s.to_act);
  const int builds_before = affordable_builds(me, spots);
  const int hand = hand_size(me);
  std::erase_if(actions, [&](Action action) {
    if (action.type() != ActionType::Trade) return false;
    PlayerState after = me;
    const int ratio = trade_ratio(config, me, action.give());
    after.resources[action.give()] -= ratio;
    after.resources[action.get()] += 1;
    const bool enables_build = (affordable_builds(after, spots) & ~builds_before) != 0;
    const bool avoids_discard = hand > kMostCardsKeptOnSeven && hand - ratio + 1 <= kMostCardsKeptOnSeven;
    return !enables_build && !avoids_discard;
  });
}

const TranspositionTable::Entry* TranspositionTable::probe(std::uint64_t key) const {
  const Entry& entry = entries_[key & (kEntries - 1)];
  return entry.key == key && entry.generation == generation_ ? &entry : nullptr;
}

void TranspositionTable::store(std::uint64_t key, int depth, double lower, double upper, Action best) {
  entries_[key & (kEntries - 1)] = {key, lower, upper, best, depth, generation_};
}

Searcher::Searcher(const GameConfig& config, int me, TranspositionTable& table, const NnueModel& leaf_model)
    : config_(config), me_(me), table_(table), leaf_model_(&leaf_model), useful_trades_only_(true) {}

Searcher::Searcher(const GameConfig& config, int me, TranspositionTable& table, double horizon_value)
    : config_(config), me_(me), table_(table), horizon_value_(horizon_value) {}

ActionList& Searcher::actions_at(int ply) {
  while (static_cast<int>(actions_by_ply_.size()) <= ply) actions_by_ply_.emplace_back();
  return actions_by_ply_[ply];
}

OutcomeList& Searcher::outcomes_at(int ply) {
  while (static_cast<int>(outcomes_by_ply_.size()) <= ply) outcomes_by_ply_.emplace_back();
  return outcomes_by_ply_[ply];
}

int Searcher::table_depth(const Horizon& horizon) const {
  if (turn_action_limit_ == kUnlimitedTurnActions) return horizon.turns;
  return (horizon.turns * 16 + turn_action_limit_) * 16 + horizon.main_actions;
}

double Searcher::horizon_value(const State& s) const {
  if (leaf_model_ == nullptr) return horizon_value_;
  const double logit = nnue_logit_for_side_to_act(config_, s, *leaf_model_);
  return 1.0 / (1.0 + std::exp(-(s.to_act == me_ ? logit : -logit)));
}

double Searcher::search(const State& s, const Horizon& horizon, double alpha, double beta, int ply,
                        std::optional<Action> first_action) {
  if (++nodes_ > node_limit_) out_of_nodes_ = true;
  if (out_of_nodes_) return 0.5;
  switch (node_type(s)) {
    case NodeType::Terminal:
      return winner(s) == me_ ? 1.0 : 0.0;
    case NodeType::Chance:
      return chance_value(s, horizon, alpha, beta, ply);
    case NodeType::Decision:
      break;
  }
  if (horizon.turns <= 0) return horizon_value(s);

  ActionList& actions = actions_at(ply);
  if (s.phase == Phase::Main && horizon.main_actions >= turn_action_limit_) {
    actions.assign(1, Action::end_turn());
  } else {
    legal_actions(config_, s, actions);
    if (useful_trades_only_) drop_useless_trades(config_, s, actions);
  }
  if (first_action) {
    const ActionList& before = actions_at(ply - 1);
    std::erase_if(actions, [&](Action second) {
      return second.bits() < first_action->bits() && commute(*first_action, second) &&
             std::find(before.begin(), before.end(), second) != before.end();
    });
  }
  if (actions.size() == 1) {
    State child = s;
    apply(config_, child, actions.front());
    return search(child, horizon_after(horizon, s.phase, actions.front()), alpha, beta, ply + 1,
                  opens_turn(s, horizon, actions.front(), useful_trades_only_));
  }

  const int depth = table_depth(horizon);
  const std::uint64_t key = table_key(s, first_action);
  const TranspositionTable::Entry* entry = table_.probe(key);
  if (entry != nullptr && entry->depth == depth) {
    if (entry->lower >= beta) return entry->lower;
    if (entry->upper <= alpha) return entry->upper;
    if (entry->lower == entry->upper) return entry->lower;
  }
  order_actions(actions, entry);

  const bool maximizing = s.to_act == me_;
  double best = maximizing ? -1.0 : 2.0;
  Action best_action = actions.front();
  double low = alpha, high = beta;
  for (const Action action : actions) {
    State child = s;
    apply(config_, child, action);
    const double value = search(child, horizon_after(horizon, s.phase, action), low, high, ply + 1,
                                opens_turn(s, horizon, action, useful_trades_only_));
    if (out_of_nodes_) return 0.5;
    if (maximizing ? value > best : value < best) {
      best = value;
      best_action = action;
    }
    if (maximizing)
      low = std::max(low, value);
    else
      high = std::min(high, value);
    if (low >= high) break;
  }
  const double lower = best >= beta ? best : (best <= alpha ? 0.0 : best);
  const double upper = best <= alpha ? best : (best >= beta ? 1.0 : best);
  table_.store(key, depth, lower, upper, best_action);
  return best;
}

double Searcher::chance_value(const State& s, const Horizon& horizon, double alpha, double beta, int ply) {
  OutcomeList& outcomes = outcomes_at(ply);
  chance_outcomes(s, outcomes);
  double known = 0, unexplored = 1;
  for (const ChanceOutcome& outcome : outcomes) {
    const double p = static_cast<double>(outcome.numerator) / static_cast<double>(outcome.denominator);
    unexplored = std::max(0.0, unexplored - p);
    const double child_alpha = std::max(0.0, (alpha - known - unexplored) / p);
    const double child_beta = std::min(1.0, (beta - known) / p);
    State child = s;
    apply(config_, child, outcome.action);
    const double value = search(child, horizon, child_alpha, child_beta, ply + 1);
    if (out_of_nodes_) return 0.5;
    known += p * value;
    if (known + unexplored <= alpha) return known + unexplored;
    if (known >= beta) return known;
  }
  return known;
}

}
