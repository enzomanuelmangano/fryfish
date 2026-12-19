// The search: iterative deepening, principal variation search, and everything
// that lets it skip the moves that do not matter.
#pragma once
#include <atomic>
#include <chrono>
#include <memory>
#include <vector>

#include "network.h"
#include "position.h"

namespace fry {

struct Limits {
  int depth = MAX_PLY - 8;
  // Nodes are the same on every device; milliseconds are only a safety net for
  // slow ones. Past `soft` no new depth is started, past `hard` the search stops.
  uint64_t softNodes = ~0ULL, hardNodes = ~0ULL;
  int64_t softMs = INT64_MAX, hardMs = INT64_MAX;
  // How far off every judgement may be, in centipawns, and which way: see `blurred`.
  int blur = 0;
  uint64_t seed = 0;
  // How many of the best moves get a line of their own. One plays, more explain.
  int lines = 1;
};

struct Line {
  std::vector<Move> moves;
  int score = 0;
};

struct Result {
  std::vector<Move> line;  // empty when there is no legal move
  std::vector<Line> others;  // the next best, when `Limits::lines` asks for them
  int score = 0;
  int depth = 0;
  uint64_t nodes = 0;
  int64_t ms = 0;

  Move best() const { return line.empty() ? Move{} : line[0]; }
};

// A judgement as a weaker player makes it: wrong by about `blur`, always the
// same way for the same position and seed, so a plan built on a mistake is kept.
// Far ahead or behind it clears up, or a weak player would never finish a won
// game. Whole numbers only, so every device agrees.
int blurred(int score, Key key, int blur, uint64_t seed);

// What was learnt about positions already searched.
class TranspositionTable {
 public:
  enum Bound : uint8_t { NONE, UPPER, LOWER, EXACT };
  struct Entry {
    uint16_t key;
    Move move;
    int16_t score;
    int16_t eval;
    uint8_t depth;
    uint8_t ageBound;  // age << 3 | pv << 2 | bound

    Bound bound() const { return Bound(ageBound & 3); }
    bool wasPv() const { return ageBound & 4; }
  };

  explicit TranspositionTable(size_t megabytes);
  ~TranspositionTable();
  TranspositionTable(const TranspositionTable&) = delete;
  TranspositionTable& operator=(const TranspositionTable&) = delete;
  // Empties it, and keeps to the part a search of this many nodes fills: a weak
  // level never touches the rest of the memory.
  void clear(uint64_t nodes);
  bool isEmpty() const { return !count_; }
  void nextSearch() { age_ = uint8_t((age_ + 1) & 31); }
  // The entry for this key, or the one to replace. `hit` says which.
  Entry* probe(Key key, bool& hit);
  void store(Entry* e, Key key, Move m, int score, int eval, int depth, Bound bound, bool pv);
  void prefetch(Key key) const { __builtin_prefetch(&clusters_[indexOf(key)]); }

 private:
  struct alignas(32) Cluster {
    Entry entries[3];
    uint16_t padding;
  };
  size_t indexOf(Key key) const { return size_t((key >> 32) * uint64_t(count_) >> 32); }

  size_t capacity_;
  size_t count_ = 0;  // how many are in use: the rest was never written
  Cluster* clusters_;
  uint8_t age_ = 0;
};

class Worker;

class Engine {
 public:
  explicit Engine(size_t megabytes = 16);
  ~Engine();

  // `played` holds the keys of the positions already seen in the game, oldest
  // first, so a repetition is known for what it is.
  Result search(const Position& root, const std::vector<Key>& played, const Limits& limits);
  // Ends the running search soon. Callable from any thread; the caller decides
  // when a new search may start, by calling `resume`.
  void stop() { stopped_.store(true, std::memory_order_relaxed); }
  void resume() { stopped_.store(false, std::memory_order_relaxed); }
  // Forgets everything, and gets ready for searches of about this many nodes.
  void clear(uint64_t nodes = ~0ULL);

 private:
  friend class Worker;
  TranspositionTable table_;
  std::unique_ptr<Worker> worker_;
  std::atomic<bool> stopped_{false};
};

constexpr bool isMate(int score) { return score >= MATE_BOUND || score <= -MATE_BOUND; }
// Moves (not plies) to mate: positive when the side to move mates.
constexpr int mateIn(int score) { return score > 0 ? (MATE_SCORE - score + 1) / 2 : -(MATE_SCORE + score) / 2; }
// A search score as people read it: +100 wins half of the games. The search's
// own unit means less as the pieces leave the board (tools/unit.py).
int centipawns(int score, const Position& p);

}  // namespace fry
