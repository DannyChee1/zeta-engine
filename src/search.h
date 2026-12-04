#pragma once

#include <cstdint>
#include <deque>
#include <limits>
#include <optional>
#include <vector>

#include "apply.h"
#include "nnue.h"

namespace zeta {

class TranspositionTable {
 public:
  struct Entry {
    std::uint64_t key = 0;
    double lower = 0;
    double upper = 1;
    Action best = Action::end_turn();
    int depth = -1;
    std::uint32_t generation = 0;
  };

  TranspositionTable() : entries_(kEntries) {}
  void new_search() { ++generation_; }
  const Entry* probe(std::uint64_t key) const;
  void store(std::uint64_t key, int depth, double lower, double upper, Action best);

 private:
  static constexpr std::size_t kEntries = std::size_t{1} << 16;

  std::vector<Entry> entries_;
  std::uint32_t generation_ = 1;
};

inline constexpr int kUnlimitedTurnActions = std::numeric_limits<int>::max();

struct Horizon {
  int turns = 0;
  int main_actions = 0;
};

Horizon horizon_after(const Horizon& horizon, Phase phase, Action action);

void drop_useless_trades(const GameConfig& config, const State& s, ActionList& actions);

class Searcher {
 public:
  Searcher(const GameConfig& config, int me, TranspositionTable& table, const NnueModel& leaf_model);
  Searcher(const GameConfig& config, int me, TranspositionTable& table, double horizon_value);

  void set_node_limit(std::int64_t limit) { node_limit_ = limit; }
  void set_turn_action_limit(int limit) { turn_action_limit_ = limit; }
  bool out_of_nodes() const { return out_of_nodes_; }
  std::int64_t nodes() const { return nodes_; }

  double value(const State& s, const Horizon& horizon, double alpha = 0.0, double beta = 1.0) {
    return search(s, horizon, alpha, beta, 0);
  }

 private:
  double search(const State& s, const Horizon& horizon, double alpha, double beta, int ply,
                std::optional<Action> first_action = std::nullopt);
  double chance_value(const State& s, const Horizon& horizon, double alpha, double beta, int ply);
  double horizon_value(const State& s) const;
  int table_depth(const Horizon& horizon) const;
  ActionList& actions_at(int ply);
  OutcomeList& outcomes_at(int ply);

  const GameConfig& config_;
  int me_;
  TranspositionTable& table_;
  const NnueModel* leaf_model_ = nullptr;
  double horizon_value_ = 0;
  bool useful_trades_only_ = false;
  int turn_action_limit_ = kUnlimitedTurnActions;
  std::int64_t node_limit_ = std::numeric_limits<std::int64_t>::max();
  std::int64_t nodes_ = 0;
  bool out_of_nodes_ = false;
  std::deque<ActionList> actions_by_ply_;
  std::deque<OutcomeList> outcomes_by_ply_;
};

}
