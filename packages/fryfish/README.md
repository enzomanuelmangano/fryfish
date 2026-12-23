# fryfish

A small chess engine in C++20 with a neural network inside. It plays at any level from 100 to 3100, and analyses. One thread, no dependencies, about 1.3 MB.

In a React Native app use [`react-native-fryfish`](https://www.npmjs.com/package/react-native-fryfish).

## From C++

```cmake
add_subdirectory(node_modules/fryfish)
target_link_libraries(app PRIVATE fryfish)
```

```cpp
#include "player.h"

fry::Player player;
const auto game = fry::Game::from(fry::Position::START, {"e2e4"});

// A move as a 1200 player makes it. The same seed gives the same game again.
const fry::Choice move = player.choose(*game, fry::styleOf(1200), 42, 4000);

// The three best lines at full strength.
fry::Limits limits;
limits.lines = 3;
limits.hardNodes = 3'000'000;
const fry::Result analysis = player.analyse(*game, limits);

// The same, starting from what the questions of the same name taught before it.
player.analyse(*game, limits, "a game reviewed");
```

## As a program

```sh
cmake -B build && cmake --build build
build/fryfish-uci
```

It speaks UCI, so it works in any chess interface. `searchmoves` and `MultiPV` are there; `Explain` off spends every position it is given, as a match wants.
