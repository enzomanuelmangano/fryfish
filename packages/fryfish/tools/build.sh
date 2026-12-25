#!/bin/bash
# Builds the engine's tests and tools.  build.sh [out-dir]
#   SANITIZE=address,undefined build.sh out    the same, watched for mistakes in memory
#   M32=1 build.sh out                         for a 32-bit processor, as old Android phones have
set -euo pipefail
cd "$(dirname "$0")"
out=${1:-../build}
objects=$out/objects
mkdir -p "$objects"
core=../cpp
case "$(uname -m)" in arm64 | aarch64) cpu=-mcpu=native ;; *) cpu=-march=native ;; esac
flags="-std=c++20 -O3 $cpu -pthread -Wall -Wextra"
[ -n "${M32:-}" ] && flags="-m32 -msse2 -std=c++20 -O3 -pthread -Wall -Wextra"
[ -n "${SANITIZE:-}" ] && flags="-std=c++20 -O1 -g -fsanitize=$SANITIZE -fno-sanitize-recover=all -pthread -Wall -Wextra"
compile="${CXX:-clang++} $flags"
# Runs the commands it reads, a line each, as many at a time as there are processors.
together() { tr '\n' '\0' | xargs -0 -n 1 -P "$(getconf _NPROCESSORS_ONLN)" sh -c; }

# Each file of the engine once.
for file in attacks position search player people people-weights network network-weights; do
  [ -f "$core/$file.cpp" ] && echo "$compile -c $core/$file.cpp -o '$objects/$file.o'"
done > "$objects/commands"
echo "$compile -DFRYFISH_RECORD -c $core/search.cpp -o '$objects/search-record.o'" >> "$objects/commands"
together < "$objects/commands"

rules="'$objects/attacks.o' '$objects/position.o'"
search="$rules '$objects/search.o' '$objects/player.o' '$objects/people.o' '$objects/people-weights.o'"
{
  echo "$compile $rules ../tests/rules.cpp -o '$out/rules'"
  # What the network learns from: boards of real games, a teacher's scores, and the feeder of train.py.
  for tool in boards label; do echo "$compile $rules $tool.cpp -o '$out/$tool'"; done
  echo "$compile -shared -fPIC loader.cpp -o '$out/loader.so'"
  # What a change is worth: matches, exams and energy, with any UCI engine.
  for tool in duel exam tune; do echo "$compile $rules $tool.cpp -o '$out/$tool'"; done
  echo "$compile energy.cpp -o '$out/energy'"
  # Generation zero: the hand-written evaluation in place of the network.
  for tool in uci selfplay; do echo "$compile $search bootstrap.cpp $tool.cpp -o '$out/${tool}0'"; done
  # The network, compiled in or read from $FRYFISH_NETWORK.
  if [ -f "$core/network-weights.cpp" ]; then
    network="'$objects/network.o' '$objects/network-weights.o' -DFRYFISH_NETWORK_FILE"
    for tool in uci selfplay ladder people mirror; do echo "$compile $search $network $tool.cpp -o '$out/$tool'"; done
    echo "$compile ${search/search.o/search-record.o} $network order.cpp -o '$out/order'"
    for test in engine answers puzzles; do echo "$compile $search $network ../tests/$test.cpp -o '$out/$test'"; done
  fi
} | together
