// Measures how far apart two ways of playing are, by playing them.
//   ladder levels [games]                         every level against the one 100 below
//   ladder styles games rating care nodes whim rating care nodes whim ...   each row against the next
//   ladder won BOARDS                             whether a level wins what is won: a FEN on each line
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <random>
#include <thread>

#include "../cpp/player.h"
#ifdef FRYFISH_NETWORK_FILE
#include "load-network.h"
#endif

using namespace fry;

// From White's side: 2 won, 1 drawn, 0 lost.
static int play(Player* players[2], const Style* styles[2], const Position& opening, uint64_t seed, bool toTheEnd = false) {
  Game game;
  game.position = opening;
  game.plies = 8;
  // As in the app, one seed is one game.
  // Two clear-headed players who both see one of them winning need not go on.
  const bool clear = !toTheEnd && !styles[WHITE]->whim && !styles[BLACK]->whim;
  int decided = 0;
  for (int ply = 0; ply < 300; ply++) {
    const Position& p = game.position;
    int seen = 0;
    for (Key k : game.played) seen += k == p.key;
    if (seen >= 2 || p.halfmoves >= 100 || p.insufficientMaterial()) return 1;
    const Choice c = players[p.side]->choose(game, *styles[p.side], seed + uint64_t(p.side), INT64_MAX);
    if (!c.move) return p.inCheck() ? (p.side == WHITE ? 0 : 2) : 1;
    const int white = p.side == WHITE ? c.score : -c.score;
    decided = white >= 1000 ? std::max(decided, 0) + 1 : white <= -1000 ? std::min(decided, 0) - 1 : 0;
    if (clear && std::abs(decided) >= 6) return decided > 0 ? 2 : 0;
    game.played.push_back(p.key);
    game.position = p.after(c.move);
    game.plies++;
  }
  return 1;
}

struct Score {
  int won = 0, drawn = 0, lost = 0;
  double rate() const { return (won + drawn * 0.5) / std::max(1, won + drawn + lost); }
  double elo() const {
    const double r = std::clamp(rate(), 0.002, 0.998);
    return -400 * std::log10(1 / r - 1);
  }
  double margin() const {
    const double n = won + drawn + lost, r = rate();
    const double spread = std::sqrt((won * (1 - r) * (1 - r) + drawn * (0.5 - r) * (0.5 - r) + lost * r * r) / n / n);
    return 1.96 * spread * 400 / std::log(10) / std::max(r * (1 - r), 0.002);
  }
};

static Score match(const Style& strong, const Style& weak, int games, int threads) {
  std::atomic<int> next{0}, won{0}, drawn{0}, lost{0};
  std::vector<std::thread> pool;
  for (int t = 0; t < threads; t++)
    pool.emplace_back([&] {
      Player a, b;
      for (int i; (i = next++) < games;) {
        // Each opening is played twice, with the sides swapped.
        std::mt19937_64 random(uint64_t(i / 2) * 7919 + 13);
        Position opening;
        opening.setFen(Position::START);
        for (int ply = 0; ply < 4; ply++) {
          MoveList list;
          opening.generateLegal(list);
          opening = opening.after(list[int(random() % uint64_t(list.size))]);
        }
        const bool strongIsWhite = i % 2 == 0;
        Player* players[2] = {strongIsWhite ? &a : &b, strongIsWhite ? &b : &a};
        const Style* styles[2] = {strongIsWhite ? &strong : &weak, strongIsWhite ? &weak : &strong};
        const int result = play(players, styles, opening, uint64_t(i) * 104729);
        const int mine = strongIsWhite ? result : 2 - result;
        (mine == 2 ? won : mine == 1 ? drawn : lost)++;
      }
    });
  for (std::thread& t : pool) t.join();
  return {won, drawn, lost};
}

// From boards where one side is far ahead: how often a level wins with it, against someone
// who defends well. No match between two levels says it, because both throw away as much,
// nor one where who is far behind resigns.
static void wins(const char* path, int threads) {
  std::vector<std::pair<Position, Color>> boards;
  std::ifstream in(path);
  Player judge;
  Limits limits;
  limits.hardNodes = 20000;
  for (std::string fen; std::getline(in, fen);)
    if (const auto game = Game::from(fen, {})) {
      const int score = judge.analyse(*game, limits).score;
      if (std::abs(score) >= 500) boards.push_back({game->position, score > 0 ? game->position.side : ~game->position.side});
    }
  std::printf("%zu won boards\n", boards.size());
  const Style defends{2500, 40, 3000, 0};
  for (int level = 600; level <= MAX_LEVEL; level += 300) {
    const Style style = styleOf(level);
    std::atomic<size_t> next{0};
    std::atomic<int> count[3] = {};
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; t++)
      pool.emplace_back([&] {
        Player a, b;
        for (size_t i; (i = next++) < boards.size();) {
          const auto& [board, ahead] = boards[i];
          Player* players[2] = {ahead == WHITE ? &a : &b, ahead == WHITE ? &b : &a};
          const Style* styles[2] = {ahead == WHITE ? &style : &defends, ahead == WHITE ? &defends : &style};
          const int result = play(players, styles, board, i * 104729, true);
          count[ahead == WHITE ? result : 2 - result]++;
        }
      });
    for (std::thread& t : pool) t.join();
    const double part = 100.0 / double(std::max<size_t>(boards.size(), 1));
    std::printf("%4d  wins %3.0f%%  draws %3.0f%%  loses %3.0f%%\n", level, part * count[2], part * count[1], part * count[0]);
    std::fflush(stdout);
  }
}

int main(int argc, char** argv) {
#ifdef FRYFISH_NETWORK_FILE
  if (const char* path = std::getenv("FRYFISH_NETWORK")) loadNetwork(path);
#endif
  attacks::init();
  const int threads = std::getenv("THREADS") ? std::atoi(std::getenv("THREADS")) : 10;
  if (argc > 2 && !std::strcmp(argv[1], "won")) return wins(argv[2], threads), 0;
  const bool styles = argc > 1 && !std::strcmp(argv[1], "styles");
  const int games = argc > 2 ? std::atoi(argv[2]) : 400;
  std::vector<Style> rows;
  if (styles)
    for (int i = 3; i + 3 < argc; i += 4) rows.push_back({std::atof(argv[i]), std::atof(argv[i + 1]), std::strtoull(argv[i + 2], nullptr, 10), std::atof(argv[i + 3])});
  else
    for (int level = MIN_LEVEL; level <= MAX_LEVEL; level += 100) rows.push_back(styleOf(level));

  double sum = 0;
  for (size_t i = 1; i < rows.size(); i++) {
    const Score s = match(rows[i], rows[i - 1], games, threads);
    sum += s.elo();
    std::printf("%2zu  rating %4.0f care %6.3f nodes %7llu whim %.3f   +%d =%d -%d   %+5.0f ±%.0f   total %+.0f\n", i, rows[i].rating, rows[i].care,
                (unsigned long long)rows[i].nodes, rows[i].whim, s.won, s.drawn, s.lost, s.elo(), s.margin(), sum);
    std::fflush(stdout);
  }
}
