// Takes out of games people played what they saw and what they moved, by how
// strong they were: what `people.py` learns from.
//   zstdcat lichess_db_standard_rated_2026-11.pgn.zst | people OUT EACH THREADS
// Games of three minutes or more between players of about the same rating, and
// no move made with the clock running out. EACH is how many positions are kept
// for every 200 points of rating, one in five of a game at most. OUT.boards
// and OUT.moves say nothing of who played.
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "../cpp/people.h"
#include "pgn.h"

using namespace fry;

constexpr int LOWEST = 400, STEP = 200, BUCKETS = 11;  // 400–599 … 2400 and over

struct Seen {
  Sight sight;
  uint64_t moves;  // where its legal moves begin in OUT.moves
  uint16_t rating, count, played, ply;
  uint32_t game;  // a number of its own, to keep a game on one side of a split
  uint32_t zero;
};
struct Legal {
  uint16_t move;  // from | to << 6 | promotion << 12, seen from the side to move
  Glimpse glimpse;
};
static_assert(sizeof(Legal) == 6);

static std::string_view tag(std::string_view line) {
  const size_t a = line.find('"'), b = line.rfind('"');
  return a < b ? line.substr(a + 1, b - a - 1) : std::string_view{};
}
static int number(std::string_view t) { return std::atoi(std::string(t.substr(0, 9)).c_str()); }

int main(int argc, char** argv) {
  if (argc < 4) return std::puts("zstdcat GAMES.pgn.zst | people OUT EACH THREADS"), 1;
  attacks::init();
  const std::string out = argv[1];
  std::FILE* boards = std::fopen((out + ".boards").c_str(), "wb");
  std::FILE* legals = std::fopen((out + ".moves").c_str(), "wb");
  if (!boards || !legals) return 1;
  const int64_t each = std::atoll(argv[2]);
  std::atomic<int64_t> had[BUCKETS] = {};
  std::atomic<uint32_t> games{0};
  std::mutex mutex;
  uint64_t written = 0;
  std::vector<std::thread> threads;
  for (int t = 0; t < std::atoi(argv[3]); t++)
    threads.emplace_back([&, t] {
      std::mt19937_64 random(uint64_t(t) + 1);
      Accumulators eyes(openNetwork());
      std::vector<Seen> found;
      std::vector<Legal> moves;
      Position start;
      start.setFen(Position::START);
      for (std::string block; take(block);) {
        std::string_view text = block;
        int elo[2] = {}, base = 0;
        bool fair = false;
        found.clear(), moves.clear();
        while (!text.empty()) {
          std::string_view line = cut(text, '\n');
          if (line.starts_with("[Event ")) fair = line.find("Rated") != line.npos, elo[0] = elo[1] = base = 0;
          else if (line.starts_with("[WhiteElo ")) elo[0] = number(tag(line));
          else if (line.starts_with("[BlackElo ")) elo[1] = number(tag(line));
          else if (line.starts_with("[TimeControl ")) base = number(tag(line));
          else if (line.starts_with("[WhiteTitle \"BOT") || line.starts_with("[BlackTitle \"BOT")) fair = false;
          if (!line.starts_with("1.") || !fair || base < 180 || std::abs(elo[0] - elo[1]) > 200) continue;
          const auto bucketOf = [](int e) { return e < LOWEST ? -1 : std::min((e - LOWEST) / STEP, BUCKETS - 1); };
          const int buckets[2] = {bucketOf(elo[0]), bucketOf(elo[1])};
          const auto wants = [&](int b) { return b >= 0 && had[b] < each; };
          if (!wants(buckets[0]) && !wants(buckets[1])) continue;
          const uint32_t game = games++;
          Position p = start;
          Move last[2];
          int clock[2] = {base, base};
          for (int ply = 0; !line.empty();) {
            const std::string_view word = cut(line, line[0] == '{' ? '}' : ' ');
            if (word.empty() || (word[0] >= '0' && word[0] <= '9')) continue;
            if (word[0] == '{') {
              const size_t c = word.find("%clk ");
              int h, m, s;
              if (c != word.npos && std::sscanf(std::string(word.substr(c + 5, 12)).c_str(), "%d:%d:%d", &h, &m, &s) == 3) clock[~p.side & 1] = h * 3600 + m * 60 + s;
              continue;
            }
            const Move played = moveOf(p, word);
            if (!played) break;
            const int b = buckets[p.side];
            if (random() % 5 == 0 && wants(b) && clock[p.side] >= 20) {
              MoveList list;
              p.generateLegal(list);
              if (list.size > 1) {
                had[b]++;
                Seen seen{Sight::of(p, last[~p.side & 1], last[p.side]), moves.size(), uint16_t(elo[p.side]), uint16_t(list.size), 0, uint16_t(ply), game, 0};
                Glimpse glimpses[256];
                Glimpse::of(p, list, eyes, glimpses);
                const int flip = p.side == BLACK ? 56 : 0;
                for (int i = 0; i < list.size; i++) {
                  const Move m = list[i];
                  if (m == played) seen.played = uint16_t(i);
                  moves.push_back({uint16_t((m.from() ^ flip) | (m.to() ^ flip) << 6 | (m.isPromotion() ? m.promotion() : 0) << 12), glimpses[i]});
                }
                found.push_back(seen);
              }
            }
            last[p.side] = played, ply++;
            p = p.after(played);
          }
        }
        std::lock_guard lock(mutex);
        for (Seen& s : found) s.moves += written;
        written += moves.size();
        std::fwrite(found.data(), sizeof(Seen), found.size(), boards);
        std::fwrite(moves.data(), sizeof(Legal), moves.size(), legals);
        bool done = true;
        for (const auto& h : had) done &= h >= each;
        if (done) break;
      }
    });
  for (auto& t : threads) t.join();
  std::fclose(boards), std::fclose(legals);
  for (int b = 0; b < BUCKETS; b++) std::printf("%d %lld\n", LOWEST + b * STEP, (long long)had[b]);
}
