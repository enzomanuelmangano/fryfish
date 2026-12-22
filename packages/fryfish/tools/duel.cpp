// Is one engine stronger than another? Plays pairs of games, each opening twice
// with the colours swapped, and stops as soon as the answer is sure enough: a
// sequential test between "worth LOW points" and "worth HIGH points", 5% wrong
// either way. On a Mac it also says what each of the two spent.
//   duel NEW OLD OPENINGS [nodes=8000] [oldnodes=NODES] [low=0] [high=5] [games=40000] [threads=5] [fresh=1] [lines=1]
// OPENINGS has a FEN on each line. `fresh` empties the memory before each move, as
// an app that asks one question at a time does.
#include <signal.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../cpp/position.h"
#include "ask.h"

using namespace fry;

namespace {

struct Player {
  explicit Player(const char* path) : engine(path) {}
  Uci engine;
  uint64_t nodes = 0, moves = 0;
};

// 2 when White wins, 1 for a draw, 0 when Black wins.
int play(Player* players[2], const std::string how[2], bool fresh, const std::string& opening) {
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

double rateOf(double elo) { return 1 / (1 + std::pow(10, -elo / 400)); }
double eloOf(double rate) { return -400 * std::log10(1 / std::clamp(rate, 1e-4, 1 - 1e-4) - 1); }

}  // namespace

int main(int argc, char** argv) {
  signal(SIGPIPE, SIG_IGN);
  attacks::init();
  if (argc < 4) return std::puts("duel NEW OLD OPENINGS [nodes=8000] [oldnodes=] [low=0] [high=5] [games=40000] [threads=5] [fresh=1] [lines=1]"), 1;
  std::map<std::string, std::string> set = {{"nodes", "8000"}, {"oldnodes", ""}, {"low", "0"}, {"high", "5"}, {"games", "40000"}, {"threads", "5"}, {"fresh", "1"}, {"skip", "0"}, {"lines", "1"}};
  for (int i = 4; i < argc; i++) {
    const std::string a = argv[i];
    const size_t eq = a.find('=');
    if (eq == a.npos || !set.count(a.substr(0, eq))) return std::printf("what is %s?\n", argv[i]), 1;
    set[a.substr(0, eq)] = a.substr(eq + 1);
  }
  if (set["oldnodes"].empty()) set["oldnodes"] = set["nodes"];
  std::vector<std::string> openings;
  std::ifstream file(argv[3]);
  for (std::string f; std::getline(file, f);)
    if (!f.empty()) openings.push_back(f);
  const double low = std::atof(set["low"].c_str()), high = std::atof(set["high"].c_str());
  const int pairs = std::atoi(set["games"].c_str()) / 2, skip = std::atoi(set["skip"].c_str());
  const bool fresh = set["fresh"] == "1";

  std::mutex mutex;
  std::atomic<int> next{0};
  std::atomic<bool> over{false};
  int results[5] = {}, done = 0, drawn = 0, won = 0, lost = 0;
  Spent spent[2];
  uint64_t nodes[2] = {}, moves[2] = {};
  double llr = 0;
  const auto say = [&](const char* verdict) {
    double mean = 0, square = 0;
    for (int i = 0; i < 5; i++) mean += results[i] * i / 4.0, square += results[i] * i * i / 16.0;
    mean /= done, square = square / done - mean * mean;
    const double error = 1.96 * std::sqrt(square / done);
    std::printf("%6d games  +%d =%d -%d  %+.1f points, %+.1f to %+.1f  llr %.2f%s\n", 2 * done, won, drawn, lost, eloOf(mean), eloOf(mean - error), eloOf(mean + error), llr, verdict);
    std::fflush(stdout);
  };
  std::vector<std::thread> pool;
  for (int t = 0; t < std::atoi(set["threads"].c_str()); t++)
    pool.emplace_back([&] {
      Player one(argv[1]), two(argv[2]);
      for (Player* u : {&one, &two}) u->engine.say("setoption name MultiPV value " + set["lines"] + "\nsetoption name Explain value false");
      const std::string hows[2] = {"nodes " + set["nodes"], "nodes " + set["oldnodes"]};
      for (int i; !over && (i = next++) < pairs;) {
        const std::string& opening = openings[size_t(i + skip) % openings.size()];
        int points = 0;
        for (int swap = 0; swap < 2; swap++) {
          Player* players[2] = {swap ? &two : &one, swap ? &one : &two};
          const std::string how[2] = {hows[swap], hows[!swap]};
          const int white = play(players, how, fresh, opening), mine = swap ? 2 - white : white;
          points += mine;
          std::lock_guard lock(mutex);
          (mine == 2 ? won : mine ? drawn : lost)++;
        }
        std::lock_guard lock(mutex);
        results[points]++, done++;
        double mean = 0, square = 0;
        for (int k = 0; k < 5; k++) mean += results[k] * k / 4.0, square += results[k] * k * k / 16.0;
        mean /= done, square = square / done - mean * mean;
        const double a = rateOf(low), b = rateOf(high);
        llr = done > 50 && square > 0 ? done * (b - a) * (2 * mean - a - b) / (2 * square) : 0;
        if (std::abs(llr) > 2.94 && !over) over = true;
        if (done % 250 == 0) say("");
      }
      std::lock_guard lock(mutex);
      int k = 0;
      for (Player* u : {&one, &two}) spent[k] += u->engine.spent(), nodes[k] += u->nodes, moves[k++] += u->moves;
    });
  for (auto& t : pool) t.join();
  say(llr > 2.94 ? "  YES" : llr < -2.94 ? "  NO" : "  not sure");
  for (int k = 0; k < 2; k++)
    if (spent[k].fastInstructions)
      std::printf("%s: a move %.0f positions, %.3f ms, %.2f mJ on the fast cores; a position %.0f nJ, %.0f cycles, %.0f instructions\n", k ? "old" : "new", double(nodes[k]) / double(moves[k]), spent[k].seconds * 1e3 / double(moves[k]),
                  spent[k].nanojoulesOnFast() / 1e6 / double(moves[k]), spent[k].nanojoulesOnFast() / double(nodes[k]), spent[k].cyclesOnFast() / double(nodes[k]), spent[k].instructions / double(nodes[k]));
  return llr < -2.94;
}
