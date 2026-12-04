#pragma once

#include "bot.h"
#include "nnue.h"
#include "search.h"

namespace zeta {

class Zeta : public Bot {
 public:
  explicit Zeta(const NnueModel& model) : model_(model) {}
  Action choose(const GameConfig& config, const PublicView& view, Rng& rng) override;

 private:
  const NnueModel& model_;
  TranspositionTable search_table_;
  TranspositionTable proof_table_;
};

}
