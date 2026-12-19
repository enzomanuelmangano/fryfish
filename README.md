# Fryfish

A small chess engine with a neural network inside. It plays at any level from 100 to 3100, and analyses: offline, one thread, about 0.5 MB.

| Package | |
| --- | --- |
| [`fryfish`](packages/fryfish) | the engine, plain C++20 |
| [`react-native-fryfish`](packages/react-native-fryfish) | the engine in a React Native app, iOS and Android, through Nitro |

In an app only `react-native-fryfish` is needed: the engine is inside it, at the same version.

## Work on it

| | |
| --- | --- |
| `packages/fryfish/cpp` | the engine |
| `packages/fryfish/tools` | levels, training, matches against other engines |
| `packages/fryfish/tests` | what must hold, on a computer |
| `packages/react-native-fryfish` | the Nitro module around it |
| `example` | an app that checks the module on a phone |
| `docs/engine.md` | how it works, what was measured, what not to do again |
| `docs/tools.md` | the commands |
| `docs/release.md` | how a version reaches npm |

```sh
bun install
bun run test        # both packages
bun run specs       # after a change to Fryfish.nitro.ts
bun run typecheck
```

## Where it stands

- The levels are being measured: `levels.h` is provisional.
- The analysis is being brought close to Stockfish's. Stockfish is only ever run on a computer, as a yardstick: none of its code or network is here.
