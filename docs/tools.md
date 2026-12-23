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
| `tests/rules.cpp` | the rules of chess against published counts, and what a glance at the board sees |
| `tests/engine.cpp` | network, search, levels, time limits, 60,000 damaged inputs |
| `react-native-fryfish/tests` | the module's queue and thread, used from several threads at once |
| `tests/answers.cpp` | fixed questions, compared with `answers.json` |
| `tests/puzzles.cpp` | 1,500 Lichess puzzles (CC0), from 500 to 3000, each move asked from an empty memory: at least 94.5% |
| `example/` | the packed `react-native-fryfish` in a real app, asked the same questions as `answers.json` |

On every push CI runs them on x86, arm, Mac and 32 bits, watches memory and threads, and runs the app on an iOS simulator and an Android emulator. On a pull request the new engine also plays the old one, 1,000 games: it fails when it measures more than 20 points weaker, so 30 points are caught 7 times in 8, and 10 points once in 8.

A change that is meant to move the answers: `build/answers > tests/answers.json`, and raise the share of puzzles in `ci.yml` if it went up.

All 6 million puzzles of Lichess: the `all puzzles` workflow, by hand. 0.1.0-beta.1, at 60,000 positions a move, solves 98.2% of 6,217,718:

| Rating | 500 | 1000 | 1500 | 2000 | 2500 | 3000 |
| --- | --- | --- | --- | --- | --- | --- |
| Solved | 99.9% | 99.7% | 98.9% | 95.0% | 83.1% | 56.2% |

## Is a change worth it

One change at a time, against a build kept from before it: quality up at the same energy, or energy down at the same quality.

```sh
../build/duel new/uci old/uci openings.txt low=0 high=8          # stronger? stops when it is sure enough
../build/energy new/uci ../tests/questions.txt 3                 # energy, processor time and positions for each kind of question
../build/exam ask new.txt boards.txt new/uci 2 600000 0          # its answers: lines, positions, milliseconds (0: no limit)
../build/exam judge seen.txt <judge> 4000000 4 advice new.txt    # a stronger engine looks at what it has not seen yet
../build/exam tell seen.txt advice new.txt old.txt               # advice, bar, mates and what the lines promise
../build/exam tell seen.txt moves old.txt new.txt                # what each move of a game costs, the others held against the first
```

- `duel` plays the same openings with both colours and empties the memory before each move, as a module that is asked one question at a time does. 3,000 games see 10 points, 12,000 see 5.
- **A gain at 8,000 positions is a guess for 400,000.** Keep nothing before a match at 40,000 or more, and the exam at the limits of a real app.
- `moves` is for boards that follow each other in games, one part of a game after the other: how far the engine is from the judge on the score before a move less the one after, which is all a review of a game says. 2,400 moves see a difference of 0.15 points on an error of about 4, in a few minutes where games take hours. The judge looks with the same word: `exam judge … moves …`.
- `energy` reads what macOS counts for the engine's process. While other programs run the same engine can cost 10% more: ask the two in turns and compare them with each other, never with a number of another day. It asks the fixed boards of `tests/questions.txt` at the limits of a real app.
- The judge's answers stay in their file and are never asked twice, so a second engine costs only the moves where it differs.
- `../build/puzzles hard.csv 60000 0 5`, with some 3,000 of the puzzles Lichess rates 1900 or more in `hard.csv`: in a minute, whether it sees more tactics. That is not strength: changes that solved more of them have lost games.
- `setoption name Explain value false`: every position is spent, no answer ends early. `duel` plays so, to compare at equal positions.
- `taskpolicy -b` in front of a command keeps it on the slow cores, as `background` does in the module.

The same ruler for every version, in one table: how many positions the judge needs to be as strong, advice and bar at five limits, energy of an answer and of a whole game reviewed, puzzles by rating. About an hour and a half on five threads, and it goes on from where it was stopped.

```sh
./proof.py out <name> ../build/uci --judge <judge> --openings openings.txt --boards boards.txt
```

## The numbers of the search

`cpp/numbers.h` has them all: how much less a late move is searched, how far ahead is far enough, how fast it learns. They are never moved by hand, because they lean on each other:

```sh
./tune.sh openings.txt                                           # 15,000 pairs of games, 45 minutes on 5 threads
```

It can be stopped and goes on from where it was, and writes `numbers.h` at the end. Then a match against the engine before, as for any change. Run it again after a new network, whose centipawns they are in.

## The order of the moves

`cpp/order-numbers.h` says how much each sign (the piece leaves an attack, walks into one, gives check, goes next to the king…) makes a move likely to be the good one. It is learnt from the engine's own searches: at a few of the positions they go through every move is tried, and the numbers move until the ones that cut are the ones that looked good.

```sh
./order.sh boards.txt                                            # some thousands of positions from real games, 2 minutes on 5 threads
```

It prints how often the first move is right, and how many are tried before one is, on positions it did not learn from. Then a match, as always. Run it again after a new network.

## The levels

```sh
./calibrate.py ../build <yardstick> <fastchess> <openings.epd>
../build/ladder levels 400                            # check: every level against the one below
```

`calibrate.py` writes `cpp/levels.h`. With `--log FILE` every result is kept there: stopped, the same command goes on, and a second time only the arithmetic is done again. **Run it after any change to the network, the search or `player.cpp`**: those move every level. The yardstick is a UCI engine with `UCI_Elo`, used on this computer to say where 1400–3100 are; nothing of it reaches the app or the network.

## The network

Taught by a stronger engine, which runs on this computer only.

```sh
zstdcat lichess_db_eval.jsonl.zst | ../build/convert all.bin 100 # published scores, quiet positions only
../build/shuffle mixed.bin all.bin
../build/label taught.bin mixed.bin 0 32e6 <teacher> 2000 10   # ask one teacher again: positions each, threads
../build/rescale even.bin mixed.bin taught.bin                 # the published scores on the teacher's scale
../build/deepen deep.bin taught.bin                            # the teacher's quick look on the scale of a deep one

../build/train first.net 24 40 0 10 even.bin                   # epochs, positions per epoch (M), weight of the result, threads
FROM=first.net RATE=6e-4 ../build/train net.net 11 33 0 11 deep.bin
./embed.py net.net                                             # writes cpp/network-weights.cpp
```

`held-out` in the log is the error on positions it never trains on: when only `loss` falls, it is learning by heart. `FRYFISH_NETWORK=net.net` makes any tool use a network file instead of the one compiled in, so a new one plays the old (`match.py`) before it is embedded. Then calibrate the levels again.

Without a teacher: `selfplay0` plays games with the hand-written evaluation (`bootstrap.cpp`) and `train` learns from them, with 0.3 as the weight of the result.
