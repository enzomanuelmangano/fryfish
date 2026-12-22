#!/bin/bash
# The engine's own games move the numbers of cpp/numbers.h, all together: after a
# change to the network, whose centipawns they are in, or to the search.
#   tune.sh OPENINGS [pairs=15000] [threads=5] [nodes=8000]
# Stop it whenever: tuned.txt has what was found so far, and the same command goes
# on from there. At the end the numbers are written in cpp/numbers.h. Then a match
# against the engine before them says whether to keep them.
set -euo pipefail
openings=$(realpath "$1") && shift
cd "$(dirname "$0")"
out=../build/tuning
mkdir -p "$out"
case "$(uname -m)" in arm64 | aarch64) cpu=-mcpu=native ;; *) cpu=-march=native ;; esac
flags=(-std=c++20 -O3 "$cpu" -pthread -Wall -Wextra)
core=../cpp
${CXX:-clang++} "${flags[@]}" -DFRYFISH_TUNE -DFRYFISH_NETWORK_FILE "$core"/{attacks,position,search,player,network,network-weights}.cpp uci.cpp -o "$out/uci"
${CXX:-clang++} "${flags[@]}" "$core"/{attacks,position}.cpp tune.cpp -o "$out/tune"
"$out/tune" play "$out/uci" "$openings" "$out/tuned.txt" "$@"
"$out/tune" write "$out/tuned.txt" "$core/numbers.h"
