# Zeta

An engine for 1v1 Catan, using expectimax search over hidden cards, an NNUE evaluation and an endgame prover.

## Features

- Exact chance handling: dice, card draws and steals are averaged by probability
- Hidden-card evaluator: plans against every development hand the opponent could hold
- NNUE evaluation: ~900 inputs
- Trained by self-play with TD(λ) targets

## Results

Against [Catanatron](https://github.com/bcollazo/catanatron)'s AlphaBeta, 400 games:

| AlphaBeta setting | Zeta win rate | AlphaBeta time/move | Zeta time/move |
|---|---|---|---|
| Default | **86%** | 55 ms | 12 ms |
| Greater depth | **86%** | 1,006 ms | 11 ms |

## Usage

```bash
cmake -B build && cmake --build build -j
./build/zeta match --games 100 --vs random   # Zeta vs a random (or --vs zeta)
./build/zeta play                            # play in terminal
```

Run from this folder (it needs `zeta.json`).

To add your own bot, subclass `Bot` in `src/bot.h`, register it in `make_opponent()` in `src/main.cpp`, and pass its name to `--vs`.

## License

Code: GPL-3.0. Weights (`zeta.json`): CC BY-NC 4.0.