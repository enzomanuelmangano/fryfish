# The engine

A chess engine in C++ (`packages/fryfish`) and its Nitro module (`packages/react-native-fryfish`). Offline, one thread, no third-party code. Commands: `tools.md`.

## What it is

- `fryfish/cpp` is plain C++20 and knows nothing of Nitro, so the same files build on a computer for tests and calibration. `HybridFryfish` adds a queue, a thread and promises.
- `cpp/position` rules, `cpp/search` principal variation search and `cpp/numbers.h` its numbers, `cpp/network` the evaluation (768 inputs, kings mirrored → 512×2 → 8 outputs by material, int16, NEON on arm, plain loops elsewhere), `cpp/player` a level.
- **Stockfish is the teacher and the yardstick, never an ingredient.** The network learnt from scores Stockfish gave to positions of real games: the ones Lichess publishes (CC0), and 32 million of our own asking. None of its code or network is here, and it runs only on a computer.

## Light: keep it so

- About 0.5 MB installed on arm64, 345 KB of them the network. Its 804 KB travel packed (`tools/embed.py`, `Unpacker`): the first engine opens them in 2.5 ms on a Mac, all engines share them, and they leave the memory with the last one.
- **A bigger network was tried and is not worth it**: see the end of this page.
- Nothing at launch: no static initialiser. The object takes a few ms on the first question, on its own thread; the memory (20 MB, about 4 touched below level 2000) comes then too and goes with `release()`. The hash table comes from `mmap`: `free` kept its 16 MB for the next caller and the app stayed as heavy (20 MB before and after; 4 with `mmap`).
- The magic numbers of `attacks.cpp` are constants. Searching for them at start cost 189 ms.
- The hash table is cleared only as far as the question can fill it (`Engine::clear(nodes)`). Clearing 16 MB for a level 400 move touched all of it.
- A move ends by itself: nodes first, `MAX_MOVE_MS` as a ceiling.

## Cool: what an answer costs

A question is short, but a game being reviewed is 40 to 120 of them in a row, and that is heat. `tools/energy.cpp` counts it on a Mac, with the limits a real app asks with:

| Question | Lines × positions, ms | Positions spent | mJ |
| --- | --- | --- | --- |
| After a move | 1 × 400,000, 800 | 400,000 → 275,000 | 582 → 366 |
| One position of a game reviewed | 2 × 600,000, 1,000 | 600,000 → 506,000 | 1,000 → 761 |
| The player's turn | 2 × 1,000,000, 1,500 | 950,000 → 666,000 | 1,556 → 949 |
| Are the best defences losing too | 3 × 100,000, 200 | 100,000 → 91,000 | 155 → 128 |
| Analysis | 3 × 3,000,000, 4,000 | 3,000,000 → 2,619,000 | 4,619 → 3,646 |

From 0.1.0-beta.3 to now, on the fast cores of a busy Mac, the two asked in turns. A review of 60 positions goes from 60 J to 46, and to 13 with `background`.

- **An analysis ends when more of it would only say the same** (`Worker::isSettled`). The longer the best move has stood, the calmer the scores, the further behind the second line and the more decided the game, the smaller the part of the budget that is enough: from 20% to 85%. The rule comes from 10,000 positions followed depth by depth to the end of their budget. The best move is then another one in about 1 position in 100, and as good. Hard puzzles say what it is worth: with a budget of 400,000 it spends 175,000 on them and misses 7 of 1,500, a budget of 175,000 misses 18, and all the 400,000 miss 4.
- **`background` moves the thread to the slow cores**: the same answers for a little over a quarter of the energy, in twice the time. That is Apple's systems, measured on a Mac. Android chooses the cores itself: there the thread only gives way to the others, and what that saves is not measured. For a series nobody waits for one by one: iOS can keep the slow cores waiting for as long as it likes, in Low Power Mode above all, so a question without `background`, or `stop`, takes the thread off them at once (`Pace`).
- **A position costs a tenth less energy**, though more is done to try the good move first. The network's sums take fewer instructions, the hash table is asked for a position before the move to it is made, it keeps the network's opinion of positions that end at once and come back, and a list of moves is not cleared before it is filled.

## Lines: what they show is true

"Wins a rook" and "mate in 6" are read off the moves of a line, so both sides have to play well to its end.

- **All the lines are searched together** (`Worker::searchRoot`): a move has a line when it is better than a floor, a little under the last line of the depth before. A search for each line showed every other move worse once for each of them.
- **A mate is shown to its end, and any other line goes on to 14 half moves** (`Engine::finish`). 1/32 of the positions, 16,000 at most, is kept to look again from where a line stops. Each line has the same part, and what it does not need goes to the next.
- **The best among some of the moves** (`Limits::among`, `searchmoves` in UCI): what else was good, what is wrong with one. Right after an analysis of the same position 5,000 positions say as much as 20,000 from nothing.

## Levels

- A level is a `Style`: `careless` (chance of not looking at the reply), `blur` (centipawns of noise on every evaluation), `nodes`. `cpp/levels.h` holds one per 100 points and `styleOf` goes between them smoothly.
- **The noise belongs to the position** (a hash of its key and the seed), not to the moment: the search stays consistent, and game + level + seed always give the same move.
- **Weakness must be smooth or it cannot be calibrated.** The first design (choose among the best few lines with a margin) had plateaus (54 draws in 60) and cliffs (+708) between neighbours. Noise in the evaluation has neither.
- **`levels.h` is measured, never edited.** Run `calibrate.py` after any change to network, search or player: each moves every level. Then `ladder levels 400` to check.
- **It is older than this search: calibrate before a release.** The same level against itself in 0.1.0-beta.3, 200 games each: 800 is 63 points stronger (± 45), 1200 175 (± 54), 1500 301 (± 62), 2000 338 (± 66), 2500 153 (± 41).
- The scale is the yardstick's, from 1450 to 2900. **It gets positions, not time**: short of them on a busy computer it plays below its rating. Above 2900 it would need millions a move, so the line through the results goes on. Below, it goes on at the same length: nothing measures 600 honestly, so those are "this much weaker", not a human rating.
- The first 10 plies always carry a little noise, so two games differ.
- One seed is one game, in the app and in the tools. The careless roll also mixes in the move number, and `glance` takes a board already seen for a draw: without either a weak level drew won endings by playing the same move three times.

## Scores

- `score` is in centipawns as chess players read them: +100 wins half of the games, the definition Stockfish uses. The network learnt it that way.
- The teacher's quick look (2,000 positions) is shy about real advantages, above all with few pieces: its 256 is 433 after a million. `tools/deepen.cpp` puts the labels on the deep scale before training. Without it the bar was late between +100 and +500.
- **The score of an answer counts every depth, not only the last** (`Worker::weigh`). From one depth to the next it moves by 14 centipawns, and part of that is chance: the next step tends to undo it. What is told goes a quarter of the way towards each new depth and is never more than 25 centipawns from the last. The moves do not change; what a move of a game costs is the score before it less the one after, and there two such errors add up.
- What was still missing is added on the way out (`shown`): up to 55 centipawns when a side is clearly better, up to 110 fewer when it is winning. It is the same at every budget, never changes the order of two moves, and the search does not see it. Measure it again after a new network.

Against Stockfish with 4 million positions a question, on 1,000 boards, one for each game (CC0). "Lost" is the winning chance the best move throws away.

| Lines × positions allowed | Engine | Positions spent | Lost | Over 5% | Over 10% | Bar off by | Bar within 10 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 × 400,000 | 0.1.0-beta.3 | 389,900 | 0.45 | 1.7% | 0.7% | 2.26 | 98.4% |
| | now | 245,500 | 0.40 | 1.3% | 0.5% | 2.05 | 98.5% |
| 2 × 600,000 | 0.1.0-beta.3 | 594,300 | 0.53 | 1.8% | 0.9% | 2.27 | 98.7% |
| | now | 472,300 | 0.51 | 1.8% | 0.7% | 2.09 | 97.9% |
| 2 × 1,000,000 | 0.1.0-beta.3 | 989,500 | 0.42 | 0.9% | 0.3% | 2.19 | 98.7% |
| | now | 783,500 | 0.42 | 1.2% | 0.6% | 1.97 | 98.6% |
| 3 × 100,000 | 0.1.0-beta.3 | 99,500 | 0.76 | 3.2% | 0.9% | 2.79 | 97.0% |
| | now | 87,800 | 0.78 | 3.2% | 1.3% | 2.59 | 96.8% |
| 3 × 3,000,000 | 0.1.0-beta.3 | 2,964,200 | 0.39 | 1.4% | 0.4% | 2.14 | 99.0% |
| | now | 2,358,600 | 0.42 | 1.0% | 0.3% | 1.94 | 98.9% |

The advice is as good with fewer positions: five boards in a thousand either way are chance. What is still lost is for the network to find: from 400,000 positions to 3,000,000 it hardly changes. The bar is 0.2 points nearer at every budget (± 0.13), all of it where a side is winning, 3 to 7 pawns ahead. On 3,783 boards that follow each other in games, with 2 × 600,000, it is 0.06 ± 0.06 nearer: 0.5 where a side is winning, and 0.3 ± 0.14 farther where it is 1 to 3 pawns ahead. With 8 men or fewer and nobody winning it is 0.7 ± 0.4 farther with 1 × 400,000 (302 endings), half because the search ends early and half for what `shown` adds. A line that says it wins material is right 7 times in 10, as before; with 100,000 positions it says so twice as often, because lines no longer stop short.

What a move of a game costs, on 2,369 moves with 2 × 600,000 positions allowed, is off by 4.41 points, from 4.85 in 0.1.0-beta.3 (-0.43 ± 0.16), with a fifth fewer positions. Points of winning chance between two who punish everything (`strictChance` in `tools/exam.cpp`).

## Solid

- Input is JS: a FEN with more pieces than a game can have would overflow the move list or the network's sums. `setFen` refuses them, `cannotOverflow` proves the sums against the weights, `anyInput` throws 60,000 damaged FENs and moves. A bad game rejects the promise.
- Reverse futility pruning only from `ply > 1`: at the root's children it hid a mate in 2. 1,000 games: 0 ± 18 points.
- The first depth always ends, whatever the limits: there is always a legal move to give. `stop()` or the time ceiling can still cut it: the move is then any legal one.
- If the system gives no thread the question rejects. A fallback on the caller's thread deadlocked.

## Training: what happened

| Network | Taught by | Strength, equal positions |
| --- | --- | --- |
| first, 256 wide | 27 M positions of its own games | +313 ± 51 over the hand-written evaluation |
| shipped, 512 wide | 88 M published scores, then 32 M of one teacher, `deepen`ed | +163 ± 29 over the first |

- The published scores come from many versions of Stockfish whose centipawns differ: `rescale` puts them on one scale first.
- Four or two sets of weights by where the king stands (2 to 4 times the size): less error on held-out positions (0.0045 against 0.0049), no better in games (-14 ± 12) nor on the bar. Not worth it.
- From 12 to 32 million taught positions: +18 ± 12 and the same bar. More of them will not help this size.
- Search margins follow the unit of the network. After a new one, try them again: the last round gave +28 ± 10.

## The search: what was tried

Kept, each against the engine before it, memory emptied before every move:

| | 8,000 positions a move | 40,000 | instructions a position |
| --- | --- | --- | --- |
| The numbers of the search, moved by its own games (`tools/tune.sh`) | +97 ± 13 | +22 ± 12 | +1% |
| The order of the moves, learnt from its own searches (`tools/order.sh`) | +72 ± 14 | +51 ± 13 | +5% |
| A quiet move that gives check is not given up with the others (measured with another network) | | +20 ± 16 | +4% |
| Everything, against 0.1.0-beta.3 | +155 ± 20 | +69 ± 21 | -11% |

- **What a gain at 8,000 positions is worth at 400,000 has to be measured there.** The tuned numbers give +97 at 8,000, +22 at 40,000 and +2 ± 18 at 200,000; credit to the quiet move before a node that failed low gave +22 at 8,000 and -5 ± 15 at 40,000.
- **Twice the positions take 0.15 to 0.2 points off the error of what a move costs, which is about 4.** So a change of the search that makes them worth 10% more cannot be seen there, and a third of the squared error was chance, now a sixth: that is why the score counts every depth.
- **Whether a move gives check, and whether a piece is pinned, is known where it costs nothing**: a glance at the board already has the lines to both kings (`Glance`). A check is left out only when it loses material, and a pinned piece takes only along its line (`exchangeAtLeast`). A mate in 3 that starts with a rook given away took 431,000 positions to prove, now 125,000.
- **No ruler is enough alone.** Hard puzzles see tactics in a minute, the cost of a move sees the truth of the scores in ten, and both have liked changes that then lost games.

Not worth it. Try again only with a new reason:

- Keeping the memory from one position of a game to the next: one half move deeper, no better advice, and a bar 0.1 to 0.2 points worse, because an old opinion is not looked at again.
- Quiet history by whether a square is under attack: +4 ± 7 points in 7,000 games, for 4% more instructions. The learnt order says it better.
- Null move only where a cut is expected, moves ordered by how the evaluation changed, one half move less after a better move is found, fewer quiet moves and captures in the quiet search, high scores brought nearer to what was asked: nothing.
- The network's opinion kept as if it were a search result: -9 ± 12 points.
- A smaller hash table, the network's rows fetched ahead, a map of attacked squares to shorten exchanges: no less energy.
- Searching the end of every line deeper: it takes positions from the choice of the move.
- Reductions that also look at how likely the learnt order finds the move (-2 ± 14 and +3 ± 13), reductions fitted on searches where every late move was looked at in full (they waste 10% to 14% less, and in games -1 ± 13, -6 ± 12, -27 ± 20), corrections by the last two moves (+4 ± 12), depth corrected by how the evaluation moved since the parent (+4 ± 13), quiet moves of the opponent that gave us something remembered: nothing.
- The order in two phases, more signs in it, or fitted again on what the engine with the order in it searches: the same.
- One correction of the score by how many men are on the board: nothing.
- Quiet checks at the start of the quiet search: fewer puzzles missed, and -9 ± 13 in games. With checks also reduced less: -7 ± 13.
- Numbers that search wider and lean less on history: what a move costs a little nearer to the truth, and -18 ± 17 in games.
- The root's other moves in the order of how many positions each took at the last depth, a margin that grows with depth for checks that lose material, one half move more for the only reply to a check, captures that give check kept like the quiet ones: nothing.
