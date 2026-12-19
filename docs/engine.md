# The engine

A chess engine in C++ (`packages/fryfish`) and its Nitro module (`packages/react-native-fryfish`). Offline, one thread, no third-party code. Commands: `tools.md`.

## What it is

- `fryfish/cpp` is plain C++20 and knows nothing of Nitro, so the same files build on a computer for tests and calibration. `HybridFryfish` adds a queue, a thread and promises.
- `cpp/position` rules, `cpp/search` principal variation search, `cpp/network` the evaluation (768 inputs, kings mirrored → 256×2 → 8 outputs by material, int16, NEON on arm, plain loops elsewhere), `cpp/player` a level.
- **The network is trained only on the engine's own games.** Never on another engine's games or scores, and no other engine ships. Stockfish is used on a computer, as a yardstick with a rating (`UCI_Elo`), and that is all.

## Light: keep it so

- About 480 KB installed on arm64, 400 of them the network. **Do not widen the network** for points nobody can feel: every player under 3100 is served by search already.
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

- `score` is in centipawns as chess players read them: +100 wins half of the games, the definition Stockfish uses. `centipawns` (`cpp/search.cpp`) turns the search's own unit into it, by men on the board, from our own games (`unit.py`). Nobody scales it again outside the engine.
- One fixed factor would be wrong: against Stockfish on 2,100 positions the raw score ran 0.9 times with 26+ men, 1.3 with 18–26, 1.4 with 10–18. Far from level (over +5) ours stays higher; both say the same thing there.
- Same side ahead in all but 0.5% of 800 positions, 150,000 nodes each.

## Solid

- Input is JS: a FEN with more pieces than a game can have would overflow the move list or the network's sums. `setFen` refuses them, `cannotOverflow` proves the sums against the weights, `anyInput` throws 60,000 damaged FENs and moves. A bad game rejects the promise.
- Reverse futility pruning only from `ply > 1`: at the root's children it hid a mate in 2. 1,000 games: 0 ± 18 points.
- The first depth always ends, whatever the limits: there is always a legal move to give. `stop()` or the time ceiling can still cut it: the move is then any legal one.
- If the system gives no thread the question rejects. A fallback on the caller's thread deadlocked.

## Training: what happened

| Network | Positions | Against the hand-written evaluation, 10K nodes |
| --- | --- | --- |
| first | 3 M | about level |
| shipped | 27.3 M | +313 ± 51 |

Too few positions are learnt by heart (training loss falls, `held-out` does not). More came from more positions, not from a bigger network.
