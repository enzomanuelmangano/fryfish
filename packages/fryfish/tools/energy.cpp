// What the questions of an app cost: energy, processor time and positions, at the
// limits it asks with. Energy is a Mac's own count for the engine's process, so it
// stays true while other programs run; it is still best measured on a quiet one.
//   energy ENGINE QUESTIONS [REPEAT] [KIND]
// QUESTIONS (tests/questions.txt): lines "kind LINES NODES MS", each followed by FENs.
// KIND: only the ones whose name starts so.
#include <signal.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include "ask.h"

int main(int argc, char** argv) {
  signal(SIGPIPE, SIG_IGN);
  if (argc < 3) return std::puts("energy ENGINE QUESTIONS [REPEAT] [KIND]"), 1;
  struct Kind {
    std::string name, lines, limits;
    std::vector<std::string> fens;
  };
  std::vector<Kind> kinds;
  std::ifstream file(argv[2]);
  for (std::string line; std::getline(file, line);) {
    if (line.empty() || line[0] == '#') continue;
    const auto w = words(line);
    if (w.size() == 4) kinds.push_back({w[0], w[1], "nodes " + w[2] + " movetime " + w[3], {}});
    else kinds.back().fens.push_back(line);
  }
  const int repeat = argc > 3 ? std::atoi(argv[3]) : 1;
  std::printf("%-22s %4s %10s %8s %8s | on fast cores only: %8s %8s %8s %8s\n", "each question", "", "positions", "CPU ms", "mJ", "mJ", "nJ/pos", "cyc/pos", "instr/pos");
  for (const Kind& k : kinds) {
    if (argc > 4 && k.name.rfind(argv[4], 0) != 0) continue;
    // The run that cost least: the others were disturbed.
    Spent best;
    uint64_t nodes = 0;
    for (int r = 0; r < repeat; r++) {
      Uci engine(argv[1]);
      engine.say("setoption name MultiPV value " + k.lines);
      engine.ask("startpos", "nodes 1000");
      nodes = 0;
      const Spent before = engine.spent();
      for (const auto& fen : k.fens) {
        engine.say("ucinewgame");
        nodes += engine.ask("fen " + fen, k.limits).nodes;
      }
      const Spent s = engine.spent() - before;
      if (!r || s.nanojoulesOnFast() < best.nanojoulesOnFast()) best = s;
    }
    const double n = double(k.fens.size()), all = double(nodes);
    std::printf("%-22s %4.0f %10.0f %8.1f %8.1f | %27.1f %8.0f %8.0f %8.0f   (%.0f%% ran on slow ones)\n", k.name.c_str(), n, all / n, best.seconds * 1e3 / n, best.nanojoules / 1e6 / n, best.nanojoulesOnFast() / 1e6 / n, best.nanojoulesOnFast() / all,
                best.cyclesOnFast() / all, best.instructions / all, 100 * best.slowShare());
    std::fflush(stdout);
  }
}
