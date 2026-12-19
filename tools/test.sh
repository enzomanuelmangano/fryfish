#!/bin/bash
# Runs the engine's tests on what build.sh made.  test.sh [out-dir]
set -euo pipefail
cd "$(dirname "$0")/.."
out=${1:-build}
echo rules; "$out/rules"
echo engine; "$out/engine"
echo module; "$out/module"
echo answers; "$out/answers" | diff tests/answers.json - && echo same
