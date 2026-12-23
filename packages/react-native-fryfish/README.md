# react-native-fryfish

[Fryfish](https://github.com/enzomanuelmangano/fryfish), a small chess engine, for React Native. It plays at any level from 100 to 3100, and analyses. C++ with a neural network inside, on iOS and Android, offline, on its own thread: about 1.3 MB in the app.

```ts
import { fryfish } from 'react-native-fryfish'

const engine = fryfish() // null in a build without it
const startFen = 'rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1'

// A move as a 1200 player makes it. The same seed gives the same game again.
const move = await engine?.chooseMove(startFen, ['e2e4'], 1200, 42)

// The three best moves at full strength, with a score or a forced mate.
const analysis = await engine?.analyze(startFen, ['e2e4'], { lines: 3 })

// A game reviewed, from its last position back. In a `series` each question starts from what the ones before
// it taught: the answer to a move is known when the move is looked at. `background`: on the slow cores of an
// iPhone. On a Mac that is twice the time and a little over a quarter of the energy.
const moves = ['e2e4', 'e7e5', 'g1f3'] // the whole game
const reads = []
for (let ply = moves.length; ply >= 0; ply--) {
  reads[ply] = await engine?.analyze(startFen, moves.slice(0, ply), {
    lines: 2, nodes: 400_000, ms: 4000, background: true, series: 'this game',
  })
}

// The best among some moves only: what else was good, or what is wrong with one.
await engine?.analyze(startFen, ['e2e4'], { nodes: 5_000, among: ['g8f6', 'f7f6'] })
```

An analysis ends as soon as more of it would only say the same, always at the same place for the same question. Its lines go on to the mate, or for 14 half moves.

Scores are centipawns for the side that moves: +100 wins half of the games. `stop()` cuts an answer short, `release()` frees the memory. The whole contract is in `src/Fryfish.nitro.ts`.

## Install

```sh
bun add react-native-fryfish@beta react-native-nitro-modules
```

Then a new native build. It has native code, so it does not run in Expo Go.
