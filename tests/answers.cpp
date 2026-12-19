// What the engine answers to fixed questions, as JSON. The same on every
// processor: CI compares it with answers.json on each, and the example app asks
// the same questions on a phone.
//   answers > answers.json        after a change that is meant to move them
#include <cstdio>

#include "../cpp/core/player.h"

using namespace fry;

int main() {
  const char* fens[] = {
      Position::START,
      "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
      "r1bq1rk1/pp2ppbp/2np1np1/8/3NP3/2N1BP2/PPPQ2PP/R3KB1R w KQ - 3 9",
      "4rrk1/pp1n3p/3q2pQ/2p1pb2/2PP4/2P3N1/P2B2PP/4RRK1 b - - 7 19",
      "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
      "8/5k2/2R2b2/3K1p2/6p1/8/8/8 w - - 0 67",
  };
  Player player;
  const char* comma = "";
  std::printf("{\n  \"moves\": [\n");
  for (const char* fen : fens)
    for (int level = MIN_LEVEL; level <= MAX_LEVEL; level += 300) {
      const Choice c = player.choose(*Game::from(fen, {}), styleOf(level), uint64_t(level), INT64_MAX);
      std::printf("%s    { \"fen\": \"%s\", \"level\": %d, \"uci\": \"%s\", \"nodes\": %llu }", comma, fen, level, c.move.uci().c_str(), (unsigned long long)c.nodes);
      comma = ",\n";
    }
  std::printf("\n  ],\n  \"analyses\": [\n");
  comma = "";
  for (const char* fen : fens) {
    const Game game = *Game::from(fen, {});
    Limits limits;
    limits.lines = 3;
    limits.hardNodes = 100000;
    player.engine().clear(limits.hardNodes);
    const Result r = player.analyse(game, limits);
    std::printf("%s    { \"fen\": \"%s\", \"nodes\": 100000, \"lines\": [", comma, fen);
    const auto print = [&](Move m, int score) { std::printf("{ \"uci\": \"%s\", \"score\": %d }", m.uci().c_str(), centipawns(score, game.position)); };
    print(r.best(), r.score);
    for (const Line& line : r.others) std::printf(", "), print(line.moves[0], line.score);
    std::printf("] }");
    comma = ",\n";
  }
  std::printf("\n  ]\n}\n");
}
