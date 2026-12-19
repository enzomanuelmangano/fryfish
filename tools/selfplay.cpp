// Plays the engine against itself and writes the quiet positions of every game.
//   selfplay out.bin positions threads nodes [seed]
#include <atomic>
#include <cstdio>
#include <mutex>
#include <random>
#include <thread>

#include "../cpp/core/search.h"
#include "sample.h"
#ifdef FRYFISH_NETWORK_FILE
#include "load-network.h"
#endif

using namespace fry;

static Sample pack(const Position& p, int score) {
  Sample s{};
  s.occupied = p.occupied();
  Bitboard b = s.occupied;
  for (int i = 0; b; i++) s.pieces[i / 2] |= uint8_t(p.at(popLsb(b)) << (i % 2 * 4));
  s.score = int16_t(p.side == WHITE ? score : -score);
  s.side = p.side;
  return s;
}

int main(int argc, char** argv) {
  if (argc < 5) return 1;
#ifdef FRYFISH_NETWORK_FILE
  if (const char* path = std::getenv("FRYFISH_NETWORK")) loadNetwork(path);
#endif
  const uint64_t wanted = std::strtoull(argv[2], nullptr, 10);
  const int threads = std::atoi(argv[3]);
  const uint64_t budget = std::strtoull(argv[4], nullptr, 10);
  const uint64_t seed = argc > 5 ? std::strtoull(argv[5], nullptr, 10) : std::random_device{}();
  std::FILE* out = std::fopen(argv[1], "ab");
  std::mutex writing;
  std::atomic<uint64_t> written{0}, games{0};
  const auto started = std::chrono::steady_clock::now();

  std::vector<std::thread> pool;
  for (int t = 0; t < threads; t++)
    pool.emplace_back([&, t] {
      std::mt19937_64 random(seed * 1000003 + uint64_t(t));
      Engine engine(8);
      Limits limits;
      limits.softNodes = budget;
      limits.hardNodes = budget * 4;
      std::vector<Sample> game;
      while (written < wanted) {
        engine.clear();
        game.clear();
        Position p;
        p.setFen(Position::START);
        std::vector<Key> played;
        const int randomPlies = 7 + int(random() % 3);
        bool dead = false;
        for (int i = 0; i < randomPlies && !dead; i++) {
          MoveList list;
          p.generateLegal(list);
          if (!list.size) dead = true;
          else {
            played.push_back(p.key);
            p = p.after(list[int(random() % uint64_t(list.size))]);
          }
        }
        if (dead) continue;

        int result = 1, winning = 0, level = 0;
        for (int ply = 0; ply < 400; ply++) {
          int seen = 0;
          for (Key k : played) seen += k == p.key;
          if (seen >= 2 || p.halfmoves >= 100 || p.insufficientMaterial()) break;
          const Result r = engine.search(p, played, limits);
          if (!r.best()) {
            if (p.inCheck()) result = p.side == WHITE ? 0 : 2;
            break;
          }
          const int score = r.score, white = p.side == WHITE ? score : -score;
          if (ply == 0 && std::abs(score) > 500) {
            dead = true;  // the random opening already decided it
            break;
          }
          winning = std::abs(score) > 2000 ? winning + 1 : 0;
          level = ply > 80 && std::abs(score) < 8 ? level + 1 : 0;
          if (isMate(score) || winning >= 5) {
            result = white > 0 ? 2 : 0;
            break;
          }
          if (level >= 12) break;
          if (!p.inCheck() && !r.best().isNoisy()) game.push_back(pack(p, score));
          played.push_back(p.key);
          p = p.after(r.best());
        }
        if (dead) continue;
        for (Sample& s : game) s.result = uint8_t(result);
        std::lock_guard lock(writing);
        std::fwrite(game.data(), sizeof(Sample), game.size(), out);
        written += game.size();
        if (++games % 1000 == 0) {
          const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
          std::printf("%llu games, %.2fM positions, %.0f/s\n", (unsigned long long)games.load(), double(written) / 1e6, double(written) / seconds);
          std::fflush(stdout);
          std::fflush(out);
        }
      }
    });
  for (std::thread& t : pool) t.join();
  std::fclose(out);
}
