# Zeta

An engine for 1v1 Catan, using expectimax search over hidden cards, an NNUE evaluation and an endgame prover.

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