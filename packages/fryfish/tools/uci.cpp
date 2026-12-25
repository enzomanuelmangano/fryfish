// The engine behind the UCI protocol, to play it against others on a computer.
// Not part of the app.
#include <cstdio>
#include <functional>
#include <iostream>
#include <optional>
#include <random>
#include <sstream>

#include "../cpp/player.h"
#include "../cpp/thread.h"
#ifdef FRYFISH_NETWORK_FILE
#include "load-network.h"
#endif

using namespace fry;

static void bench(Engine& engine) {
  const char* fens[] = {
      Position::START,
      "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
      "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10",
      "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
      "2rq1rk1/pb1n1ppN/4p3/1pb5/3P1Pn1/P1N5/1PQ1B1PP/R1B2RK1 b - - 0 16",
      "8/8/1p1r1k2/p1pPN1p1/P3KnP1/1P6/8/3R4 b - - 0 1",
      "r1bq1rk1/pp2ppbp/2np1np1/8/3NP3/2N1BP2/PPPQ2PP/R3KB1R w KQ - 3 9",
      "4rrk1/pp1n3p/3q2pQ/2p1pb2/2PP4/2P3N1/P2B2PP/4RRK1 b - - 7 19",
  };
  uint64_t nodes = 0;
  int64_t ms = 0;
  for (const char* fen : fens) {
    engine.clear();
    Position p;
    p.setFen(fen);
    Limits limits;
    limits.depth = 14;
    const Result r = engine.search(p, {}, limits);
    nodes += r.nodes;
    ms += r.ms;
  }
  std::printf("%llu nodes %lld nps\n", (unsigned long long)nodes, (long long)(nodes * 1000 / std::max<int64_t>(ms, 1)));
}

int main(int argc, char** argv) {
#ifdef FRYFISH_NETWORK_FILE
  if (const char* path = std::getenv("FRYFISH_NETWORK")) loadNetwork(path);
#endif
  Player player(16);
  Engine& engine = player.engine();
  if (argc > 1 && std::string(argv[1]) == "bench") return bench(engine), 0;

  Position position;
  bool playable = position.setFen(Position::START);
  std::vector<Key> played;
  Move last, before;
  std::optional<Style> style;
  uint64_t seed = std::random_device{}();
  int lines = 1;
  bool fresh = true;
  // Answers as an analysis does. Without it every node asked for is spent, as a
  // match at equal nodes wants.
  bool explain = true;
  // All that is asked up to the next `ucinewgame` is one series: nothing is
  // forgotten in between, and there is room for all of it.
  bool series = false;
  // Not std::thread, whose stack is as small as the system likes: 128 KB with
  // musl, and a deep endgame overflows it.
  std::optional<Thread> searching;
  const auto finish = [&] { searching.reset(); };
  const auto start = [&](std::function<void()> search) {
    searching.emplace(search);
    if (!searching->running()) search();
  };

  std::string line;
  while (std::getline(std::cin, line)) {
    std::istringstream in(line);
    std::string word;
    in >> word;
    if (word == "uci") {
      std::cout << "id name Fryfish\nid author Reactiive\noption name Hash type spin default 16 min 1 max 1024\n"
                   // How a level plays: rating, care, nodes, whim (cpp/player.h).
                   "option name Style type string default\noption name Explain type check default true\noption name Series type check default false\nuciok" << std::endl;
    } else if (word == "isready") {
      std::cout << "readyok" << std::endl;
    } else if (word == "setoption") {
      std::string name;
      in >> word >> name >> word;
      if (name == "MultiPV") in >> lines;
      if (name == "Explain") in >> word, explain = word == "true";
      if (name == "Series") in >> word, series = word == "true";
#ifdef FRYFISH_TUNE
      for (const Number& n : numbers())
        if (name == n.name) in >> *n.value, numbersChanged();
#endif
      Style s;
      if (name == "Style") {
        if (in >> s.rating >> s.care >> s.nodes >> s.whim) style = s;
        else style.reset();  // any other word: at full strength again
      }
#ifdef FRYFISH_TUNE
    } else if (word == "numbers") {
      for (const Number& n : numbers()) std::cout << "number " << n.name << ' ' << *n.value << ' ' << n.low << ' ' << n.high << ' ' << n.step << '\n';
      std::cout << "numbersok" << std::endl;
#endif
    } else if (word == "ucinewgame") {
      finish();
      fresh = true;
      seed++;  // one seed is one game
    } else if (word == "position") {
      finish();
      std::string fen;
      in >> word;
      if (word == "startpos") {
        fen = Position::START;
        in >> word;
      } else {
        while (in >> word && word != "moves") fen += word + " ";
      }
      playable = position.setFen(fen);
      played.clear();
      last = before = {};
      while (playable && in >> word) {
        const Move m = position.parse(word);
        if (!m) break;
        played.push_back(position.key);
        position = position.after(m);
        before = last, last = m;
      }
    } else if (word == "go") {
      finish();
      if (!playable) {
        std::cout << "info string not a position of chess\nbestmove 0000" << std::endl;
        continue;
      }
      Limits limits;
      limits.lines = lines;
      limits.explain = explain;
      int64_t time[2] = {-1, -1}, increment[2] = {0, 0};
      while (in >> word) {
        if (const Move m = position.parse(word)) {  // after `searchmoves`
          limits.among.push_back(m);
          continue;
        }
        if (word == "searchmoves" || word == "infinite") continue;
        int64_t v = 0;
        in >> v;
        if (word == "wtime") time[0] = v;
        if (word == "btime") time[1] = v;
        if (word == "winc") increment[0] = v;
        if (word == "binc") increment[1] = v;
        if (word == "depth") limits.depth = int(v);
        if (word == "nodes") limits.hardNodes = uint64_t(v);
        if (word == "movetime") limits.hardMs = v;
      }
      if (time[position.side] >= 0) {
        const int64_t left = std::max<int64_t>(time[position.side] - 30, 1), inc = increment[position.side];
        limits.explain = false;
        limits.softMs = std::min(left / 30 + inc * 3 / 5, left / 2);
        limits.hardMs = std::min(left / 8 + inc, left * 7 / 10) + 1;
      }
      engine.resume();
      // As the module gets ready for a question: the same one gets the same answer.
      if (fresh) engine.clear(series ? ~0ULL : limits.hardNodes);
      fresh = false;
      if (style) {
        start([&player, position, played, last, before, style, seed] {
          const Choice c = player.choose({position, played, (position.fullmove - 1) * 2 + position.side, last, before}, *style, seed, INT64_MAX);
          std::cout << "info depth " << c.depth << " score cp " << c.score << " nodes " << c.nodes << "\nbestmove " << c.move.uci() << std::endl;
        });
        continue;
      }
      start([&engine, position, played, limits] {
        const Result r = engine.search(position, played, limits);
        int rank = 0;
        const auto print = [&](const std::vector<Move>& line, int score) {
          std::cout << "info depth " << r.depth << " multipv " << ++rank << " score " << (isMate(score) ? "mate " : "cp ") << (isMate(score) ? mateIn(score) : shown(score, popcount(position.occupied()))) << " nodes " << r.nodes << " time " << r.ms << " pv";
          for (Move m : line) std::cout << ' ' << m.uci();
          std::cout << '\n';
        };
        print(r.line, r.score);
        for (const Line& l : r.others) print(l.moves, l.score);
        std::cout << "bestmove " << r.best().uci() << std::endl;
      });
    } else if (word == "stop") {
      engine.stop();
      finish();
    } else if (word == "quit") {
      engine.stop();
      break;
    }
  }
  finish();
}
