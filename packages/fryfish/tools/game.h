// A game between two UCI engines, for the tools that let engines play.
#pragma once
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "../cpp/position.h"
#include "ask.h"

using namespace fry;

struct Player {
  // Every position is spent, so that two of them can be compared.
  explicit Player(const char* path, const std::string& lines = "1") : engine(path) { engine.say("setoption name MultiPV value " + lines + "\nsetoption name Explain value false"); }
  Uci engine;
  uint64_t nodes = 0, moves = 0;
};

// 2 when White wins, 1 for a draw, 0 when Black wins. `how` is what each is told
// after `go`; `fresh` empties their memory before each move.
inline int play(Player* players[2], const std::string how[2], bool fresh, const std::string& opening) {
  Position p;
  p.setFen(opening);
  std::string start = opening, moves;
  std::vector<Key> seen;
  for (Player* u : {players[0], players[1]}) u->engine.say("ucinewgame");
  int won[2] = {0, 0}, level = 0;
  for (int ply = 0; ply < 400; ply++) {
    MoveList legal;
    p.generateLegal(legal);
    if (!legal.size) return p.inCheck() ? (p.side == WHITE ? 0 : 2) : 1;
    if (p.halfmoves >= 100 || p.insufficientMaterial() || std::count(seen.begin(), seen.end(), p.key) >= 2) return 1;
    seen.push_back(p.key);
    Player& u = *players[p.side];
    if (fresh) u.engine.say("ucinewgame");
    const Answer a = u.engine.ask("fen " + start + (moves.empty() ? "" : " moves" + moves), how[p.side]);
    u.nodes += a.nodes, u.moves++;
    const int score = a.lines.empty() ? 0 : a.lines[0].score;
    const Move m = p.parse(a.best);
    if (!m) {
      std::fprintf(stderr, "not a legal move in %s\n", p.fen().c_str());
      std::exit(1);
    }
    // Both agree for a while: no need to see the end.
    const int white = p.side == WHITE ? score : -score;
    won[WHITE] = white >= 700 ? won[WHITE] + 1 : 0;
    won[BLACK] = white <= -700 ? won[BLACK] + 1 : 0;
    level = ply >= 60 && std::abs(score) <= 8 ? level + 1 : 0;
    if (won[WHITE] >= 6) return 2;
    if (won[BLACK] >= 6) return 0;
    if (level >= 10) return 1;
    p = p.after(m);
    if (p.halfmoves == 0) start = p.fen(), moves.clear(), seen.clear();
    else moves += " " + m.uci();
  }
  return 1;
}
