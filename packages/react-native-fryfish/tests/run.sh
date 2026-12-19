#!/bin/bash
# The module's queue, thread and promises, without React Native.
#   SANITIZE=thread tests/run.sh       watched for two threads on the same thing
set -euo pipefail
cd "$(dirname "$0")/.."
flags=(-std=c++20 -O2 -g -pthread -Wall -Wextra)
[ -n "${SANITIZE:-}" ] && flags+=(-fsanitize="$SANITIZE" -fno-sanitize-recover=all)
mkdir -p build
${CXX:-clang++} "${flags[@]}" -Itests/nitro-stub -Icpp cpp/core/*.cpp cpp/HybridFryfish.cpp tests/module.cpp -o build/module
build/module
