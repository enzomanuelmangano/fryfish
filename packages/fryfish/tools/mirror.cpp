// Puts a level in front of the boards people of its strength had, and tells how
// far what it plays is from what they played: how often it is the same move, and
// how often each kind of mistake is made, theirs and its own.
//   zstdcat GAMES.pgn.zst | mirror LEVEL RATING BOARDS THREADS [STYLE: rating care nodes whim]
#include <atomic>
#include <cstdlib>
#include <random>
#include <thread>
#include <vector>

#include "../cpp/people.h"
#include "../cpp/player.h"
#include "load-network.h"
#include "pgn.h"

struct Kinds {
  static constexpr int N = 11;
  static constexpr const char* NAMES[N] = {"loses in the exchange", "leaves a pawn", "leaves a piece", "leaves a rook or a queen", "allows mate in one", "takes what is free", "gives check", "far from his best at a glance", "loses two pawns", "loses four pawns", "of these, for a piece left there"};
  double of[N] = {};
  double boards = 0;
  // `lost`: centipawns, for a judge that looks further than either.
  void add(const Glimpse& g, int lost) {
    of[0] += g.exchange < 3, of[1] += g.danger == 1, of[2] += g.danger == 2, of[3] += g.danger == 3 || g.danger == 4;
    of[4] += g.danger == 5, of[5] += g.exchange > 5, of[6] += g.check > 0, of[7] += g.loss > 30, of[8] += lost >= 200, of[9] += lost >= 400, of[10] += lost >= 400 && (g.danger >= 2 || g.exchange < 4), boards++;
  }
};

int main(int argc, char** argv) {
  if (argc < 5) return std::puts("zstdcat GAMES.pgn.zst | mirror LEVEL RATING BOARDS THREADS"), 1;
  attacks::init();
  const int level = std::atoi(argv[1]), rating = std::atoi(argv[2]);
  Style style = styleOf(level);
  if (argc > 8) style = {std::atof(argv[5]), std::atof(argv[6]), std::strtoull(argv[7], nullptr, 10), std::atof(argv[8])};
  const int64_t most = std::atoll(argv[3]);
  std::atomic<int64_t> asked{0};
  std::mutex mutex;
  Kinds people, own;
  double same = 0;
  std::vector<std::thread> threads;
  for (int t = 0; t < std::atoi(argv[4]); t++)
    threads.emplace_back([&, t] {
      std::mt19937_64 random(uint64_t(t) + 5);
      Player player;
      Accumulators eyes(openNetwork());
      Player judge;
      const auto worth = [&](const Game& g) {
        Limits limits;
        limits.hardNodes = 3000;
        const Result r = judge.analyse(g, limits);
        return std::clamp(r.line.empty() ? (g.position.inCheck() ? -MATE_SCORE : 0) : r.score, -1000, 1000);
      };
      Position start;
      start.setFen(Position::START);
      for (std::string block; asked < most && take(block);) {
        std::string_view text = block;
        int elo = 0, base = 0;
        while (!text.empty() && asked < most) {
          std::string_view line = cut(text, '\n');
          const auto value = [&](size_t skip) { return std::atoi(std::string(line.substr(skip, 6)).c_str()); };
          if (line.starts_with("[WhiteElo \"")) elo = value(11);
          else if (line.starts_with("[BlackElo \"")) elo = std::abs(elo - rating) + std::abs(value(11) - rating) < 200 ? rating : 0;
          else if (line.starts_with("[TimeControl \"")) base = value(14);
          if (!line.starts_with("1.") || elo != rating || base < 180) continue;
          Game game;
          game.position = start;
          const uint64_t seed = random();
          while (!line.empty()) {
            const std::string_view word = cut(line, line[0] == '{' ? '}' : ' ');
            if (word.empty() || word[0] == '{' || (word[0] >= '0' && word[0] <= '9')) continue;
            const Move played = moveOf(game.position, word);
            if (!played) break;
            if (random() % 8 == 0) {
              const Choice c = player.choose(game, style, seed, 100000);
              MoveList list;
              game.position.generateLegal(list);
              Glimpse g[256];
              Glimpse::of(game.position, list, eyes, g);
              const int best = worth(game);
              const auto lostBy = [&](Move m) {
                Game next = game;
                next.play(m);
                return best + worth(next);
              };
              const int his = lostBy(played), its = c.move == played ? his : lostBy(c.move);
              std::lock_guard lock(mutex);
              for (int i = 0; i < list.size; i++) {
                if (list[i] == played) people.add(g[i], his);
                if (list[i] == c.move) own.add(g[i], its);
              }
              same += c.move == played, asked++;
            }
            game.play(played);
          }
        }
      }
    });
  for (auto& t : threads) t.join();
  std::printf("level %d on %.0f boards of people rated %d: same move %.1f%%\n", level, own.boards, rating, 100 * same / own.boards);
  for (int k = 0; k < Kinds::N; k++) std::printf("  %-34s people %5.1f%%   level %5.1f%%\n", Kinds::NAMES[k], 100 * people.of[k] / people.boards, 100 * own.of[k] / own.boards);
}
