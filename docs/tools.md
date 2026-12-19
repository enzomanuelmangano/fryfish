# The tools

Everything in `tools/` runs on a computer and none of it is in the package. How the engine works, what was measured and what not to do again: `engine.md`.

```sh
cd tools
./build.sh out                                   # every tool below, into out/
out/tests                                        # rules: perft, keys, FEN
out/engine-tests                                 # network, search, levels, any input
SANITIZE=address,undefined ./build.sh out-asan   # the same tests, watched for memory mistakes
```

Run both tests after any change in `cpp/core`, the sanitized ones too before a release.

## The levels

```sh
./calibrate.py out <yardstick> <fastchess> <openings.epd>
out/ladder levels 400                            # check: every level against the one below
```

`calibrate.py` writes `cpp/core/levels.h`. **Run it after any change to the network, the search or `player.cpp`**: those move every level. The yardstick is a UCI engine with `UCI_Elo`, used on this computer to say where 1400–3100 are; nothing of it reaches the app or the network.

## The network

Trained on the engine's own games only.

```sh
out/selfplay0 gen0.bin 27000000 10 2000          # games with the hand-written evaluation (bootstrap.cpp), about an hour
out/train net.net 16 24 0.3 10 gen0.bin          # epochs, positions per epoch (M), weight of the result, threads
./embed.py net.net                               # writes cpp/core/network-weights.cpp
```

That is the network that ships. To go further, games played with it teach the next one: `FRYFISH_NETWORK=net.net out/selfplay gen1.bin 40000000 10 3000`, then `train` on both files.

Few positions make it learn them by heart: 3M gave a network weaker than the hand-written evaluation. Watch `held-out` in the log. `FRYFISH_NETWORK` makes any tool use a network file instead of the one compiled in, so a new one is played against the old before it is embedded.

A new network also has its own unit: `unit.py` prints the numbers for `centipawns`. Then calibrate the levels again.
