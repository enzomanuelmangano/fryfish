# The tools

The engine is in `packages/fryfish`; paths here start from it. Everything in `tools/` runs on a computer and only `uci.cpp` is in the package. How the engine works, what was measured and what not to do again: `engine.md`.

```sh
cd packages/fryfish/tools
./build.sh ../build                              # every tool and test below, into build/
./test.sh build                                  # the tests
./match.py ../build/uci <old uci> --games 1000   # is this engine stronger than that one
```

## The tests

| | |
| --- | --- |
| `tests/rules.cpp` | the rules of chess against published counts |
| `tests/engine.cpp` | network, search, levels, time limits, 60,000 damaged inputs |
| `react-native-fryfish/tests` | the module's queue and thread, used from several threads at once |
| `tests/answers.cpp` | fixed questions, compared with `answers.json` |
| `tests/puzzles.cpp` | 1,500 Lichess puzzles (CC0), from 500 to 3000: at least 88% |
| `example/` | the packed `react-native-fryfish` in a real app, asked the same questions as `answers.json` |

On every push CI runs them on x86, arm, Mac and 32 bits, watches memory and threads, and runs the app on an iOS simulator and an Android emulator. On a pull request the new engine also plays the old one.

A change that is meant to move the answers: `build/answers > tests/answers.json`, and raise the share of puzzles in `ci.yml` if it went up.

All 6 million puzzles of Lichess: the `all puzzles` workflow, by hand.

## The levels

```sh
./calibrate.py ../build <yardstick> <fastchess> <openings.epd>
../build/ladder levels 400                            # check: every level against the one below
```

`calibrate.py` writes `cpp/levels.h`. **Run it after any change to the network, the search or `player.cpp`**: those move every level. The yardstick is a UCI engine with `UCI_Elo`, used on this computer to say where 1400–3100 are; nothing of it reaches the app or the network.

## The network

Trained on the engine's own games only.

```sh
../build/selfplay0 gen0.bin 27000000 10 2000          # games with the hand-written evaluation (bootstrap.cpp), about an hour
../build/train net.net 16 24 0.3 10 gen0.bin          # epochs, positions per epoch (M), weight of the result, threads
./embed.py net.net                               # writes cpp/network-weights.cpp
```

That is the network that ships. To go further, games played with it teach the next one: `FRYFISH_NETWORK=net.net ../build/selfplay gen1.bin 40000000 10 3000`, then `train` on both files.

Few positions make it learn them by heart: 3M gave a network weaker than the hand-written evaluation. Watch `held-out` in the log. `FRYFISH_NETWORK` makes any tool use a network file instead of the one compiled in, so a new one is played against the old before it is embedded.

A new network also has its own unit: `unit.py` prints the numbers for `centipawns`. Then calibrate the levels again.
