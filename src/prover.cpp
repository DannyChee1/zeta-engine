#include "prover.h"

#include <algorithm>

namespace zeta {
namespace {

constexpr std::int64_t kProofNodeBudget = 20'000;
constexpr int kProofTurns = 2;
constexpr double kCertaintyTolerance = 1e-9;
constexpr double kTieTolerance = 1e-12;

State unseen_cards_in_deck(const PublicView& view) {
  State s = view.state;
  const int opponent = 1 - view.viewer;
  s.dev_deck = view.unseen_dev_cards;
  s.reserved_dev_cards = view.hidden_dev_card_count[opponent];
  s.players[opponent].dev_cards = {};
  return s;
}

State pessimistic_world(const PublicView& view) {
  State s = unseen_cards_in_deck(view);
  const int opponent = 1 - view.viewer;
  for (int c = 0; c < kNumDevCardTypes; ++c)
    s.players[opponent].dev_cards[c] = std::min(view.hidden_dev_card_count[opponent], view.unseen_dev_cards[c]);
  const int vp_cards_short_of_winning = kVpToWin - 1 - view.state.players[opponent].visible_vp;
  s.players[opponent].dev_cards[kVictoryPoint] = static_cast<std::uint8_t>(
      std::clamp<int>(s.players[opponent].dev_cards[kVictoryPoint], 0, std::max(0, vp_cards_short_of_winning)));
  s.dev_draw[view.viewer] = dev_draw_chosen_by(opponent);
  s.dev_draw[opponent] = DevDraw::OneOfEach;
  s.hash = compute_hash(s);
  return s;
}

State optimistic_world(const PublicView& view) {
  State s = unseen_cards_in_deck(view);
  s.dev_draw[view.viewer] = dev_draw_chosen_by(view.viewer);
  s.dev_draw[1 - view.viewer] = DevDraw::Worthless;
  s.hash = compute_hash(s);
  return s;
}

class Pass {
 public:
  Pass(const GameConfig& config, const State& s, double horizon_value, std::int64_t node_limit,
       TranspositionTable& table)
      : config_(config), s_(s), searcher_(config, s.to_act, table, horizon_value) {
    table.new_search();
    searcher_.set_node_limit(node_limit);
  }

  double value(Action action, double alpha, double beta) {
    State child = s_;
    apply(config_, child, action);
    return searcher_.value(child, horizon_after({kProofTurns, 0}, s_.phase, action), alpha, beta);
  }
  bool out_of_nodes() const { return searcher_.out_of_nodes(); }
  std::int64_t nodes() const { return searcher_.nodes(); }

 private:
  const GameConfig& config_;
  const State& s_;
  Searcher searcher_;
};

struct ForcedResult {
  std::optional<Action> winning_move;
  bool worth_a_proof = false;
  std::int64_t nodes = 0;
};

ForcedResult forced_result(const GameConfig& config, const State& low_world, const State& high_world,
                           const ActionList& legal, TranspositionTable& table) {
  ForcedResult forced;
  Pass lower(config, low_world, 0.0, kProofNodeBudget, table);
  for (const Action action : legal) {
    const double value = lower.value(action, 1.0 - kCertaintyTolerance, 1.0);
    if (lower.out_of_nodes()) break;
    if (value > 1.0 - kCertaintyTolerance) {
      forced.winning_move = action;
      break;
    }
  }
  forced.nodes = lower.nodes();
  if (lower.out_of_nodes() || forced.winning_move) return forced;

  Pass upper(config, high_world, 1.0, kProofNodeBudget - forced.nodes, table);
  bool every_move_loses = true;
  for (const Action action : legal) {
    const double value = upper.value(action, 0.0, kCertaintyTolerance);
    if (upper.out_of_nodes() || value >= kCertaintyTolerance) {
      every_move_loses = false;
      break;
    }
  }
  forced.nodes += upper.nodes();
  forced.worth_a_proof = !upper.out_of_nodes() && !every_move_loses;
  return forced;
}

std::optional<Action> proven_best_move(const GameConfig& config, const State& low_world, const State& high_world,
                                       const ActionList& legal, std::int64_t node_limit, TranspositionTable& table) {
  Pass lower(config, low_world, 0.0, node_limit, table);
  Action best_move = Action::end_turn();
  double best_lower = -1;
  for (const Action action : legal) {
    const double value = lower.value(action, std::max(best_lower, 0.0), 1.0);
    if (lower.out_of_nodes()) return std::nullopt;
    if (value > best_lower) {
      best_move = action;
      best_lower = value;
    }
    if (best_lower == 1.0) break;
  }

  Pass upper(config, high_world, 1.0, node_limit - lower.nodes(), table);
  if (best_lower != 1.0) upper.value(best_move, 0.0, 1.0);
  double highest_other_upper = 0;
  for (const Action action : legal) {
    if (action == best_move) continue;
    const double threshold = std::min(highest_other_upper, best_lower);
    if (threshold >= 1.0) break;
    const double value = upper.value(action, threshold, 1.0);
    if (upper.out_of_nodes() || value > best_lower + kTieTolerance) return std::nullopt;
    highest_other_upper = std::max(highest_other_upper, value);
  }
  if (upper.out_of_nodes()) return std::nullopt;
  return best_move;
}

}

std::optional<Action> proven_move(const GameConfig& config, const PublicView& view, TranspositionTable& table) {
  const State low_world = pessimistic_world(view), high_world = optimistic_world(view);
  ActionList legal;
  legal_actions(config, low_world, legal);
  const ForcedResult forced = forced_result(config, low_world, high_world, legal, table);
  if (forced.winning_move || !forced.worth_a_proof) return forced.winning_move;
  return proven_best_move(config, low_world, high_world, legal, kProofNodeBudget - forced.nodes, table);
}

}
