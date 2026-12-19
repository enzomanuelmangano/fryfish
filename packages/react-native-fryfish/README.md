# react-native-fryfish

[Fryfish](https://github.com/enzomanuelmangano/fryfish), a small chess engine, for React Native. It plays at any level from 100 to 3100, and analyses. C++ with a neural network inside, on iOS and Android, offline, on its own thread: about 0.5 MB in the app.

```ts
import { fryfish } from 'react-native-fryfish'

const engine = fryfish() // null in a build without it

// A move as a 1200 player makes it. The same seed gives the same game again.
const move = await engine?.chooseMove(startFen, ['e2e4'], 1200, 42)

// The three best moves at full strength, with a score or a forced mate.
const analysis = await engine?.analyze(startFen, ['e2e4'], { lines: 3 })
```

Scores are centipawns for the side that moves: +100 wins half of the games. `stop()` cuts an answer short, `release()` frees the memory. The whole contract is in `src/Fryfish.nitro.ts`.

## Install

```sh
bun add react-native-fryfish react-native-nitro-modules
```

Then a new native build. It has native code, so it does not run in Expo Go.
