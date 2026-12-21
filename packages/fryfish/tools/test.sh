#!/bin/bash
# Runs the engine's tests on what build.sh made.  test.sh [out-dir]
set -euo pipefail
cd "$(dirname "$0")/.."
out=${1:-build}
echo rules; "$out/rules"
echo engine; "$out/engine"
echo answers; "$out/answers" | diff tests/answers.json - && echo same
echo uci
# To the end of a deep endgame, and past what is not a position of chess.
said=$("$out/uci" <<'END' | grep -c '^bestmove'
position fen 8/8/8/4k3/8/8/4P3/4K3 w - - 0 1
go movetime 500
position fen 8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1 moves b4f4
go movetime 500
position fen QQQQQQQQ/QQ6/8/8/8/8/8/K6k w - - 0 1 moves a1a2
go movetime 100
position startpos
go depth 6
END
)
[ "$said" = 4 ] && echo same
