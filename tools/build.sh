#!/bin/bash
# Builds the engine's computer-side tools.  build.sh [out-dir]
#   SANITIZE=address,undefined build.sh out    the same, watched for mistakes in memory
set -euo pipefail
cd "$(dirname "$0")"
out=${1:-build}
mkdir -p "$out"
core=../cpp/core
case "$(uname -m)" in arm64 | aarch64) cpu=-mcpu=native ;; *) cpu=-march=native ;; esac
flags=(-std=c++20 -O3 "$cpu" -Wall -Wextra)
[ -n "${SANITIZE:-}" ] && flags=(-std=c++20 -O1 -g -fsanitize="$SANITIZE" -fno-sanitize-recover=all -Wall -Wextra)
rules=("$core/attacks.cpp" "$core/position.cpp")
search=("${rules[@]}" "$core/search.cpp" "$core/player.cpp")

clang++ "${flags[@]}" "${rules[@]}" tests.cpp -o "$out/tests"
clang++ "${flags[@]}" -ffast-math train.cpp -o "$out/train"
clang++ "${flags[@]}" "${rules[@]}" convert.cpp -o "$out/convert"
clang++ "${flags[@]}" shuffle.cpp -o "$out/shuffle"
# Generation zero: the hand-written evaluation in place of the network.
clang++ "${flags[@]}" "${search[@]}" bootstrap.cpp uci.cpp -o "$out/uci0"
clang++ "${flags[@]}" "${search[@]}" bootstrap.cpp selfplay.cpp -o "$out/selfplay0"
# The network, compiled in or read from $FRYFISH_NETWORK.
net=("${search[@]}" "$core/network.cpp" "$core/network-weights.cpp" -DFRYFISH_NETWORK_FILE)
if [ -f "$core/network-weights.cpp" ]; then
  clang++ "${flags[@]}" "${net[@]}" uci.cpp -o "$out/uci"
  clang++ "${flags[@]}" "${net[@]}" selfplay.cpp -o "$out/selfplay"
  clang++ "${flags[@]}" "${net[@]}" ladder.cpp -o "$out/ladder"
  clang++ "${flags[@]}" "${net[@]}" engine-tests.cpp -o "$out/engine-tests"
fi
