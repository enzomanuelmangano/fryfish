// Takes training boards out of games people played: quiet ones, from the seventh
// move on, one in EVERY, so that a game says something new each time.
//   zstdcat lichess_db_standard_rated_2024-05.pgn.zst | boards OUT.bin EVERY THREADS
// Every game has its moves on one line, as in the files of database.lichess.org
// (CC0). Nobody has judged the boards yet: that is for `label`.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "pack.h"
#include "pgn.h"

using namespace fry;

constexpr int OPENING = 12;  // half moves many games share

static void read(std::string_view games, uint64_t every, std::mt19937_64& random, std::vector<Sample>& found) {
  Position start;
  start.setFen(Position::START);
  int result = -1;
  while (!games.empty()) {
    std::string_view line = cut(games, '\n');
    if (line.starts_with("[Result \"")) result = line.starts_with("[Result \"1-0") ? 2 : line.starts_with("[Result \"0-1") ? 0 : line.starts_with("[Result \"1/2") ? 1 : -1;
    if (!line.starts_with("1.") || result < 0) continue;
    Position p = start;
    for (int ply = 0; !line.empty();) {
      const std::string_view word = cut(line, line[0] == '{' ? '}' : ' ');
      if (word.empty() || word[0] == '{' || (word[0] >= '0' && word[0] <= '9')) continue;
      const Move m = moveOf(p, word);
      if (!m) break;
      if (++ply > OPENING && random() % every == 0 && !m.isCapture() && !m.isPromotion() && !p.inCheck() && popcount(p.occupied()) > 2) {
        found.push_back(pack(p, 0));
        found.back().result = uint8_t(result);
      }
      p = p.after(m);
    }
  }
}

int main(int argc, char** argv) {
  if (argc < 4) return std::puts("zstdcat GAMES.pgn.zst | boards OUT EVERY THREADS"), 1;
  attacks::init();
  std::FILE* out = std::fopen(argv[1], "wb");
  if (!out) return 1;
  const uint64_t every = std::max(1ull, std::strtoull(argv[2], nullptr, 10));
  std::vector<std::thread> threads;
  for (int t = 0; t < std::atoi(argv[3]); t++)
    threads.emplace_back([=] {
      std::mt19937_64 random(uint64_t(t) + 1);
      std::vector<Sample> found;
      for (std::string games; take(games); found.clear()) {
        read(games, every, random, found);
        std::fwrite(found.data(), sizeof(Sample), found.size(), out);  // one at a time by itself
      }
    });
  for (auto& thread : threads) thread.join();
  std::fclose(out);
}
