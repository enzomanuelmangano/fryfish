#!/bin/bash
# Builds the engine's tests and tools.  build.sh [out-dir]
#   SANITIZE=address,undefined build.sh out    the same, watched for mistakes in memory
#   M32=1 build.sh out                         for a 32-bit processor, as old Android phones have
set -euo pipefail
cd "$(dirname "$0")"
out=${1:-build}
mkdir -p "$out"
core=../cpp/core
case "$(uname -m)" in arm64 | aarch64) cpu=-mcpu=native ;; *) cpu=-march=native ;; esac
flags=(-std=c++20 -O3 "$cpu" -pthread -Wall -Wextra)
[ -n "${M32:-}" ] && flags=(-m32 -msse2 -std=c++20 -O3 -pthread -Wall -Wextra)
[ -n "${SANITIZE:-}" ] && flags=(-std=c++20 -O1 -g -fsanitize="$SANITIZE" -fno-sanitize-recover=all -pthread -Wall -Wextra)
rules=("$core/attacks.cpp" "$core/position.cpp")
search=("${rules[@]}" "$core/search.cpp" "$core/player.cpp")

${CXX:-clang++} "${flags[@]}" "${rules[@]}" ../tests/rules.cpp -o "$out/rules"
${CXX:-clang++} "${flags[@]}" -ffast-math train.cpp -o "$out/train"
${CXX:-clang++} "${flags[@]}" "${rules[@]}" convert.cpp -o "$out/convert"
${CXX:-clang++} "${flags[@]}" shuffle.cpp -o "$out/shuffle"
# Generation zero: the hand-written evaluation in place of the network.
${CXX:-clang++} "${flags[@]}" "${search[@]}" bootstrap.cpp uci.cpp -o "$out/uci0"
${CXX:-clang++} "${flags[@]}" "${search[@]}" bootstrap.cpp selfplay.cpp -o "$out/selfplay0"
# The network, compiled in or read from $FRYFISH_NETWORK.
net=("${search[@]}" "$core/network.cpp" "$core/network-weights.cpp" -DFRYFISH_NETWORK_FILE)
if [ -f "$core/network-weights.cpp" ]; then
  ${CXX:-clang++} "${flags[@]}" "${net[@]}" uci.cpp -o "$out/uci"
  ${CXX:-clang++} "${flags[@]}" "${net[@]}" selfplay.cpp -o "$out/selfplay"
  ${CXX:-clang++} "${flags[@]}" "${net[@]}" ladder.cpp -o "$out/ladder"
  ${CXX:-clang++} "${flags[@]}" "${net[@]}" ../tests/engine.cpp -o "$out/engine"
  ${CXX:-clang++} "${flags[@]}" "${net[@]}" ../tests/answers.cpp -o "$out/answers"
  ${CXX:-clang++} "${flags[@]}" "${net[@]}" ../tests/puzzles.cpp -o "$out/puzzles"
  ${CXX:-clang++} "${flags[@]}" "${net[@]}" -I../tests/nitro-stub -I../cpp ../cpp/HybridFryfish.cpp ../tests/module.cpp -o "$out/module"
fi
