#include "match.h"

namespace zeta {

int play_game(const GameConfig& config, const std::array<Bot*, 2>& seats, Rng& rng) {
  State s = initial_state(config);
  OutcomeList outcomes;
  for (int count = 0; count < kMaxActionsPerGame; ++count) {
    switch (node_type(s)) {
      case NodeType::Terminal:
        return winner(s);
      case NodeType::Decision: {
        const int seat = s.to_act;
        apply(config, s, seats[seat]->choose(config, public_view(config, s, seat), rng));
        break;
      }
      case NodeType::Chance:
        chance_outcomes(s, outcomes);
        apply(config, s, sample_outcome(outcomes, rng));
        break;
    }
  }
  return node_type(s) == NodeType::Terminal ? winner(s) : -1;
}

std::array<double, 2> play_pair(std::uint64_t seed, int index, Bot& first, Bot& second) {
  Rng pair_rng(splitmix64(seed + static_cast<std::uint64_t>(index)));
  const GameConfig config = make_game_config(random_board(pair_rng));
  std::array<double, 2> first_scores{};
  for (int game = 0; game < 2; ++game) {
    Rng rng = pair_rng;
    const std::array<Bot*, 2> seats = game == 0 ? std::array<Bot*, 2>{&first, &second} : std::array<Bot*, 2>{&second, &first};
    const int winner_seat = play_game(config, seats, rng);
    first_scores[game] = winner_seat < 0 ? 0.5 : (winner_seat == game ? 1.0 : 0.0);
  }
  return first_scores;
}

}
