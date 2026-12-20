# The engine

A chess engine in C++ (`packages/fryfish`) and its Nitro module (`packages/react-native-fryfish`). Offline, one thread, no third-party code. Commands: `tools.md`.

## What it is

- `fryfish/cpp` is plain C++20 and knows nothing of Nitro, so the same files build on a computer for tests and calibration. `HybridFryfish` adds a queue, a thread and promises.
- `cpp/position` rules, `cpp/search` principal variation search, `cpp/network` the evaluation (768 inputs, kings mirrored → 512×2 → 8 outputs by material, int16, NEON on arm, plain loops elsewhere), `cpp/player` a level.
- **Stockfish is the teacher and the yardstick, never an ingredient.** The network learnt from scores Stockfish gave to positions of real games: the ones Lichess publishes (CC0), and 32 million of our own asking. None of its code or network is here, and it runs only on a computer.

## Light: keep it so

- About 0.5 MB installed on arm64, 345 KB of them the network. Its 804 KB travel packed (`tools/embed.py`, `Unpacker`): the first engine opens them in 2.5 ms on a Mac, all engines share them, and they leave the memory with the last one.
- **A bigger network was tried and is not worth it**: see the end of this page.
- Nothing at launch: no static initialiser. The object takes a few ms on the first question, on its own thread; the memory (20 MB, about 4 touched below level 2000) comes then too and goes with `release()`. The hash table comes from `mmap`: `free` kept its 16 MB for the next caller and the app stayed as heavy (20 MB before and after; 4 with `mmap`).
- The magic numbers of `attacks.cpp` are constants. Searching for them at start cost 189 ms.
- The hash table is cleared only as far as the question can fill it (`Engine::clear(nodes)`). Clearing 16 MB for a level 400 move touched all of it.
- A move ends by itself: nodes first, `MAX_MOVE_MS` as a ceiling.

## Levels

- A level is a `Style`: `careless` (chance of not looking at the reply), `blur` (centipawns of noise on every evaluation), `nodes`. `cpp/levels.h` holds one per 100 points and `styleOf` goes between them smoothly.
- **The noise belongs to the position** (a hash of its key and the seed), not to the moment: the search stays consistent, and game + level + seed always give the same move.
- **Weakness must be smooth or it cannot be calibrated.** The first design (choose among the best few lines with a margin) had plateaus (54 draws in 60) and cliffs (+708) between neighbours. Noise in the evaluation has neither.
- **`levels.h` is measured, never edited.** Run `calibrate.py` after any change to network, search or player: each moves every level. Then `ladder levels 400` to check.
- The scale is the yardstick's, from 1450 to 2900. **It gets positions, not time**: short of them on a busy computer it plays below its rating. Above 2900 it would need millions a move, so the line through the results goes on. Below, it goes on at the same length: nothing measures 600 honestly, so those are "this much weaker", not a human rating.
- The first 10 plies always carry a little noise, so two games differ.
- One seed is one game, in the app and in the tools. The careless roll also mixes in the move number, and `glance` takes a board already seen for a draw: without either a weak level drew won endings by playing the same move three times.

## Scores

- `score` is in centipawns as chess players read them: +100 wins half of the games, the definition Stockfish uses. The network learnt it that way, so nothing scales it, inside or outside the engine.
- The teacher's quick look (2,000 positions) is shy about real advantages, above all with few pieces: its 256 is 433 after a million. `tools/deepen.cpp` puts the labels on the deep scale before training. Without it the bar was late between +100 and +500.

Against Stockfish with 4 million positions a question, three lines each. "Quick" is Stockfish itself with 600,000: nobody can be asked for more.

| | Fryfish, 3 M | Quick Stockfish |
| --- | --- | --- |
| Advice that throws away over 10% of winning chance, 2,538 positions | 2 | 2 |
| Over 5% | 15 | 10 |
| Bar within 10 points, 1,113 positions of ordinary games | 98.7% | 100% |
| Bar, average distance | 2.2 points | 1.0 |

More positions make the advice better and leave the bar where it is.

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
