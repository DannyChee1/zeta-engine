#pragma once

#include <array>
#include <cstdint>

#include "apply.h"
#include "random.h"

namespace zeta {

struct PublicView {
  int viewer = 0;
  State state;
  std::array<std::uint8_t, kNumDevCardTypes> unseen_dev_cards{};
  std::array<std::uint8_t, kNumPlayers> hidden_dev_card_count{};
  ActionList legal;
};

inline PublicView public_view(const GameConfig& config, const State& s, int viewer) {
  PublicView view;
  view.viewer = viewer;
  view.state = s;
  for (int c = 0; c < kNumDevCardTypes; ++c) {
    int unseen = s.dev_deck[c];
    for (int p = 0; p < kNumPlayers; ++p)
      if (p != viewer) unseen += s.players[p].dev_cards[c];
    view.unseen_dev_cards[c] = static_cast<std::uint8_t>(unseen);
  }
  view.state.dev_deck = {};
  for (int p = 0; p < kNumPlayers; ++p) {
    if (p == viewer) continue;
    int hidden = 0;
    for (const int count : s.players[p].dev_cards) hidden += count;
    view.hidden_dev_card_count[p] = static_cast<std::uint8_t>(hidden);
    view.state.players[p].dev_cards = {};
  }
  if (s.current_player != viewer) view.state.bought_this_turn = {};
  view.state.hash = compute_hash(view.state);
  legal_actions(config, s, view.legal);
  return view;
}

class Bot {
 public:
  virtual ~Bot() = default;
  virtual Action choose(const GameConfig& config, const PublicView& view, Rng& rng) = 0;
};

class RandomBot : public Bot {
 public:
  Action choose(const GameConfig&, const PublicView& view, Rng& rng) override {
    return view.legal[rng.below(view.legal.size())];
  }
};

}
