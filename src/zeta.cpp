#include "zeta.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <limits>
#include <numeric>
#include <optional>
#include <vector>

#include "hands.h"
#include "prover.h"

namespace zeta {
namespace {

constexpr std::int64_t kNodeBudget = 19'543;
constexpr std::array<int, 4> kSetupSettlementNodeMultipliers{26, 9, 9, 17};
constexpr std::array<int, 4> kSetupRoadNodeMultipliers{5, 12, 3, 7};
constexpr std::size_t kSetupSettlementSpotsAfterPass3 = 8;
constexpr int kMaxTurns = 8;
constexpr int kTurnActionLimit = 2;
constexpr std::size_t kMostEnumeratedHands = 24;
constexpr int kSampledHands = 16;
constexpr int kProverVpMargin = 4;
constexpr double kEqualValueTolerance = 1e-12;

struct Worlds {
  std::vector<WeightedHand> every_hand, hands;
  std::vector<State> states;
};

struct MoveValues {
  ActionList moves;
  std::vector<double> values;
};

bool within_points_of_winning(const PublicView& view, int vp_margin) {
  const int opponent = 1 - view.viewer;
  const int mine = total_vp(view.state.players[view.viewer]);
  const int theirs = view.state.players[opponent].visible_vp +
                     std::min(view.hidden_dev_card_count[opponent], view.unseen_dev_cards[kVictoryPoint]);
  return std::max(mine, theirs) + vp_margin >= kVpToWin;
}

Worlds worlds_for(const PublicView& view, Rng& rng) {
  Worlds worlds;
  worlds.every_hand = possible_hands(view);
  worlds.hands = worlds.every_hand.size() <= kMostEnumeratedHands
                     ? worlds.every_hand
                     : sample_by_weight(worlds.every_hand, kSampledHands, rng);
  for (const WeightedHand& hand : worlds.hands) worlds.states.push_back(world_with_hand(view, hand.cards));
  return worlds;
}

int node_multiplier(const State& s) {
  const int settlements = std::popcount(s.players[0].settlements | s.players[1].settlements);
  if (s.phase == Phase::SetupSettlement) return kSetupSettlementNodeMultipliers[settlements];
  if (s.phase == Phase::SetupRoad) return kSetupRoadNodeMultipliers[settlements - 1];
  return 1;
}

void keep_best(ActionList& moves, std::vector<double>& values, std::size_t count) {
  std::vector<std::size_t> best(moves.size());
  std::iota(best.begin(), best.end(), 0);
  std::stable_sort(best.begin(), best.end(), [&](std::size_t a, std::size_t b) { return values[a] > values[b]; });
  best.resize(count);
  std::sort(best.begin(), best.end());
  ActionList kept_moves;
  std::vector<double> kept_values;
  for (const std::size_t i : best) {
    kept_moves.push_back(moves[i]);
    kept_values.push_back(values[i]);
  }
  moves = std::move(kept_moves);
  values = std::move(kept_values);
}

MoveValues search_moves(const GameConfig& config, const PublicView& view, ActionList moves, const Worlds& worlds,
                        std::size_t kept_after_pass_3, const NnueModel& model, TranspositionTable& table) {
  table.new_search();
  Searcher searcher(config, view.viewer, table, model);
  const std::int64_t budget = kNodeBudget * node_multiplier(view.state);
  std::vector<double> values;
  for (int pass = 0; pass <= kMaxTurns + 1; ++pass) {
    const Horizon horizon{pass == 0 ? 0 : std::max(1, pass - 1), 0};
    searcher.set_turn_action_limit(pass <= 1 ? 1 : kTurnActionLimit);
    searcher.set_node_limit(pass == 0 ? std::numeric_limits<std::int64_t>::max() : budget);
    std::vector<double> candidate(moves.size(), 0.0);
    for (std::size_t w = 0; w < worlds.states.size() && !searcher.out_of_nodes(); ++w)
      for (std::size_t i = 0; i < moves.size() && !searcher.out_of_nodes(); ++i) {
        State child = worlds.states[w];
        apply(config, child, moves[i]);
        candidate[i] +=
            worlds.hands[w].weight * searcher.value(child, horizon_after(horizon, view.state.phase, moves[i]));
      }
    if (searcher.out_of_nodes()) break;
    values = std::move(candidate);
    if (pass == 3 && kept_after_pass_3 > 0 && moves.size() > kept_after_pass_3)
      keep_best(moves, values, kept_after_pass_3);
    if (searcher.nodes() >= budget) break;
  }
  return {std::move(moves), std::move(values)};
}

std::vector<int> threats_blocked(const GameConfig& config, const ActionList& moves, const PublicView& view,
                                 const State& world, const std::vector<WeightedHand>& hands) {
  std::vector<int> blocked(moves.size(), 0);
  const int me = view.viewer, opponent = 1 - me;
  const DevCardSwings now = dev_card_swings(view.state, opponent);
  std::vector<const DevCardCounts*> threats;
  for (const WeightedHand& hand : hands)
    if (hand_wins_next_turn(view.state, opponent, hand.cards, now)) threats.push_back(&hand.cards);
  if (threats.empty()) return blocked;
  for (std::size_t i = 0; i < moves.size(); ++i) {
    State child = world;
    apply(config, child, moves[i]);
    if (node_type(child) == NodeType::Terminal) {
      if (winner(child) == me) blocked[i] = static_cast<int>(threats.size());
      continue;
    }
    const DevCardSwings after = dev_card_swings(child, opponent);
    for (const DevCardCounts* hand : threats) blocked[i] += !hand_wins_next_turn(child, opponent, *hand, after);
  }
  return blocked;
}

Action searched_move(const GameConfig& config, const PublicView& view, Rng& rng, const NnueModel& model,
                     TranspositionTable& table) {
  ActionList legal = view.legal;
  State pooled = view.state;
  pooled.dev_deck = view.unseen_dev_cards;
  drop_useless_trades(config, pooled, legal);
  if (legal.size() == 1) return legal.front();
  const int me = view.viewer;
  const Worlds worlds = worlds_for(view, rng);
  for (const Action action : legal) {
    State child = worlds.states.front();
    apply(config, child, action);
    if (node_type(child) == NodeType::Terminal && winner(child) == me) return action;
  }
  const std::size_t spots = view.state.phase == Phase::SetupSettlement ? kSetupSettlementSpotsAfterPass3 : 0;
  const MoveValues searched = search_moves(config, view, std::move(legal), worlds, spots, model, table);
  const ActionList& moves = searched.moves;
  const std::vector<double>& values = searched.values;

  std::vector<int> blocked(moves.size(), 0);
  if (view.hidden_dev_card_count[1 - me] > 0 && view.state.current_player == me)
    blocked = threats_blocked(config, moves, view, worlds.states.front(), worlds.every_hand);
  const int most_blocked = *std::max_element(blocked.begin(), blocked.end());
  double best = -1;
  ActionList best_actions;
  for (std::size_t i = 0; i < moves.size(); ++i) {
    if (blocked[i] != most_blocked) continue;
    if (values[i] > best + kEqualValueTolerance) {
      best = values[i];
      best_actions.clear();
    }
    if (values[i] > best - kEqualValueTolerance) best_actions.push_back(moves[i]);
  }
  return best_actions[rng.below(best_actions.size())];
}

}

Action Zeta::choose(const GameConfig& config, const PublicView& view, Rng& rng) {
  if (view.legal.size() > 1 && within_points_of_winning(view, kProverVpMargin))
    if (const std::optional<Action> proven = proven_move(config, view, proof_table_)) return *proven;
  return searched_move(config, view, rng, model_, search_table_);
}

}
