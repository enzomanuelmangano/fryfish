# The engine

A chess engine in C++ (`packages/fryfish`) and its Nitro module (`packages/react-native-fryfish`). Offline, one thread, no third-party code. Commands: `tools.md`.

## What it is

- `fryfish/cpp` is plain C++20 and knows nothing of Nitro, so the same files build on a computer for tests and calibration. `HybridFryfish` adds a queue, a thread and promises.
- `cpp/position` rules, `cpp/search` principal variation search and `cpp/numbers.h` its numbers, `cpp/network` the evaluation (768 inputs for each of four places of our king, the board mirrored → 512×2, squared → 8 outputs by material, int16, NEON on arm, plain loops elsewhere), `cpp/people` what a person of a rating would play, `cpp/player` a level.
- **Stockfish is the teacher and the yardstick, never an ingredient.** The network learnt what Stockfish thinks, at a glance, of a billion boards: quiet ones from the real games Lichess publishes (CC0), and some our own searches go through. None of its code or network is here, and it runs only on a computer.

## Light: keep it so

- About 1.3 MB installed on arm64, 1.18 of them the network and 0.05 what people play. The network's 3.2 MB travel packed (`tools/embed.py`, `Unpacker`): the first engine opens them in 3 ms on a Mac, all engines share them, and they leave the memory with the last one.
- **A bigger network is not worth it**: see "Training" below.
- Nothing at launch: no static initialiser. The object takes a few ms on the first question, on its own thread; the memory comes then too: 6 MB for a level, 22 for an analysis. `release()` leaves 1 of them, the tables of the attacks, and the 75 KB of what people play once a level has moved; in 0.1.0-beta.3 it left 3.7 to 4.6. What is big comes from `mmap` (`pages.h`): `free` keeps such a block for the next caller.
- The magic numbers of `attacks.cpp` are constants. Searching for them at start cost 189 ms.
- The hash table is cleared only as far as the question can fill it (`Engine::clear(nodes)`). Clearing 16 MB for a level 400 move touched all of it.
- A move ends by itself: nodes first, `MAX_MOVE_MS` as a ceiling.

## Cool: what an answer costs

A question is short, but a game being reviewed is 40 to 120 of them in a row, and that is heat. `tools/energy.cpp` counts it on a Mac, with the limits a real app asks with:

| Question | Lines × positions, ms | Positions spent | mJ |
| --- | --- | --- | --- |
| After a move | 1 × 400,000, 800 | 400,000 → 236,000 | 610 → 380 |
| One position of a game reviewed | 2 × 600,000, 1,000 | 600,000 → 509,000 | 967 → 845 |
| The player's turn | 2 × 1,000,000, 1,500 | 950,000 → 762,000 | 1,529 → 1,234 |
| Are the best defences losing too | 3 × 100,000, 200 | 100,000 → 90,000 | 150 → 143 |
| Analysis | 3 × 3,000,000, 4,000 | 3,000,000 → 2,395,000 | 4,820 → 4,047 |

From 0.1.0-beta.3 to now, on the fast cores of a busy Mac, the two asked in turns. A review of 60 positions goes from 58 J to 51, and to about 28 as a series with 400,000 allowed ("A whole game", below). `background` takes a little over a quarter of any of these.

- **An analysis ends when more of it would only say the same** (`Worker::isSettled`). The longer the best move has stood, the calmer the scores, the further behind the second line and the more decided the game, the smaller the part of the budget that is enough: from 20% to 85%. The rule comes from 10,000 positions followed depth by depth to the end of their budget. The best move is then another one in about 1 position in 100, and as good. Hard puzzles say what it is worth: with a budget of 400,000 it spends 175,000 on them and misses 7 of 1,500, a budget of 175,000 misses 18, and all the 400,000 miss 4.
- **`background` moves the thread to the slow cores**: the same answers for a little over a quarter of the energy, in twice the time. That is Apple's systems, measured on a Mac. Android chooses the cores itself: there the thread only gives way to the others, and what that saves is not measured. For a series nobody waits for one by one: iOS can keep the slow cores waiting for as long as it likes, in Low Power Mode above all, so a question without `background`, or `stop`, takes the thread off them at once (`Pace`).
- **An answer costs less because fewer positions are enough: each costs 1% to 6% more than in 0.1.0-beta.3.** The new network takes about a fifth more instructions, and most of that was saved around it: the sums take fewer instructions, the hash table is asked for a position before the move to it is made, it keeps the network's opinion of positions that end at once and come back, and a list of moves is not cleared before it is filled.
- **On a mid-range Android phone of 2019 a position takes 12% to 30% more cycles than in 0.1.0-beta.3**: the 3 MB of the network's inputs do not fit in its caches. A question after a move takes 20% fewer cycles all the same and an analysis 8% fewer, one position of a game 3% more and the best defences 5% more. So there above all a game is to be asked as a series.

## Lines: what they show is true

"Wins a rook" and "mate in 6" are read off the moves of a line, so both sides have to play well to its end.

- **All the lines are searched together** (`Worker::searchRoot`): a move has a line when it is better than a floor, a little under the last line of the depth before. A search for each line showed every other move worse once for each of them.
- **A mate is shown to its end, and any other line goes on to 14 half moves** (`Engine::finish`). 1/32 of the positions, 16,000 at most, is kept to look again from where a line stops. Each line has the same part, and what it does not need goes to the next.
- **The best among some of the moves** (`Limits::among`, `searchmoves` in UCI): what else was good, what is wrong with one. Right after an analysis of the same position 5,000 positions say as much as 20,000 from nothing.

## Endings: what the network does not know

Its teacher says about +5.5 of whatever wins with few men, and games end before a king is left alone. So a queen against a king was worth the same wherever he stood, and a level, which looks at a few hundred positions, went round and round: 2400 mated with a queen 38 times in 100, with a rook 10.

- **Against a king alone a rule speaks in place of the network** (`againstKing`): it is won with a queen, a rook, two bishops, a bishop and a knight; the more so, the nearer he is to the edge (to a corner of the bishop's colour, with a knight) and our king to him. A board where he cannot move, or takes what wins and no pawn is left, is a draw.
- **Two endings cannot be won by force, and the network thought they could**: two knights (it said about +3.5), and pawns on an edge file with a bishop that does not reach the corner he stands by (from +0.3 to +3.7). The same rule calls them draws.
- **What is told is another scale with 8 men or fewer** (`shown`): there a small advantage came to nothing and a clear one was worth more than it said. From 9 to 13 men the two scales are mixed, so that a piece taken changes little of what the same board is worth: 24 centipawns at most.

How often a level wins against a defender who looks at 3,000 positions, from 215 boards of real games with 8 men or fewer where a stronger engine says that one side wins (`ladder won`):

| Level | 1000 | 1500 | 2000 | 2400 | 2800 |
| --- | --- | --- | --- | --- | --- |
| 0.1.0-beta.3 | 52% | 89% | 97% | 99% | 99% |
| The new network alone | 37% | 62% | 63% | 74% | 84% |
| With the rule | 77% | 90% | 95% | 99% | 100% |

And who errs like a person, 211 such boards: 41% at 600, 54% at 900, 72% at 1200, 88% at 1500, 96% at 2100, 98% at 2400, 100% from 2700. Below 1200 it is weaker there than it was, as people are. How it does against a king alone: Levels, below.

- From 2,158 endings of real games, 2,000 positions a move, against 0.1.0-beta.3: -9 ± 4 points without the rule, +22 ± 4 with it.
- The same level is worth a little less there than in 0.1.0-beta.3, from endings with 8 men or fewer: -20 (-24 to -15) at 2000, -10 (-14 to -5) at 2400, -3 (-8 to +2) at 2800.
- Still odd: with a king and his last man left it may give the queen or a rook for that man when the rest wins too (6 of such games in 100, all won), and a level 100 may not mate with a queen.
- **No match from the opening had seen it.** Who is far behind resigned, so nobody was asked to win what was won: the network looked 360 points stronger and the levels right. `calibrate.py` plays every game to its end now, and `ladder won` belongs after every new network.

## A whole game: from its last move back

The questions with the same `series` keep the memory (`Player::analyse`, `Series` in UCI). A game being reviewed is asked from its last position to its first, so what came of a move is known when the board before it is looked at.

| Two lines, 2,369 moves of games | Positions spent | What a move costs is off by | By more than 10 |
| --- | --- | --- | --- |
| Each position by itself, 600,000 allowed | 471,500 | 3.36 | 5.0% |
| A series, 600,000 | 385,000 | 3.13 (-0.23 ± 0.11) | 4.6% |
| A series, 400,000 | 259,000 | 3.25 (-0.11 ± 0.11) | 4.9% |
| A series, 300,000 | 195,700 | 3.37 (+0.01 ± 0.12) | 5.7% |

So half of the positions say as much, when each question starts from what the one before it found. These have a quick look first.

- **From the first move to the last it is worth less**: an old opinion is not looked at again, and the bar is 0.1 to 0.2 points worse.
- **A quick look at every position first**, with 15% of what each will get, is not lost: the reading back starts from it. An app has a graph to show after a seventh of the wait.
- In a series there is room for all of it: the whole hash table is used. The same questions in the same order get the same answers.

## Levels

- **A weak level errs like a person.** Until 0.1.0-beta.4 it was a strong engine made blind: noise on every evaluation, and now and then a move without a look at the reply. It lost as often as a player of its strength, but not in the same way: at level 200 it gave a piece away three times as often as people do, moved the same pieces to and fro, and found what nobody there finds. Now the moves that come to its mind are those of people.
- `cpp/people` is a small network (28 planes, 32 channels, 3 residual blocks, whole numbers only, 75 KB, 47 packed) that says how likely a person of a rating is to play each legal move. It learnt from the rated games Lichess publishes (CC0), eight hundred thousand boards for every 200 points from 500 to 2500. Beside the board it is told what a glance at each move says (`Glimpse`): whether it wins or loses an exchange, whether it leaves something hanging or a mate in one, how much it drops. So it knows not only what people see but what they miss.
- A level is a `Style`: `rating` (whose moves come to its mind), `care` (how much a pawn lost puts it off one of them), `nodes` (how far it looks before it decides), `whim` (how far from the first move it strays: 1, as people do). `cpp/levels.h` holds one per 100 points and `styleOf` goes between them smoothly. The weakest do not look at all; the strongest are the search and nothing else.
- How alike they are (`mirror`, 4,000 boards of real games, some of them among the millions it learnt from; in 100 boards, people / level):

  | Level | People rated | Loses an exchange | Leaves a rook or a queen | Allows mate in one | Loses four pawns | Same move |
  | --- | --- | --- | --- | --- | --- | --- |
  | 200 | 600 | 4.0 / 4.3 | 5.8 / 5.4 | 2.3 / 2.2 | 7.0 / 6.9 | 29.5 |
  | 500 | 800 | 3.2 / 2.1 | 4.2 / 3.8 | 1.2 / 1.1 | 4.6 / 4.6 | 32.5 |
  | 800 | 1100 | 2.5 / 1.4 | 3.8 / 3.2 | 1.0 / 0.9 | 3.3 / 3.5 | 35.4 |
  | 1000 | 1300 | 1.4 / 1.2 | 3.6 / 3.6 | 0.9 / 0.9 | 2.7 / 3.1 | 35.9 |
  | 1500 | 1900 | 1.3 / 0.6 | 3.4 / 3.3 | 0.4 / 0.2 | 1.8 / 1.4 | 37.6 |
  | 2100 | 2300 | 1.2 / 0.7 | 2.8 / 2.6 | 0.3 / 0.2 | 1.1 / 0.4 | 45.1 |

- What it finds by looking joins its thoughts even when it is a move that comes to nobody's mind, and it costs it nothing: that is how a level gets better than the people it learnt from. From 2300 up it strays less and less, and from 2800 on it is the search alone.
- **Against a king alone it ends the game as people do, which `people()` cannot do by itself.** Nothing in `Glimpse` says stalemate, and nobody mates without knowing the way: the network gives a stalemate away about as often at every rating, and goes round and round. People learn both late, so a level does too (the constants over `felt` in `player.cpp`): from a rating of 900 a move that stalemates while ahead comes to mind ever less, and from 800 to 1300 what a pawn lost weighs grows to 0.05 against a king alone. A stalemate is not weighed so: who knows the way may still not see one on it. It is no rare mistake: people rated 900 stalemate with a queen against a king 37 times in 100.

  How it ends, mate / stalemate / draw in 100, from the first board of a rated game with nothing else left (18,970 with a queen, 9,576 with a rook; games given up or lost on time left out):

  | Level | People rated | Queen: people | Before | Now | Rook: people | Before | Now |
  | --- | --- | --- | --- | --- | --- | --- | --- |
  | 200 | 400 to 799 | 35 / 43 / 22 | 28 / 33 / 38 | the same | 22 / 7 / 71 | 15 / 2 / 83 | the same |
  | 600 | 800 to 999 | 57 / 37 / 6 | 36 / 57 / 7 | 58 / 40 / 2 | 47 / 10 / 43 | 23 / 4 / 73 | 70 / 2 / 29 |
  | 800 | 1000 to 1199 | 71 / 25 / 4 | 40 / 51 / 9 | 63 / 36 / 1 | 65 / 4 / 31 | 27 / 4 / 69 | 70 / 2 / 28 |
  | 1100 | 1200 to 1399 | 83 / 14 / 3 | 49 / 34 / 17 | 73 / 26 / 1 | 78 / 2 / 20 | 23 / 1 / 77 | 77 / 1 / 22 |

  With a queen among other men, stalemates among those that end by mate or stalemate: at 600 19 in 100 (people 21), at 800 10 (15), at 1000 10 (10). "Before" already sees fewer stalemates at 1100, but has no way to mate. From 1200 up a level looks ahead anyway: hardly ever a stalemate.
- Lost pawns are felt less and less, except against a king alone, where each step counts: without that a level went round and round and did not mate.
- Game + level + seed always give the same move.
- **Only a level plays like a person.** `analyse` never asks `cpp/people`: the search has no weakness in it any more, and what it answers is what it answered before, to the last point.
- **Weakness must be smooth or it cannot be calibrated.** The first design (choose among the best few lines with a margin) had plateaus (54 draws in 60) and cliffs (+708) between neighbours. Neither a mixture of ratings nor a growing care has any.
- **Below 1100 a level is a person, not a strength.** As weak as in the version before, level 300 had to be sent below the weakest people anybody learnt from, and there it made its mistakes up again: it lost an exchange 12.7 times in 100, where people rated 700 do 3.6. So 100 is who plays there as those rated 500 on Lichess, 1100 as those rated 1300, evenly between: about whom most beginners know by those numbers. The lowest levels are stronger than they were for it (level 100 is about the 550 of before) and nearer one another: 30 to 100 points a step.
- **`levels.h` is measured, never edited.** Run `calibrate.py` after any change to network, search or player: each moves every level. Then `ladder levels 400` to check: every level beats the one below. Its steps are 45 to 100 up to 700, 10 to 30 up to 1100, 55 to 150 up to 2500, then 120 to 230.
- The scale is the yardstick's, from 1450 up. **It gets positions, not time**: short of them on a busy computer it plays below its rating. Lower the yardstick plays more than 100 points below its number and nothing measures 600 honestly: from 1100 to 1450 a level is what it was in the version before, measured against it, and below 1100 it is a person.
- **A point of games against ourselves is not a point of rating**: around 2000 a hundred of ours are 180 of rating, from 2500 up only 60. So a match says how strong the place we played from is, and not where on our own scale the other's rating is. Read the second way, this network's 2700 came out 60 too weak and its 3100 150 too strong, with three times the positions.
- How sure a level is (19 times in 20): ± 20 from 1100 to 2700, ± 40 up to 3000, ± 80 at 3100. 3000 and 3100 were carried on, not measured, before: they look at twice as much now.
- The first 10 plies always carry a little noise, so two games differ: not always at the top, where after 10 half moves 16 of 24 did at 3100.
- One seed is one game, in the app and in the tools. The draw of a move also mixes in the move number, and who is ahead does not go back to a board already seen: without either a weak level drew won endings by playing the same move three times.

## Scores

- `score` is in centipawns as chess players read them: +100 wins half of the games, the definition Stockfish uses. The network learnt it that way.
- One output of the network is 205 centipawns (`SCALE`), the same in `train.py` and in `network.h`: the margins of the search are in that unit.
- **The score of an answer counts every depth, not only the last** (`Worker::weigh`). From one depth to the next it moves by 14 centipawns, and part of that is chance: the next step tends to undo it. What is told goes a quarter of the way towards each new depth and is never more than 25 centipawns from the last. The moves do not change; what a move of a game costs is the score before it less the one after, and there two such errors add up.
- What is still missing is added on the way out (`shown`): up to 58 centipawns when a side is better, nothing when it is far ahead. It is the same at every budget, never changes the order of two moves, and the search does not see it. Measure it again after a new network: this one's took the bar from 2.69 points off to 1.68, on 922 boards that had no part in it. With 8 men or fewer it has numbers of its own, from 700 endings: on 364 others it took the bar from 1.81 to 1.20, and on the 85 moves of games between such boards what a move costs from 1.60 to 0.93. From 9 to 13 men the two are mixed: with 10 to 14 the bar was 2.71 off in 0.1.0-beta.3, 2.04 with one scale up to 8 men and the other from 9, and is 1.94.

Against Stockfish with 4 million positions a question, on 1,000 boards, one for each game (CC0). "Lost" is the winning chance the best move throws away.

| Lines × positions allowed | Engine | Positions spent | Lost | Over 5% | Over 10% | Bar off by | Bar within 10 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 × 400,000 | 0.1.0-beta.3 | 389,900 | 0.45 | 1.7% | 0.7% | 2.26 | 98.4% |
| | now | 243,800 | 0.35 | 1.0% | 0.3% | 1.60 | 99.4% |
| 2 × 600,000 | 0.1.0-beta.3 | 594,300 | 0.53 | 1.8% | 0.9% | 2.27 | 98.7% |
| | now | 464,600 | 0.38 | 1.1% | 0.3% | 1.58 | 99.3% |
| 2 × 1,000,000 | 0.1.0-beta.3 | 989,500 | 0.42 | 0.9% | 0.3% | 2.19 | 98.7% |
| | now | 770,200 | 0.33 | 0.5% | 0.3% | 1.47 | 99.4% |
| 3 × 100,000 | 0.1.0-beta.3 | 99,500 | 0.76 | 3.2% | 0.9% | 2.79 | 97.0% |
| | now | 85,900 | 0.59 | 2.1% | 0.8% | 2.25 | 97.8% |
| 3 × 3,000,000 | 0.1.0-beta.3 | 2,964,200 | 0.39 | 1.4% | 0.4% | 2.14 | 99.0% |
| | now | 2,336,100 | 0.25 | 0.4% | 0.1% | 1.35 | 99.7% |

The advice is better with 14% to 37% fewer positions: with 3 × 3,000,000 one board in 250 throws away more than 5%, and it was one in 70. The bar is 0.5 to 0.8 points nearer at every budget (± 0.15), most of all where one side is 1 to 3 pawns ahead (1.0 to 1.4), and no nearer where the game is decided. On 3,783 boards that follow each other in games, with 2 × 600,000, it goes from 2.54 to 1.67 (-0.86 ± 0.08). With 8 men or fewer, on 364 endings of as many games and 1 × 400,000, it goes from 1.71 to 1.20 (-0.51 ± 0.32). A line that says it wins material is right 3 times in 4, and was 7 in 10; with 100,000 positions 2 in 3, but it says so three times as often, because lines no longer stop short.

What a move of a game costs, on 2,369 moves with 2 × 600,000 positions allowed, is off by 3.36 points, from 4.85 in 0.1.0-beta.3 (-1.49 ± 0.19), with a fifth fewer positions; by more than 10 for 5 moves in 100, and it was 11. Points of winning chance between two who punish everything (`strictChance` in `tools/exam.cpp`).

## Solid

- Input is JS: a FEN with more pieces than a game can have would overflow the move list or the network's sums. `setFen` refuses them, `cannotOverflow` proves the sums against the weights, `anyInput` throws 60,000 damaged FENs and moves. A bad game rejects the promise.
- A quiet mate is never hidden near the root. Reverse futility pruning works only from `ply > 1`: at the root's children it hid a mate in 2 (1,000 games: 0 ± 18 points). Giving up when far behind asks first, at our own second move, whether a quiet move mates (`matesQuietly`): -2 ± 2 in 1,276 games, where never giving up there was -9 ± 11.
- The first depth always ends, whatever the limits: there is always a legal move to give. `stop()` or the time ceiling can still cut it: the move is then any legal one.
- If the system gives no thread the question rejects. A fallback on the caller's thread deadlocked.

## Training: what happened

| Network | Taught by | Strength, equal positions |
| --- | --- | --- |
| first, 256 wide | 27 M positions of its own games | +313 ± 51 over the hand-written evaluation |
| up to 0.1.0-beta.3, 512 wide | 88 M published scores, then 32 M of one teacher | +163 ± 29 over the first |
| now, 512 wide, squared, four sets of inputs | a billion boards, each judged by one teacher at a glance | +262 (+227 to +302) over that, and +245 (+213 to +281) at 40,000 |

- The published scores come from many versions of Stockfish whose centipawns differ: they had to be put on one scale first.
- **What it has seen counts more than its size.** Of 3,000 hard puzzles a network taught by published scores missed 165, the same one after 99 million boards that one teacher judged 107, the one that ships 47.
- The board where a glance is enough is the one to teach: no check, and nothing worth taking. The search looks after the others.
- The weights are learnt as fine numbers and used as whole ones. The output layer in 64ths lost an eighth of what the network knew; it has 512ths, and for the last 15% of the way the network learns with every weight already rounded.

Each against the network before it, with the same search, 8,000 positions a move:

| Tried | Strength | Energy a position | |
| --- | --- | --- | --- |
| A set of inputs for each of four places of our king | +54 ± 22 | the same | kept |
| 356 million more boards of real games | +31 ± 15 | the same | kept |
| 335 million more, some from our own searches, and four times as long | +20 ± 12 | the same | kept |
| The same boards from nothing, in two turns: the ones before it had begun on boards of a set with conditions of its own | +5 ± 12 | the same | kept: all it has seen is free of them |
| 15% of what it looks at from our own searches | +3 ± 14 | the same | 8% kept |
| 65% of it | -27 ± 18 | the same | no |
| Twice as wide | +52 ± 18 | +35% | no: at equal energy nothing is left |
| Inputs for who attacks whom | +2 ± 19 | +36% | no |
| Two more small layers after the wide one | -5 ± 22 | +56% | no |

- **After a new network, in this order**: the numbers of the search, the order of the moves, `shown`, the levels (`tools.md`). For this one the numbers gave +25 ± 12 at 8,000 positions and +22 ± 11 at 40,000. The order, learnt again on 12,510 boards, put the right move first as often as before (69.2%), so it was left as it is.

## The search: what was tried

Kept, each against the engine before it, memory emptied before every move:

| | 8,000 positions a move | 40,000 | instructions a position |
| --- | --- | --- | --- |
| The numbers of the search, moved by its own games (`tools/tune.sh`) | +97 ± 13 | +22 ± 12 | +1% |
| The order of the moves, learnt from its own searches (`tools/order.sh`) | +72 ± 14 | +51 ± 13 | +5% |
| A quiet move that gives check is not given up with the others (measured with another network) | | +20 ± 16 | +4% |
| All of these, against 0.1.0-beta.3 | +155 ± 20 | +69 ± 21 | -11% |
| And the new network | +362 (+304 to +442) | +280 (+242 to +324) | +9% |

- **What a gain at 8,000 positions is worth at 400,000 has to be measured there.** The tuned numbers give +97 at 8,000, +22 at 40,000 and +2 ± 18 at 200,000; credit to the quiet move before a node that failed low gave +22 at 8,000 and -5 ± 15 at 40,000.
- **Twice the positions take 0.15 to 0.2 points off the error of what a move costs, which is about 4.** So a change of the search that makes them worth 10% more cannot be seen there, and a third of the squared error was chance, now a sixth: that is why the score counts every depth.
- **Whether a move gives check, and whether a piece is pinned, is known where it costs nothing**: a glance at the board already has the lines to both kings (`Glance`). A check is left out only when it loses material, and a pinned piece takes only along its line (`exchangeAtLeast`). A mate in 3 that starts with a rook given away took 431,000 positions to prove, now 125,000.
- **No ruler is enough alone.** Hard puzzles see tactics in a minute, the cost of a move sees the truth of the scores in ten, and both have liked changes that then lost games.

Not worth it. Try again only with a new reason:

- Quiet history by whether a square is under attack: +4 ± 7 points in 7,000 games, for 4% more instructions. The learnt order says it better.
- Null move only where a cut is expected, moves ordered by how the evaluation changed, one half move less after a better move is found, fewer quiet moves and captures in the quiet search, high scores brought nearer to what was asked: nothing.
- The network's opinion kept as if it were a search result: -9 ± 12 points.
- A smaller hash table, the network's rows fetched ahead (on a phone neither), a map of attacked squares to shorten exchanges: no less energy.
- Searching the end of every line deeper: it takes positions from the choice of the move.
- Reductions that also look at how likely the learnt order finds the move (-2 ± 14 and +3 ± 13), reductions fitted on searches where every late move was looked at in full (they waste 10% to 14% less, and in games -1 ± 13, -6 ± 12, -27 ± 20), corrections by the last two moves (+4 ± 12), depth corrected by how the evaluation moved since the parent (+4 ± 13), quiet moves of the opponent that gave us something remembered: nothing.
- The order in two phases, more signs in it, or fitted again on what the engine with the order in it searches: the same.
- One correction of the score by how many men are on the board: nothing.
- Quiet checks at the start of the quiet search: fewer puzzles missed, and -9 ± 13 in games. With checks also reduced less: -7 ± 13.
- Numbers that search wider and lean less on history: what a move costs a little nearer to the truth, and -18 ± 17 in games.
- The root's other moves in the order of how many positions each took at the last depth, a margin that grows with depth for checks that lose material, one half move more for the only reply to a check, captures that give check kept like the quiet ones: nothing.
- After 0.1.0-beta.4, 3,000 games each at 40,000 positions, all even: late moves reduced by how often the depth below was cut short (-0.5 ± 7), a history of its own for quiet moves in the first four plies (+0.7 ± 7), a history by the shape of the pawns (-0.3 ± 7), giving up sooner where the opponent's last move made things worse for them (-2 ± 7), margins and reductions by how far the evaluation had to be corrected (+1 ± 7).
- The network's rows in 8 bits instead of 16, for half the memory: 10% to 16% fewer cycles on an Android phone of 2019. Rounded, -45 points; trained on within that range for 1,500 million boards, -5 ± 9. The same strength for the same energy, and every margin to be fitted again. Worth another look only for a network trained that way from its first day.
