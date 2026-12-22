// Is one engine stronger than another? Plays pairs of games, each opening twice
// with the colours swapped, and stops as soon as the answer is sure enough: a
// sequential test between "worth LOW points" and "worth HIGH points", 5% wrong
// either way. On a Mac it also says what each of the two spent.
//   duel NEW OLD OPENINGS [nodes=8000] [oldnodes=NODES] [low=0] [high=5] [games=40000] [threads=5] [fresh=1] [lines=1] [skip=0] [sure=2.94]
// OPENINGS has a FEN on each line, and `skip` starts further down. `fresh` empties
// the memory before each move, as an app that asks one question at a time does.
// `sure` is how much evidence ends it early: 1000 plays every game.
#include <signal.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "game.h"

namespace {

double rateOf(double elo) { return 1 / (1 + std::pow(10, -elo / 400)); }
double eloOf(double rate) { return -400 * std::log10(1 / std::clamp(rate, 1e-4, 1 - 1e-4) - 1); }

}  // namespace

int main(int argc, char** argv) {
  signal(SIGPIPE, SIG_IGN);
  attacks::init();
  if (argc < 4) return std::puts("duel NEW OLD OPENINGS [nodes=8000] [oldnodes=] [low=0] [high=5] [games=40000] [threads=5] [fresh=1] [lines=1] [skip=0] [sure=2.94]"), 1;
  std::map<std::string, std::string> set = {{"nodes", "8000"}, {"oldnodes", ""}, {"low", "0"}, {"high", "5"}, {"games", "40000"}, {"threads", "5"}, {"fresh", "1"}, {"skip", "0"}, {"lines", "1"}, {"sure", "2.94"}};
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
  const double sure = std::atof(set["sure"].c_str());

  std::mutex mutex;
  std::atomic<int> next{0};
  std::atomic<bool> over{false};
  int results[5] = {}, done = 0, drawn = 0, won = 0, lost = 0;
  Spent spent[2];
  uint64_t nodes[2] = {}, moves[2] = {};
  double llr = 0;
  auto said = std::chrono::steady_clock::now();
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
      Player one(argv[1], set["lines"]), two(argv[2], set["lines"]);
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
        if (std::abs(llr) > sure && !over) over = true;
        if (const auto now = std::chrono::steady_clock::now(); now - said > std::chrono::minutes(1)) said = now, say("");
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
