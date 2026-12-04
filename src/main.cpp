#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "match.h"
#include "text.h"
#include "zeta.h"

namespace zeta {
namespace {

constexpr const char* kWeightsPath = "zeta.json";
constexpr const char* kUsage =
    "usage:\n"
    "  zeta match --games N [--vs zeta|random] [--seed N]   Zeta plays N games against itself or a random bot\n"
    "  zeta play [--seat 0|1] [--seed N]                    you play Zeta in the terminal\n";

struct Arguments {
  std::string command;
  int games = 0;
  std::string opponent = "zeta";
  std::optional<std::uint64_t> seed;
  int seat = 0;
};

std::uint64_t parse_number(const std::string& text, const std::string& option) {
  if (text.empty() || !std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isdigit(c); }))
    throw std::invalid_argument(option + " needs a whole number, not \"" + text + "\"");
  return std::stoull(text);
}

Arguments parse_arguments(int argc, char** argv) {
  if (argc < 2) throw std::invalid_argument("no command");
  Arguments args;
  args.command = argv[1];
  if (args.command != "match" && args.command != "play")
    throw std::invalid_argument("unknown command \"" + args.command + "\"");
  for (int i = 2; i < argc; i += 2) {
    const std::string option = argv[i];
    if (i + 1 >= argc) throw std::invalid_argument(option + " needs a value");
    const std::string value = argv[i + 1];
    if (option == "--seed") {
      args.seed = parse_number(value, option);
    } else if (option == "--games" && args.command == "match") {
      args.games = static_cast<int>(std::min<std::uint64_t>(parse_number(value, option), 1'000'000));
    } else if (option == "--vs" && args.command == "match") {
      args.opponent = value;
    } else if (option == "--seat" && args.command == "play") {
      if (value != "0" && value != "1") throw std::invalid_argument("--seat takes 0 or 1");
      args.seat = value == "1";
    } else {
      throw std::invalid_argument("unknown option " + option + " for " + args.command);
    }
  }
  if (args.command == "match" && (args.games <= 0 || args.games % 2 != 0))
    throw std::invalid_argument("match needs --games N, a positive even number (seats swap in pairs)");
  return args;
}

std::unique_ptr<Bot> make_opponent(const std::string& name, const NnueModel& model) {
  if (name == "zeta") return std::make_unique<Zeta>(model);
  if (name == "random") return std::make_unique<RandomBot>();
  throw std::invalid_argument("--vs takes zeta or random, not \"" + name + "\"");
}

void match(const Arguments& args) {
  const NnueModel model(kWeightsPath);
  const std::uint64_t seed = args.seed.value_or(1);
  const int pairs = args.games / 2;
  const int threads = std::clamp(static_cast<int>(std::thread::hardware_concurrency()), 1, pairs);
  std::vector<std::unique_ptr<Bot>> zetas, opponents;
  for (int t = 0; t < threads; ++t) {
    zetas.push_back(std::make_unique<Zeta>(model));
    opponents.push_back(make_opponent(args.opponent, model));
  }
  std::vector<std::array<double, 2>> scores(static_cast<std::size_t>(pairs));
  std::atomic<int> next_pair{0};
  std::exception_ptr failure;
  std::mutex failure_mutex;
  const auto start = std::chrono::steady_clock::now();
  const auto worker = [&](Bot& zeta, Bot& opponent) {
    try {
      for (int pair = next_pair++; pair < pairs; pair = next_pair++)
        scores[static_cast<std::size_t>(pair)] = play_pair(seed, pair, zeta, opponent);
    } catch (...) {
      const std::lock_guard lock(failure_mutex);
      if (!failure) failure = std::current_exception();
      next_pair = pairs;
    }
  };
  std::vector<std::thread> pool;
  for (int t = 0; t < threads; ++t) pool.emplace_back(worker, std::ref(*zetas[t]), std::ref(*opponents[t]));
  for (std::thread& thread : pool) thread.join();
  if (failure) std::rethrow_exception(failure);

  int zeta_wins = 0, opponent_wins = 0, unfinished = 0;
  for (const std::array<double, 2>& pair : scores)
    for (const double score : pair) {
      if (score == 1.0) ++zeta_wins;
      if (score == 0.0) ++opponent_wins;
      if (score == 0.5) ++unfinished;
    }
  const double score = (zeta_wins + 0.5 * unfinished) / args.games;
  const double margin = 1.96 * std::sqrt(score * (1 - score) / args.games);
  const std::string opponent = args.opponent == "zeta" ? "the other zeta" : args.opponent;
  std::printf("%d games of zeta vs %s, seed %llu, seats swapped on a new board every 2 games\n", args.games,
              opponent.c_str(), static_cast<unsigned long long>(seed));
  std::printf("  zeta won %d, %s won %d, %d stopped at %d actions\n", zeta_wins, opponent.c_str(), opponent_wins,
              unfinished, kMaxActionsPerGame);
  std::printf("  zeta scores %.1f%% +/- %.1f%% (95%%)\n", 100 * score, 100 * margin);
  std::printf("  %.1f s on %d thread%s\n",
              std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), threads,
              threads == 1 ? "" : "s");
}

void print_moves(const PublicView& view) {
  for (std::size_t i = 0; i < view.legal.size(); ++i)
    std::printf("  %2zu. %s\n", i + 1, describe_action(view.legal[i], view.viewer).c_str());
}

std::optional<Action> typed_move(const PublicView& view, const std::string& typed) {
  const bool number = !typed.empty() && typed.size() <= 4 &&
                      std::all_of(typed.begin(), typed.end(), [](unsigned char c) { return std::isdigit(c); });
  if (number) {
    const std::size_t index = std::stoul(typed);
    if (index >= 1 && index <= view.legal.size()) return view.legal[index - 1];
    return std::nullopt;
  }
  for (const Action move : view.legal) {
    const std::string text = describe_action(move, view.viewer);
    if (text == typed || text == "P" + std::to_string(view.viewer) + " " + typed) return move;
  }
  return std::nullopt;
}

std::optional<Action> read_move(const GameConfig& config, const PublicView& view) {
  std::string line;
  while (std::cout << "> " << std::flush && std::getline(std::cin, line)) {
    line.erase(0, line.find_first_not_of(" \t"));
    line.erase(line.find_last_not_of(" \t\r") + 1);
    if (line == "quit") return std::nullopt;
    if (line == "board")
      std::cout << draw_board(config, view.state) << describe_view(view);
    else if (line == "indices")
      std::cout << draw_board_indices();
    else if (line == "moves")
      print_moves(view);
    else if (const std::optional<Action> move = typed_move(view, line))
      return move;
    else
      std::printf("type a move's number (1 to %zu) or text, or: board, indices, moves, quit\n", view.legal.size());
  }
  return std::nullopt;
}

void play(const Arguments& args) {
  const NnueModel model(kWeightsPath);
  const std::uint64_t seed = args.seed.value_or(std::random_device{}() % 1'000'000);
  const int you = args.seat;
  Rng rng(seed);
  const GameConfig config = make_game_config(random_board(rng));
  Zeta zeta(model);
  State s = initial_state(config);
  OutcomeList outcomes;
  std::printf("seed %llu: you are P%d, zeta is P%d; first to %d VP wins\n"
              "type a move's number or text, or: board, indices, moves, quit\n",
              static_cast<unsigned long long>(seed), you, 1 - you, kVpToWin);
  bool zeta_moved = true;
  while (node_type(s) != NodeType::Terminal) {
    const State before = s;
    Action step = Action::end_turn();
    if (node_type(s) == NodeType::Chance) {
      chance_outcomes(s, outcomes);
      step = sample_outcome(outcomes, rng);
    } else if (s.to_act != you) {
      step = zeta.choose(config, public_view(config, s, s.to_act), rng);
      zeta_moved = true;
    } else {
      const PublicView view = public_view(config, s, you);
      step = view.legal.front();
      if (view.legal.size() > 1) {
        if (zeta_moved) std::cout << "\n" << draw_board(config, view.state);
        zeta_moved = false;
        std::printf("\n%s", describe_view(view).c_str());
        print_moves(view);
        const std::optional<Action> move = read_move(config, view);
        if (!move) return;
        step = *move;
      }
    }
    std::printf("  %s\n", describe_step_for(before, step, you).c_str());
    apply(config, s, step);
  }
  std::cout << "\n" << draw_board(config, s);
  std::printf("%s: P0 %d VP, P1 %d VP\n", winner(s) == you ? "you win" : "zeta wins", total_vp(s.players[0]),
              total_vp(s.players[1]));
}

}
}

int main(int argc, char** argv) {
  try {
    const zeta::Arguments args = zeta::parse_arguments(argc, argv);
    if (args.command == "match")
      zeta::match(args);
    else
      zeta::play(args);
    return 0;
  } catch (const std::invalid_argument& error) {
    std::fprintf(stderr, "error: %s\n%s", error.what(), zeta::kUsage);
  } catch (const std::exception& error) {
    std::fprintf(stderr, "error: %s\n", error.what());
  }
  return 1;
}
