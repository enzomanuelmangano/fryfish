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
| `tests/engine.cpp` | network, search, levels, time limits, what people play, 60,000 damaged inputs |
| `react-native-fryfish/tests` | the module's queue and thread, used from several threads at once |
| `tests/answers.cpp` | fixed questions, compared with `answers.json` |
| `tests/puzzles.cpp` | 1,500 Lichess puzzles (CC0), from 500 to 3000, each move asked from an empty memory: at least 95.5% |
| `example/` | the packed `react-native-fryfish` in a real app, asked the same questions as `answers.json` |

On every push CI runs them on x86, arm and 32 bits, watches memory and threads, and runs the app on an Android emulator. All of it on Linux: GitHub can take hours to find a Mac. The app on an iOS simulator is `ios.yml`, which starts when the bridge or the example change on `main`, or by hand, and holds nothing up. On a pull request the new engine also plays the old one, 1,000 games: it fails when it measures more than 20 points weaker, so 30 points are caught 7 times in 8, and 10 points once in 8.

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
./calibrate.py ../build <yardstick> <fastchess> <openings.epd> --before <uci> <levels.h> --log levels.log
../build/ladder levels 400                            # check: every level beats the one below
../build/ladder won endings.txt                       # check: a level wins what is won, from boards of real games
```

`calibrate.py` writes `cpp/levels.h`. With `--log FILE` every result is kept there: stopped, the same command goes on, and a second time only the arithmetic is done again. **Run it after any change to the network, the search or `player.cpp`**: those move every level. `--before` is the last release, so that a level goes on meaning what it meant: check it out elsewhere (`git worktree add`), build it, and give its `uci` and its `cpp/levels.h`. The yardstick is a UCI engine with `UCI_Elo`, used on this computer to say where 1450–3100 are; nothing of it reaches the app or the network.

In `ladder levels` the steps are not all 100, and need not be (`engine.md`, Levels). `ladder won` sees what no match does: a network that is far stronger from the opening and does not know how to win an ending (`engine.md`, Endings).

## What people play

`cpp/people-weights.cpp` is learnt from real games: which move a person of each rating played, on boards of every kind.

```sh
zstdcat lichess_db_standard_rated_2024-05.pgn.zst | ../build/people seen 1000000 5    # boards, for every 200 points; threads
./people.py learn seen people.npz --steps 24000                                       # half an hour on the GPU of a Mac
./people.py judge seen people.npz                                                     # how often it plays what the person did
./people.py pack people.npz people.net && ./embed-people.py people.net                # writes cpp/people-weights.cpp
zstdcat … | ../build/mirror 400 700 20000 5                                           # does level 400 err as people rated 700 do
```

One game in 50 is never learnt from, and `judge` asks about those. `mirror` puts a level on boards where a person of a rating was to move and counts the mistakes of both, kind by kind: an exchange lost, a piece left hanging, a mate missed. **A level is good when the two columns are alike, not when the level is strong**: strength is what `calibrate.py` is for. Then the levels, as after any change to the player.

## The network

Taught by a stronger engine, which runs on this computer only. On the GPU of a Mac (`pip install mlx numpy`), a million boards a second: three and a half hours for the network that ships, which went over its boards in two turns.

```sh
zstdcat lichess_db_standard_rated_2024-05.pgn.zst | ../build/boards may.bin 8 8    # quiet boards of real games, one in 8; threads
../build/label taught.bin may.bin 0 400e6 <teacher> 1 10                           # what the teacher thinks of each at a glance; threads
./train.py net taught.bin                                                          # net.npz to go on from, net.net for the engine
./train.py net2 taught.bin --start net.npz --rate 5e-4                             # the second turn
./embed.py net2.net                                                                # writes cpp/network-weights.cpp
```

Asked like this, one line for each board, the teacher judges some seven million an hour on each thread; a program built around its own source, a hundred times as many. That one stays on the computer that runs it: its licence is not ours.

`off by` in the log is how many points of winning chance it is away from the teacher on boards it has never seen, `rounded` the same with the weights as the engine holds them: for the last part of the way it learns with them rounded. Several files can be given, and `--shares` says how much of each. `FRYFISH_NETWORK=net.net` makes any tool use a network file instead of the one compiled in, so a new one plays the old (`match.py`) before it is embedded. After it, in this order: the numbers of the search, the order of the moves, what `shown` adds (`cpp/search.cpp`), the levels, `ladder won`.

Without a teacher: `selfplay0` plays games with the hand-written evaluation (`bootstrap.cpp`) and `train.py --result 0.3` learns from them and from how each game ended.
