// Solves puzzles in the format of the Lichess puzzle database, on every core or on
// as many THREADS.
//   puzzles FILE NODES [LEAST] [THREADS]
// Solved = every move of the solver; another move counts when it mates as fast
// as the solution. Prints the missed ones to stderr, and fails when fewer than
// LEAST percent are solved. Nodes, not time: the same result on every computer.
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

#include "../cpp/player.h"

using namespace fry;

int main(int argc, char** argv) {
  if (argc < 3) return std::puts("puzzles FILE NODES [LEAST] [THREADS]"), 1;
  std::ifstream file(argv[1]);
  Limits limits;
  limits.hardNodes = std::strtoull(argv[2], nullptr, 10);
  std::mutex mutex;
  std::map<int, std::pair<int, int>> byRating;  // per 500 points: solved, all
  int solved = 0, all = 0, broken = 0;

  std::vector<std::thread> threads;
  const unsigned width = argc > 4 ? unsigned(std::atoi(argv[4])) : std::thread::hardware_concurrency();
  for (unsigned t = 0; t < std::max(1u, width); t++)
    threads.emplace_back([&] {
      Player player;
      std::string line;
      while (true) {
        {
          std::lock_guard lock(mutex);
          if (!std::getline(file, line)) return;
        }
        std::istringstream in(line);
        std::string id, fen, text, rating;
        std::getline(in, id, ','), std::getline(in, fen, ','), std::getline(in, text, ','), std::getline(in, rating, ',');
        if (id == "PuzzleId" || rating.empty()) continue;
        std::vector<std::string> solution, played;
        std::istringstream words(text);
        for (std::string m; words >> m;) solution.push_back(m);
        bool right = true, legal = true;
        std::string wrong;
        for (size_t i = 0; i < solution.size() && right; i++) {
          if (i % 2) {
            const auto game = Game::from(fen, played);
            if (!game) {
              legal = false;
              break;
            }
            const Result r = player.analyse(*game, limits);
            if (r.best().uci() != solution[i]) {
              const int left = int(solution.size() - i + 1) / 2;
              if (line.find(" mate") != std::string::npos || line.find(",mate") != std::string::npos)
                if (isMate(r.score) && mateIn(r.score) > 0 && mateIn(r.score) <= left) break;
              right = false;
              wrong = r.best().uci() + " for " + solution[i];
            }
          }
          played.push_back(solution[i]);
        }
        std::lock_guard lock(mutex);
        if (!legal) {
          broken++;
          std::cerr << "not a game: " << line << '\n';
          continue;
        }
        auto& [good, tried] = byRating[std::atoi(rating.c_str()) / 500 * 500];
        all++, tried++;
        if (right) solved++, good++;
        else std::cerr << id << ' ' << rating << ' ' << wrong << '\n';
      }
    });
  for (auto& thread : threads) thread.join();

  for (const auto& [rating, count] : byRating) std::printf("%4d  %d of %d  %.2f%%\n", rating, count.first, count.second, 100.0 * count.first / count.second);
  const double share = all ? 100.0 * solved / all : 0;
  std::printf("solved %d of %d  %.2f%%\n", solved, all, share);
  return broken || !all || (argc > 3 && share < std::atof(argv[3]));
}
