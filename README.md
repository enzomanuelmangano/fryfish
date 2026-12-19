# Fryfish

A small chess engine for React Native. It plays at any level from 100 to 3100, and analyses. C++ with a neural network inside, on iOS and Android, offline, on its own thread: about 0.5 MB in the app.

```ts
import { fryfish } from 'fryfish'

const engine = fryfish() // null in a build without it

// A move as a 1200 player makes it. The same seed gives the same game again.
const move = await engine?.chooseMove(startFen, ['e2e4'], 1200, 42)

// The three best moves at full strength, with a score or a forced mate.
const analysis = await engine?.analyze(startFen, ['e2e4'], { lines: 3 })
```

Scores are centipawns for the side that moves: +100 wins half of the games. The whole contract is in `src/Fryfish.nitro.ts`.

## Install

```sh
bun add fryfish react-native-nitro-modules
```

Then a new native build. It has native code, so it does not run in Expo Go.

## Work on it

| | |
| --- | --- |
| `cpp/core` | the engine, plain C++20, no React Native |
| `cpp/HybridFryfish` | the Nitro module around it |
| `tools` | levels, training, comparison with other engines |
| `tests` | what must hold, on a computer |
| `example` | an app that checks the module on a phone |
| `docs/engine.md` | how it works, what was measured, what not to do again |
| `docs/tools.md` | the commands |
| `docs/release.md` | how a version reaches npm |

```sh
bun install
bun run engine      # builds and runs the engine's tests
bun run specs       # after a change to Fryfish.nitro.ts
bun run typecheck && bun run test
```

## Where it stands

- The levels are being measured: `cpp/core/levels.h` is provisional.
- The analysis is being brought close to Stockfish's. Stockfish is only ever run on a computer, as a yardstick: none of its code or network is here.
