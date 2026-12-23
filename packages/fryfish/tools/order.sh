#!/bin/bash
# The order the moves are tried in, learnt again from the engine's own searches: after
# a new network, or a change that moves what the histories learn.
#   order.sh BOARDS [threads=5]
# BOARDS has one position a line (FEN), some thousands from real games. The numbers are
# written in cpp/order-numbers.h. Then a match against the engine before says whether
# to keep them.
set -euo pipefail
boards=$(realpath "$1")
threads=${2:-5}
cd "$(dirname "$0")"
out=../build/ordering
mkdir -p "$out"
case "$(uname -m)" in arm64 | aarch64) cpu=-mcpu=native ;; *) cpu=-march=native ;; esac
core=../cpp
${CXX:-clang++} -std=c++20 -O3 "$cpu" -pthread -Wall -Wextra -DFRYFISH_RECORD "$core"/{attacks,position,search,network,network-weights}.cpp order.cpp -o "$out/order"
for ((i = 0; i < threads; i++)); do "$out/order" record "$boards" "$out/tried-$i.bin" "$i" "$threads" & done
wait
"$out/order" fit "$core/order-numbers.h" "$out"/tried-*.bin
rm "$out"/tried-*.bin
