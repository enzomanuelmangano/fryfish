#include "search.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <optional>
#include <utility>

#include "order.h"
#include "pages.h"

namespace fry {

namespace {

#ifdef FRYFISH_TUNE
#define NUMBER(name, value, low, high, step) int name = value;
#else
#define NUMBER(name, value, low, high, step) constexpr int name = value;
#endif
#include "numbers.h"
#undef NUMBER

constexpr int NO_EVAL = INFINITE_SCORE;
constexpr int DRAW = 0;
// How long a line has to be, in half moves, and what can be spent on the ones
// that are not: see `Engine::finish`.
constexpr size_t LINE_LENGTH = 14;
constexpr uint64_t FINISH_NODES = 16000;
// How far from the last depth's a score can be told, in centipawns: see `Worker::weigh`.
constexpr int NEAR_LAST = 25;

// Mate scores count from the root in the search and from the node in the table.
int toTable(int score, int ply) {
  return score >= MATE_BOUND ? score + ply : score <= -MATE_BOUND ? score - ply : score;
}
int fromTable(int score, int ply) {
  return score >= MATE_BOUND ? score - ply : score <= -MATE_BOUND ? score + ply : score;
}
// The table does not know the fifty-move count: a mate found with more room before
// it can come too late here.
bool comesInTime(int kept, int halfmoves) { return !isMate(kept) || MATE_SCORE - std::abs(kept) <= 100 - halfmoves; }

// How much less a late move is searched, by depth and move number, in 1024ths of a
// half move.
struct Reductions {
  int16_t quiet[64][64];
  int16_t noisy[64][64];
  void fill() {
    for (int d = 1; d < 64; d++)
      for (int n = 1; n < 64; n++) {
        quiet[d][n] = int16_t(QUIET_REDUCTION + QUIET_REDUCTION_GROWTH * std::log(d) * std::log(n));
        noisy[d][n] = int16_t(NOISY_REDUCTION + NOISY_REDUCTION_GROWTH * std::log(d) * std::log(n));
      }
  }
  // The table first, then the place in it: g++ (GCC bug 120471) reads the place in
  // `(a ? b : c)[std::min(d, 63)]` before it is written.
  int of(bool isNoisy, int depth, int count) const {
    const auto& table = isNoisy ? noisy : quiet;
    return table[std::min(depth, 63)][std::min(count, 63)];
  }
};
// Filled by the first engine, not when the app is loaded.
Reductions REDUCTIONS;

// What a score is worth, from -1000 to 1000: 50 centipawns matter in a level game
// and not in a won one. Whole numbers only, so every device agrees.
int worth(int score) { return 1000 * score / (400 + std::abs(score)); }

// A counter that learns: it moves towards ±LIMIT and never passes it.
template <int LIMIT>
struct Learned {
  int16_t value = 0;
  void learn(int bonus) {
    bonus = std::clamp(bonus, -LIMIT, LIMIT);
    value = int16_t(value + bonus - value * std::abs(bonus) / LIMIT);
  }
  operator int() const { return value; }
};

using History = Learned<16384>;
using Correction = Learned<1024>;
using PieceTo = History[12][64];

constexpr int CORRECTION_SIZE = 16384;

}  // namespace

int blurred(int score, Key key, int blur, uint64_t seed) {
  if (!blur) return score;
  uint64_t x = (key ^ seed) + 0x9E3779B97F4A7C15ULL;
  x = (x ^ x >> 30) * 0xBF58476D1CE4E5B9ULL;
  x = (x ^ x >> 27) * 0x94D049BB133111EBULL;
  x ^= x >> 31;
  // Four bytes added up are close to a bell curve, 148 wide.
  const int luck = int8_t(x) + int8_t(x >> 8) + int8_t(x >> 16) + int8_t(x >> 24);
  return score + blur * luck / 148 * 400 / (400 + std::abs(score));
}

// Held against a much stronger judge, the scores were shy when a side is better, by the
// same amount at every budget. With few men a small advantage came to nothing, and a clear
// one was worth more than it said. This is what was missing at a few of them, with a
// straight line in between. From 8 men to 14 the one fades into the other: a scale that
// changed all at once made the best capture look like a mistake.
int shown(int score, int men) {
  struct Point { int size, missing; };
  constexpr Point MANY[] = {{0, 0}, {75, 14}, {150, 37}, {300, 58}, {600, 30}, {1100, 0}, {INFINITE_SCORE, 0}};
  constexpr Point FEW[] = {{0, 0}, {60, -55}, {120, -90}, {200, 130}, {300, 150}, {450, 75}, {700, 85}, {1100, 140}, {2000, 0}, {INFINITE_SCORE, 0}};
  if (isMate(score)) return score;
  const int size = std::abs(score), many = std::clamp(men - 8, 0, 6);
  const auto missing = [size](const Point* next) {
    while (size >= next->size) next++;
    const Point& last = next[-1];
    return last.missing + (next->missing - last.missing) * (size - last.size) / (next->size - last.size);
  };
  const int all = (missing(FEW + 1) * (6 - many) + missing(MANY + 1) * many) / 6;
  return score < 0 ? score - all : score + all;
}

// ---------------------------------------------------------------------------
// Transposition table

TranspositionTable::TranspositionTable(size_t megabytes)
    : capacity_(megabytes * 1024 * 1024 / sizeof(Cluster)), clusters_(static_cast<Cluster*>(takePages(capacity_ * sizeof(Cluster)))) {}

TranspositionTable::~TranspositionTable() { givePages(clusters_, capacity_ * sizeof(Cluster)); }

void TranspositionTable::clear(uint64_t nodes) {
  count_ = size_t(std::clamp<uint64_t>(nodes, std::min<size_t>(1024, capacity_), capacity_));
  std::memset(static_cast<void*>(clusters_), 0, count_ * sizeof(Cluster));
  age_ = 0;
}

TranspositionTable::Entry* TranspositionTable::probe(Key key, bool& hit) {
  Cluster& c = clusters_[indexOf(key)];
  const uint16_t tag = uint16_t(key);
  Entry* worst = c.entries;
  int worstWorth = 1 << 20;
  for (Entry& e : c.entries) {
    if (e.key == tag && e.ageBound) {
      hit = true;
      return &e;
    }
    const int staleness = (age_ - (e.ageBound >> 3)) & 31;
    const int worth = !e.ageBound ? -1000 : e.bound() == NONE ? -500 : e.depth - 4 * staleness;
    if (worth < worstWorth) {
      worstWorth = worth;
      worst = &e;
    }
  }
  hit = false;
  return worst;
}

void TranspositionTable::store(Entry* e, Key key, Move m, int score, int eval, int depth, Bound bound, bool pv) {
  const uint16_t tag = uint16_t(key);
  const bool samePosition = e->key == tag;
  // No move is not news: the one it had stays.
  const Move move = samePosition && !m ? e->move : m;
  // This question already looked at the position, clearly deeper: only a true score is better.
  const bool deeper = samePosition && e->ageBound >> 3 == age_ && e->depth >= depth + (pv ? 6 : 4);
  if (deeper && bound != EXACT) e->move = move;
  else *e = {tag, move, int16_t(score), int16_t(eval), uint8_t(std::max(depth, 0)), uint8_t(age_ << 3 | pv << 2 | bound)};
}

// ---------------------------------------------------------------------------
// The search itself

class Worker : public InPages {
 public:
  Worker(Engine& engine) : engine_(engine), table_(engine.table_), accumulators_(openNetwork()) { clear(); }

  void clear() {
    std::memset(static_cast<void*>(&learned_), 0, sizeof learned_);
  }

  void start(const Position& root, const std::vector<Key>& played, const Limits& limits);
  void run();
  // Whether the game is over, `ply` half moves into a line.
  bool isOver(int ply) const { return roots_.empty() || isDraw(frames_[0].position, ply); }

  Result result;

 private:
  struct Frame {
    Position position;
    PieceTo* continuation;  // what tends to follow the move that led here
    Move move;              // the move being tried from here
    Move excluded;
    Move killer;
    int eval;
  };

  enum NodeType { PV, NON_PV };
  class Picker;

  template <NodeType NODE>
  int search(int ply, int depth, int alpha, int beta, bool cutNode);
  template <NodeType NODE>
  int quiesce(int ply, int alpha, int beta);
  bool holdsWithoutPassing(int ply, int depth, int beta);

  struct RootMove;
  bool searchRoot(int depth);
  bool lookAt(RootMove& root, int depth, int floor);
  bool isDraw(const Position& p, int ply) const;
  bool hasLegalMove(const Position& p) const;
  bool matesQuietly(const Position& p) const;
  bool outOfBudget();
  bool isSettled(int depth, int steady, uint64_t spent);
  void weigh();
  int evaluate(const Position& p, int raw) const;
  void learnCorrection(const Position& p, int depth, int difference);
  // How good the moves of a piece have been, by square, after the move made this many half moves ago.
  const History* followsUp(int ply, int back, uint8_t piece) const { return (ply >= back ? *frames_[ply - back].continuation : learned_.none)[piece]; }
  int quietHistory(int ply, const Position& p, Move m) const;
  void learnQuiet(int ply, const Position& p, Move m, int bonus);
  History& captureHistory(const Position& p, Move m) {
    const PieceType taken = m.isEnPassant() ? PAWN : typeOf(p.at(m.to()));
    return learned_.capture[p.at(m.from())][m.to()][taken == NO_TYPE ? PAWN : taken];
  }

  const Position& enter(int ply, Move m);
#ifdef FRYFISH_RECORD
  void record(int ply, int depth, int beta, Move tableMove);
#endif
  void leave() {
    accumulators_.pop();
    keys_.pop_back();
  }
  int64_t elapsed() const {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started_).count();
  }

  Engine& engine_;
  TranspositionTable& table_;
  Accumulators accumulators_;
  Frame frames_[MAX_PLY + 8];
  Move pv_[MAX_PLY + 8][MAX_PLY + 8];
  int pvLength_[MAX_PLY + 8];
  std::vector<Key> keys_;  // the game, then the line being searched

  struct {
    History quiet[2][64][64];
    PieceTo continuation[12][64];
    PieceTo none;
    History capture[12][64][6];
    Correction pawns[2][CORRECTION_SIZE];
    Correction pieces[2][2][CORRECTION_SIZE];
  } learned_;

  // A move from the position asked about. The first `Limits::lines` of the list
  // are the best ones, each with a line and a score of its own.
  struct RootMove {
    Move move;
    int score = -INFINITE_SCORE;
    uint64_t nodes = 0;  // what the last depth spent on it
    std::vector<Move> line;
  };
  std::vector<RootMove> roots_;
  std::vector<int> worths_[2];  // of the lines, one depth ago and two
  std::vector<int> weighed_;    // the score each line is given in the answer, in 64ths of a centipawn
  int rootRaw_ = NO_EVAL;  // the network's opinion of the position asked about
  Limits limits_;
  std::chrono::steady_clock::time_point started_;
  uint64_t nodes_ = 0;
  int nullMoveFrom_ = 0;
  bool stopped_ = false;
};

// Hands out moves best first, generating them only when they are needed: the one the
// table remembers, the captures that win something, then all the others in one list,
// by how likely they look to be the good one.
class Worker::Picker {
 public:
  Picker(Worker& worker, int ply, Move tableMove, bool noisyOnly)
      : w_(worker), p_(worker.frames_[ply].position), ply_(ply), tableMove_(tableMove), killer_(worker.frames_[ply].killer), noisyOnly_(noisyOnly) {
    stage_ = p_.isPseudoLegal(tableMove) && (!noisyOnly || tableMove.isNoisy() || p_.inCheck()) ? TABLE : GENERATE_NOISY;
  }

  // No more quiet moves, but the ones that give check.
  void skipQuiets() {
    if (skipQuiets_) return;
    skipQuiets_ = true;
    if (stage_ != REST) return;
    int kept = at_;
    for (int i = at_; i < list_.size; i++)
      if (list_[i].isNoisy() || givesCheck(list_[i])) {
        list_.moves[kept] = list_[i];
        put(kept++, scores_[i] >> 8);
      }
    list_.size = kept;
  }
  // The captures handed out now win nothing, or lose something.
  bool onTheRest() const { return stage_ == REST; }
  // What a glance at the board tells of them, and of the quiet ones.
  bool givesCheck(Move m) const { return glance_ && glance_->givesCheck(typeOf(p_.at(m.from())), m); }
  Bitboard theirPinned() const { return glance_ ? glance_->pinned : 0; }

  Move next() {
    switch (stage_) {
      case TABLE:
        stage_ = GENERATE_NOISY;
        return tableMove_;
      case GENERATE_NOISY:
        p_.generateNoisy(list_);
        for (int i = 0; i < list_.size; i++) {
          const Move m = list_[i];
          put(i, 16 * EXCHANGE_VALUE[takenBy(m)] + (m.isPromotion() ? (m.promotion() == QUEEN ? 16000 : -20000) : 0) + w_.captureHistory(p_, m) / 4);
        }
        stage_ = WINNING;
        [[fallthrough]];
      case WINNING:
        while (at_ < list_.size) {
          const int score = pullBest();
          const Move m = list_[at_++];
          if (m == tableMove_) continue;
          // Among captures only, a fair exchange is worth a look too.
          if (p_.exchangeAtLeast(m, noisyOnly_ ? -score / 48 : 1)) return m;
          others_.add(m);
        }
        if (noisyOnly_ && !p_.inCheck()) return {};
        orderTheRest();
        stage_ = REST;
        [[fallthrough]];
      case REST:
        while (at_ < list_.size) {
          pullBest();
          const Move m = list_[at_++];
          if (m != tableMove_) return m;
        }
    }
    return {};
  }

 private:
  enum Stage { TABLE, GENERATE_NOISY, WINNING, REST };

  PieceType takenBy(Move m) const { return m.isEnPassant() ? PAWN : typeOf(p_.at(m.to())); }

  void orderTheRest() {
    list_.size = at_ = 0;
    if (!skipQuiets_) p_.generateQuiet(list_);
    const int quiets = list_.size;
    for (Move m : others_) list_.add(m);
    if (!list_.size) return;
    const Glance& glance = glance_.emplace(p_);
    for (int i = 0; i < quiets;) switch (typeOf(p_.at(list_[i].from()))) {
        case PAWN: i = rate<PAWN>(i, quiets, glance); break;
        case KNIGHT: i = rate<KNIGHT>(i, quiets, glance); break;
        case BISHOP: i = rate<BISHOP>(i, quiets, glance); break;
        case ROOK: i = rate<ROOK>(i, quiets, glance); break;
        case QUEEN: i = rate<QUEEN>(i, quiets, glance); break;
        default: i = rate<KING>(i, quiets, glance); break;
      }
    for (int i = quiets; i < list_.size; i++) put(i, rateCapture(list_[i], glance));
  }

  // The quiet moves of the piece that makes the one at `i`: they come one after the
  // other. Where the next piece starts.
  template <PieceType T>
  int rate(int i, int end, const Glance& glance) {
    using namespace promise;
    const Color us = p_.side;
    const int flip = us == WHITE ? 0 : 56;
    const Square from = list_[i].from();
    const auto reach = [&](Square s, Bitboard occupied) { return T == PAWN ? attacks::PAWN_ATTACKS[us][s] : attacks::of(T, s, occupied); };
    const Bitboard before = reach(from, glance.all), without = glance.all ^ bit(from), held = glance.held(T);
    const Bitboard dearer = glance.dearer[T] & ~before, needy = glance.needy & ~bit(from);
    const int leaves = LEAVES[T][glance.danger(T, from, glance.once)] + FROM[T][from ^ flip] + (before & glance.zone ? NEAR_KING_BEFORE[T] : 0);
    const History* const quiet = w_.learned_.quiet[us][from];
    const History* const one = w_.followsUp(ply_, 1, makePiece(us, T));
    const History* const two = w_.followsUp(ply_, 2, makePiece(us, T));
    const History* const four = w_.followsUp(ply_, 4, makePiece(us, T));
    do {
      const Move m = list_[i];
      const Square to = m.to();
      const int enters = glance.danger(T, to, held);
      const Bitboard after = reach(to, without);
      int score = leaves + ENTERS[T][enters] + TO[T][to ^ flip];
      score += glance.checks[T] >> to & 1 ? CHECKS[T][enters] : 0;
      score += after & dearer ? HITS_DEARER[T] : 0;
      score += after & glance.loose ? HITS_LOOSE[T] : 0;
      score += after & needy ? GUARDS[T] : 0;
      score += after & glance.zone ? NEAR_KING[T] : 0;
      score += (OF_QUIET * quiet[to] + OF_ONE_BACK * one[to] + OF_TWO_BACK * two[to] + OF_FOUR_BACK * four[to]) >> 6;
      score += m == killer_ ? KILLER : 0;
      if constexpr (T == PAWN) score += m.isPromotion() ? UNDERPROMOTES : 0;
      if constexpr (T == KING) score += m.isCastle() ? CASTLES : 0;
      put(i, score);
    } while (++i < end && list_[i].from() == from);
    return i;
  }

  // A capture that wins nothing at once.
  int rateCapture(Move m, const Glance& glance) {
    using namespace promise;
    const PieceType t = typeOf(p_.at(m.from()));
    int score = LEAVES[t][glance.danger(t, m.from(), glance.once)] + TAKES[t][takenBy(m)];
    if (glance.checks[t] >> m.to() & 1) score += CHECKS[t][glance.danger(t, m.to(), m.isCapture() ? glance.twice : glance.held(t))];
    if (!p_.exchangeAtLeast(m, 0, glance.pinned)) score += LOSES[t];
    return score + (OF_CAPTURE * w_.captureHistory(p_, m) >> 6);
  }

  // A score and where it is, in one number: keeping the highest finds both.
  void put(int i, int score) { scores_[i] = score * 256 + 255 - i; }
  int pullBest() {
    int best = scores_[at_];
    for (int i = at_ + 1; i < list_.size; i++) best = std::max(best, scores_[i]);
    const int from = 255 - (best & 255);
    std::swap(list_.moves[at_], list_.moves[from]);
    put(from, scores_[at_] >> 8);
    return best >> 8;
  }

  Worker& w_;
  const Position& p_;
  const int ply_;
  const Move tableMove_, killer_;
  const bool noisyOnly_;
  bool skipQuiets_ = false;
  Stage stage_;
  MoveList list_, others_;
  int scores_[256];
  std::optional<Glance> glance_;
  int at_ = 0;
};

FRYFISH_SMALL void Worker::start(const Position& root, const std::vector<Key>& played, const Limits& limits) {
  limits_ = limits;
  started_ = std::chrono::steady_clock::now();
  nodes_ = 0;
  nullMoveFrom_ = 0;
  stopped_ = false;
  keys_.reserve(played.size() + MAX_PLY + 8);
  keys_ = played;
  keys_.push_back(root.key);
  for (Frame& f : frames_) {
    f.continuation = &learned_.none;
    f.move = f.excluded = f.killer = Move{};
    f.eval = NO_EVAL;
  }
  frames_[0].position = root;
  accumulators_.reset(root);
  MoveList legal;
  root.generateLegal(legal);
  roots_.clear();
  for (auto& w : worths_) w.clear();
  weighed_.clear();
  for (Move m : legal)
    if (limits.among.empty() || std::find(limits.among.begin(), limits.among.end(), m) != limits.among.end()) roots_.push_back({m, -INFINITE_SCORE, 0, {}});
  result = {};
}

FRYFISH_SMALL void Worker::run() {
  if (roots_.empty()) return;
  const size_t lines = std::min(size_t(std::max(limits_.lines, 1)), roots_.size());
  rootRaw_ = frames_[0].position.inCheck() ? NO_EVAL : accumulators_.evaluate(frames_[0].position);
  Move lastBest;
  int steady = 0;

  for (int depth = 1; depth <= std::min(limits_.depth, MAX_PLY - 8); depth++) {
    const uint64_t before = nodes_;
    if (searchRoot(depth) && limits_.explain) weigh();
    if (stopped_) break;
    result.depth = depth;

    const RootMove& best = roots_[0];
    if (limits_.mate && isMate(best.score) && MATE_SCORE - std::abs(best.score) <= limits_.mate) break;
    steady = best.move == lastBest ? steady + 1 : 0;
    lastBest = best.move;
    if (limits_.explain && isSettled(depth, steady, nodes_ - before)) break;
    // A best move that took most of the effort, and has not changed, is settled.
    const double effort = double(best.nodes) / double(std::max<uint64_t>(nodes_ - before, 1));
    const double patience = (1.75 - effort) * (1.2 - 0.05 * std::min(steady, 8));
    if (double(nodes_) >= double(limits_.softNodes) * patience) break;
    if (limits_.softMs != INT64_MAX && double(elapsed()) >= double(limits_.softMs) * patience) break;
    // Nothing to choose: a player saves the time. Someone who asked what the
    // position is worth still wants the answer.
    const bool playing = limits_.softNodes != ~0ULL || limits_.softMs != INT64_MAX;
    if (playing && roots_.size() == 1 && depth >= 8) break;
  }
  // Stopped before the first look was over: any legal move.
  if (roots_[0].line.empty()) roots_[0].line = {roots_[0].move}, roots_[0].score = 0;
  const auto score = [&](size_t i) { return weighed_.empty() ? roots_[i].score : (weighed_[i] + 32) >> 6; };
  result.line = roots_[0].line;
  result.score = score(0);
  for (size_t i = 1; i < lines; i++)
    if (!roots_[i].line.empty()) result.others.push_back({roots_[i].line, score(i)});
  result.nodes = nodes_;
  result.ms = elapsed();
}

// Whether the rest of the budget would only say the same again. The longer the
// best move has stood, the calmer the scores, the clearer the choice and the more
// decided the game, the smaller the part of the budget that is enough. The
// numbers come from thousands of positions followed to the end of the budget.
FRYFISH_SMALL bool Worker::isSettled(int depth, int steady, uint64_t spent) {
  const RootMove& best = roots_[0];
  const size_t lines = std::min(size_t(std::max(limits_.lines, 1)), roots_.size());
  int swing = 0;
  std::vector<int> now;
  for (size_t i = 0; i < lines; i++) {
    now.push_back(worth(roots_[i].score));
    for (const auto& before : worths_)
      if (i < before.size()) swing = std::max(swing, std::abs(now[i] - before[i]));
  }
  worths_[1] = std::exchange(worths_[0], std::move(now));
  // A mate can still turn out to be shorter.
  if (isMate(best.score) && depth < MATE_SCORE - std::abs(best.score) + 10) return false;
  int percent = 120 - 6 * std::min(steady, 10) + std::min(swing, 100) / 3 - std::max(std::abs(worths_[0][0]) - 650, 0) / 6;
  percent -= lines > 1 ? std::min(worths_[0][0] - worths_[0][1], 300) / 5 : int(35 * best.nodes / std::max<uint64_t>(spent, 1));
  return depth > 3 && nodes_ >= limits_.hardNodes / 100 * uint64_t(std::clamp(percent, 20, 85));
}

// The last depth decides the moves, but not alone what they are worth: one says a
// little too much, the next too little, and what a move costs is a difference
// between two answers, where such errors add up. The score of a line goes a
// quarter of the way towards what each new depth says, and is never far from the
// last one: what was found late is told. A mate is not an opinion.
FRYFISH_SMALL void Worker::weigh() {
  weighed_.resize(std::min(size_t(std::max(limits_.lines, 1)), roots_.size()), 64 * INFINITE_SCORE);
  for (size_t i = 0; i < weighed_.size(); i++) {
    const int score = 64 * roots_[i].score, before = weighed_[i];
    weighed_[i] = isMate(roots_[i].score) || isMate(before / 64) ? score : std::clamp(before + (score - before) / 4, score - 64 * NEAR_LAST, score + 64 * NEAR_LAST);
    if (i) weighed_[i] = std::min(weighed_[i], weighed_[i - 1]);
  }
}

// One depth, for all the lines asked for together. A move has a line when it is
// better than `floor`, which starts a little under the last line of the depth
// before; a move that is not only has to be shown worse. When fewer moves pass
// than the lines asked for, the floor goes down and the others are seen again.
// Whether every line is of this depth, even when it was stopped after that.
FRYFISH_SMALL bool Worker::searchRoot(int depth) {
  const Position& p = frames_[0].position;
  const size_t lines = std::min(size_t(std::max(limits_.lines, 1)), roots_.size());
  const std::vector<RootMove> before(roots_.begin(), roots_.begin() + long(lines));
  frames_[0].eval = rootRaw_ == NO_EVAL ? NO_EVAL : evaluate(p, rootRaw_);

  // The ones with a line first, then the order any position would try them in.
  size_t sorted = lines;
  Picker picker(*this, 0, Move{}, false);
  while (const Move m = picker.next())
    for (size_t i = sorted; i < roots_.size(); i++)
      if (roots_[i].move == m) {
        std::swap(roots_[sorted++], roots_[i]);
        break;
      }

  int window = WINDOW;
  int floor = depth < 4 || isMate(roots_[lines - 1].score) ? -INFINITE_SCORE : roots_[lines - 1].score - window;
  size_t found = 0;  // the moves with a line at this depth, at the front and in order
  while (true) {
    int reach = -INFINITE_SCORE;  // no refused move is better than this
    for (size_t i = found; i < roots_.size(); i++) {
      RootMove& root = roots_[i];
      const Move m = root.move;
      const uint64_t nodesBefore = nodes_;
      const Position& next = enter(0, m);
      frames_[1].killer = Move{};
      const int bar = found < lines ? floor : roots_[lines - 1].score, full = depth - 1;
      bool passed = i < lines;
      if (!passed) {
        const bool noisy = m.isNoisy();
        const int count = int(i - lines) + 2;
        int lower = full;
        if (depth >= 2 && count > 2 && !(noisy && count < 4)) {
          const int history = noisy ? int(captureHistory(p, m)) : quietHistory(0, p, m);
          const int r = REDUCTIONS.of(noisy, depth, count) - 2 * SPARE_LINE - SPARE_CHECK * next.inCheck() + REDUCE_AFTER_CAPTURE * (roots_[0].move.isNoisy() && !noisy) - history * 1024 / (noisy ? NOISY_HISTORY_PLY : QUIET_HISTORY_PLY);
          lower = std::clamp(full - (r >> 10), 1, std::max(full, 1));
        }
        int score = bar == -INFINITE_SCORE ? INFINITE_SCORE : -search<NON_PV>(1, lower, -bar - 1, -bar, true);
        if (!stopped_ && score > bar && lower < full) {
          const int deeper = full + (score > bar + LOOK_DEEPER + 8 * full / 5) - (score < bar + 6);
          if (deeper > lower) score = -search<NON_PV>(1, deeper, -bar - 1, -bar, true);
        }
        passed = !stopped_ && score > bar;
        if (!passed) root.score = score;
      }
      if (passed) passed = lookAt(root, depth, bar);
      leave();
      if (stopped_) {
        // The lines not seen again at this depth cannot be compared with the others.
        if (found < lines) std::copy(before.begin(), before.end(), roots_.begin());
        return found == lines;
      }
      root.nodes = nodes_ - nodesBefore;
      if (!passed) {
        reach = std::max(reach, root.score);
        continue;
      }
      const auto place = std::upper_bound(roots_.begin(), roots_.begin() + long(found), root, [](const RootMove& a, const RootMove& b) { return a.score > b.score; });
      std::rotate(place, roots_.begin() + long(i), roots_.begin() + long(i) + 1);
      found = std::min(found + 1, lines);
      if (i >= lines) {
        const int bonus = std::min(LEARN * depth - LEARN_LESS, LEARN_MOST);
        m.isNoisy() ? captureHistory(p, m).learn(bonus) : learnQuiet(0, p, m, bonus);
      }
    }
    if (found == lines) break;
    window += window;
    floor = window > 800 ? -INFINITE_SCORE : std::min(floor, reach) - window / 2;
  }
  // The best of a few moves does not say what the position is worth.
  if (limits_.among.empty() && frames_[0].eval != NO_EVAL && !roots_[0].move.isNoisy() && !isMate(roots_[0].score)) learnCorrection(p, depth, roots_[0].score - frames_[0].eval);
  return true;
}

// The exact score of a root move, already made on the board, and its line; or
// false when it is not above `floor`. It looks near the last score first: a
// narrow window is quick, and is widened on the side where it was wrong.
FRYFISH_SMALL bool Worker::lookAt(RootMove& root, int depth, int floor) {
  const int guess = std::max(root.score, floor);
  int window = WINDOW, reduced = 0, alpha = floor, beta = INFINITE_SCORE;
  if (depth >= 4 && guess != -INFINITE_SCORE && !isMate(guess)) alpha = std::max(guess - window, floor), beta = guess + window;
  while (true) {
    const int score = -search<PV>(1, std::max(depth - 1 - reduced, 0), -beta, -alpha, false);
    if (stopped_) return false;
    if (score <= alpha) {
      if (alpha == floor) return root.score = score, false;
      beta = (alpha + beta) / 2;
      alpha = std::max(score - window, floor);
      reduced = 0;
    } else if (score >= beta) {
      beta = std::min(score + window, INFINITE_SCORE);
      reduced = std::min(reduced + 1, 3);
    } else {
      root.score = score;
      root.line.assign(1, root.move);
      root.line.insert(root.line.end(), pv_[1], pv_[1] + pvLength_[1]);
      return true;
    }
    window += window;
    if (window > 800) alpha = floor, beta = INFINITE_SCORE;
  }
}

bool Worker::outOfBudget() {
  if (stopped_) return true;
  // The first look is always finished: without it there is no move to play.
  if (nodes_ >= limits_.hardNodes && result.depth) return stopped_ = true;
  if ((nodes_ & 1023) == 0) {
    if (engine_.stopped_.load(std::memory_order_relaxed)) return stopped_ = true;
    if (limits_.hardMs != INT64_MAX && elapsed() >= limits_.hardMs) return stopped_ = true;
  }
  return false;
}

bool Worker::hasLegalMove(const Position& p) const {
  MoveList list;
  p.generateLegal(list);
  return list.size;
}

bool Worker::matesQuietly(const Position& p) const {
  const Glance glance(p);
  MoveList quiets;
  p.generateQuiet(quiets);
  for (const Move m : quiets)
    if (!m.isCastle() && glance.givesCheck(typeOf(p.at(m.from())), m) && p.isLegal(m) && !hasLegalMove(p.after(m))) return true;
  return false;
}

bool Worker::isDraw(const Position& p, int ply) const {
  if (p.insufficientMaterial()) return true;
  if (p.halfmoves >= 100) return !p.inCheck() || hasLegalMove(p);
  // Inside the search one repetition is enough; of the game's own positions it takes two.
  const int last = int(keys_.size()) - 1, oldest = std::max(last - p.halfmoves, 0);
  bool inTheGame = false;
  for (int at = last - 4; at >= oldest; at -= 2)
    if (keys_[at] == p.key) {
      if (inTheGame || at > last - ply) return true;
      inTheGame = true;
    }
  return false;
}

// The position after a move, or after none: then it is their turn again.
const Position& Worker::enter(int ply, Move m) {
  Frame& f = frames_[ply];
  Position& next = frames_[ply + 1].position;
  next = f.position;
  m ? next.play(m) : next.pass();
  table_.prefetch(next.key);
  f.move = m;
  f.continuation = m ? &learned_.continuation[f.position.at(m.from())][m.to()] : &learned_.none;
  if (m) accumulators_.push(f.position, next, m);
  else accumulators_.pushNull();
  keys_.push_back(next.key);
  nodes_++;
  return next;
}

int Worker::quietHistory(int ply, const Position& p, Move m) const {
  const uint8_t piece = p.at(m.from());
  int h = 2 * learned_.quiet[p.side][m.from()][m.to()];
  for (int back : {1, 2, 4}) h += followsUp(ply, back, piece)[m.to()];
  return h;
}

void Worker::learnQuiet(int ply, const Position& p, Move m, int bonus) {
  const uint8_t piece = p.at(m.from());
  learned_.quiet[p.side][m.from()][m.to()].learn(bonus);
  for (int back : {1, 2, 4})
    if (ply >= back && frames_[ply - back].continuation != &learned_.none) (*frames_[ply - back].continuation)[piece][m.to()].learn(bonus);
}

// The network's opinion, corrected by how wrong it has been with these pawns
// and these pieces, and fading as the fifty-move rule approaches.
int Worker::evaluate(const Position& p, int raw) const {
  const int correction = learned_.pawns[p.side][p.pawnKey % CORRECTION_SIZE] + learned_.pieces[p.side][WHITE][p.pieceKeys[WHITE] % CORRECTION_SIZE] +
                         learned_.pieces[p.side][BLACK][p.pieceKeys[BLACK] % CORRECTION_SIZE];
  const int value = raw * (220 - p.halfmoves) / 220 + correction / CORRECTION_PART;
  return std::clamp(blurred(value, p.key, limits_.blur, limits_.seed), -MATE_BOUND + 1, MATE_BOUND - 1);
}

void Worker::learnCorrection(const Position& p, int depth, int difference) {
  const int bonus = std::clamp(difference * depth / CORRECTION_DELAY, -256, 256);
  learned_.pawns[p.side][p.pawnKey % CORRECTION_SIZE].learn(bonus);
  learned_.pieces[p.side][WHITE][p.pieceKeys[WHITE] % CORRECTION_SIZE].learn(bonus);
  learned_.pieces[p.side][BLACK][p.pieceKeys[BLACK] % CORRECTION_SIZE].learn(bonus);
}

// Whoever would rather not move, in zugzwang, gains by passing: is the position as good
// when for most of the way nobody passes? Inside such a look it is not asked again.
bool Worker::holdsWithoutPassing(int ply, int depth, int beta) {
  if (nullMoveFrom_) return true;
  nullMoveFrom_ = ply + depth * 3 / 4;
  const int score = search<NON_PV>(ply, depth, beta - 1, beta, false);
  nullMoveFrom_ = 0;
  return score >= beta;
}

template <Worker::NodeType NODE>
int Worker::search(int ply, int depth, int alpha, int beta, bool cutNode) {
  constexpr bool isPv = NODE == PV;
  pvLength_[ply] = 0;
  if (depth <= 0) return quiesce<NODE>(ply, alpha, beta);
  if (outOfBudget()) return 0;

  Frame& f = frames_[ply];
  const Position& p = f.position;
  const bool inCheck = p.inCheck();
  const Move excluded = f.excluded;

  if (isDraw(p, ply)) return DRAW;
  if (ply >= MAX_PLY) return inCheck ? DRAW : evaluate(p, accumulators_.evaluate(p));
  // No line from here can beat a mate already found closer to the root.
  alpha = std::max(alpha, -MATE_SCORE + ply);
  beta = std::min(beta, MATE_SCORE - ply - 1);
  if (alpha >= beta) return alpha;

  // ---- What is already known
  bool hit;
  TranspositionTable::Entry* entry = table_.probe(p.key, hit);
  const TranspositionTable::Entry known = *entry;
  if (excluded) hit = false;
  const Move tableMove = hit ? known.move : Move{};
  const int tableScore = hit ? fromTable(known.score, ply) : 0;
  const bool wasPv = isPv || (hit && known.wasPv());
  if (!isPv && hit && known.depth >= depth && p.halfmoves < 90 && comesInTime(known.score, p.halfmoves)) {
    const auto bound = known.bound();
    if (bound == TranspositionTable::EXACT || (bound == TranspositionTable::LOWER && tableScore >= beta) ||
        (bound == TranspositionTable::UPPER && tableScore <= alpha))
      return tableScore;
  }

  // ---- What the position looks like at a glance
  int raw = NO_EVAL, eval = NO_EVAL;
  if (!inCheck) {
    if (excluded) {
      raw = eval = f.eval;
    } else {
      raw = hit && known.eval != NO_EVAL ? known.eval : accumulators_.evaluate(p);
      eval = evaluate(p, raw);
      // Many of these positions end right here, and come back: keep what the
      // network said.
      if (!hit) table_.store(entry, p.key, Move{}, 0, raw, 0, TranspositionTable::NONE, false);
    }
  }
  f.eval = eval;
  int better = eval;  // the glance, improved by a search result when one applies
  if (hit && !inCheck && known.bound() & (tableScore > eval ? TranspositionTable::LOWER : TranspositionTable::UPPER)) better = tableScore;
  // Better than at the last turn of this side that was not a check, one or two turns ago.
  int lastTurn = -INFINITE_SCORE;
  for (int back = 4; back; back -= 2)
    if (ply >= back && frames_[ply - back].eval != NO_EVAL) lastTurn = frames_[ply - back].eval;
  const bool improving = !inCheck && eval > lastTurn;
  frames_[ply + 1].killer = Move{};

  if (!isPv && !inCheck && !excluded) {
    // So far ahead that a quiet move will do. Not for the first reply: there it
    // would hide a quiet mate for many depths.
    if (depth <= AHEAD_DEPTH && ply > 1 && !isMate(better) && !isMate(beta) && better - AHEAD * (depth - improving) >= beta) return (better + beta) / 2;
    // So far behind that only captures can help, or, at our own second move, a quiet
    // mate: it would stay hidden for many depths.
    if (depth <= 3 && better + BEHIND + BEHIND_GROWTH * depth < alpha && !(ply == 2 && matesQuietly(p))) {
      const int score = quiesce<NON_PV>(ply, alpha, alpha + 1);
      if (score <= alpha || stopped_) return score;
    }
    // Let them move twice: if that still does not hurt, this node is won.
    if (depth >= 3 && better >= beta && eval >= beta + TWICE - TWICE_GROWTH * depth && p.hasPieces(p.side) && frames_[ply - 1].move && !isMate(beta) && ply >= nullMoveFrom_) {
      const int r = (TWICE_LESS + TWICE_LESS_GROWTH * depth) / 100 + std::min((better - beta) / TWICE_AHEAD, 3);
      enter(ply, Move{});
      const int score = -search<NON_PV>(ply + 1, depth - r, -beta, -beta + 1, !cutNode);
      leave();
      const bool won = !stopped_ && score >= beta && (depth < TWICE_CHECKED || holdsWithoutPassing(ply, depth - r, beta));
      if (stopped_) return 0;
      if (won) return isMate(score) ? beta : score;
    }
    // A capture that wins by far at a lower depth wins here too.
    // Not when a look as deep as this one has already said that it is worth less.
    const int extra = CAPTURE_WINS - CAPTURE_WINS_IMPROVING * improving, far = beta + extra, reply = depth - 4;
    const bool saidLess = hit && tableScore < far && known.depth > reply;
    if (reply > 0 && !isMate(beta) && !saidLess) {
      Picker captures(*this, ply, tableMove.isNoisy() ? tableMove : Move{}, true);
      while (const Move m = captures.next()) {
        if (!p.exchangeAtLeast(m, far - eval) || !p.isLegal(m)) continue;
        enter(ply, m);
        // First what a glance costs, then what a search does: most fall at the first.
        int theirs = quiesce<NON_PV>(ply + 1, -far, 1 - far);
        if (theirs <= -far) theirs = search<NON_PV>(ply + 1, reply, -far, 1 - far, !cutNode);
        leave();
        if (stopped_) return 0;
        if (theirs > -far) continue;
        table_.store(entry, p.key, m, toTable(-theirs, ply), raw, reply + 1, TranspositionTable::LOWER, wasPv);
        return isMate(theirs) ? -theirs : -theirs - extra;
      }
    }
  }

  // Nothing known here: look less deep now, and come back with a move to try first.
  if ((isPv || cutNode) && depth >= 4 && !tableMove && !excluded) depth--;

#ifdef FRYFISH_RECORD
  if (!isPv && !excluded) record(ply, depth, beta, tableMove);
#endif

  // ---- The moves
  Picker picker(*this, ply, tableMove, false);
  MoveList triedQuiets, triedNoisy;
  const int originalAlpha = alpha;
  int best = -INFINITE_SCORE, count = 0;
  Move bestMove;

  while (const Move m = picker.next()) {
    if (m == excluded) continue;
    if (!p.isLegal(m)) continue;
    count++;
    table_.prefetch(p.keyAfter(m));

    const bool noisy = m.isNoisy();
    const int history = noisy ? int(captureHistory(p, m)) : quietHistory(ply, p, m);

    // ---- Moves not worth a search
    if (best > -MATE_BOUND && p.hasPieces(p.side)) {
      const int reduced = std::max(depth - (REDUCTIONS.of(false, depth, count) >> 10) + history / HISTORY_DEPTH, 0);
      if (!noisy) {
        // A check is never one of many: a sacrifice that mates begins with one.
        const bool checks = picker.givesCheck(m);
        if (count >= (LATE + LATE_GROWTH * depth * depth) / 100 / (2 - improving)) picker.skipQuiets();
        if (!inCheck && reduced <= 8 && eval + QUIET_HOPE + QUIET_HOPE_GROWTH * reduced <= alpha && !isMate(alpha)) {
          picker.skipQuiets();
          if (!checks) continue;
        }
        if (!checks && depth <= 4 && history < -BAD_HISTORY * depth) continue;
        if (reduced <= 9 && !p.exchangeAtLeast(m, -QUIET_LOSS * reduced * reduced, picker.theirPinned())) continue;
      } else if (depth <= 8 && picker.onTheRest() && !p.exchangeAtLeast(m, -NOISY_LOSS * depth, picker.theirPinned())) {
        continue;
      }
    }

    // ---- Is this the only good move? Then look further.
    int extension = 0;
    if (depth >= 5 && m == tableMove && !excluded && known.depth >= depth - 3 && known.bound() != TranspositionTable::UPPER && !isMate(tableScore) && ply < 2 * result.depth + 16) {
      // How near to it the others come, seen half as deep.
      const int near = tableScore - depth * (wasPv && !isPv ? ONLY_MOVE_ON_LINE : ONLY_MOVE) / 5;
      f.excluded = m;
      const int others = search<NON_PV>(ply, (depth - 1) / 2, near - 1, near, cutNode);
      f.excluded = Move{};
      if (stopped_) return 0;
      const int behind = near - others;
      if (behind <= 0 && near >= beta) return near;  // several moves are too good
      if (behind > 0) extension = 1 + (!isPv && behind > ONLY_MOVE_TWICE);
      else extension = tableScore >= beta ? -2 : -int(cutNode);  // one of many: a little less for it
    }

    const bool checks = enter(ply, m).inCheck();
    const int newDepth = depth - 1 + extension;
    int score = 0;

    if (depth >= 2 && count > 1 && !(isPv && noisy && count < 4)) {
      // ---- Late moves are probably worse: check that cheaply first
      int r = REDUCTIONS.of(noisy, depth, count);
      r += REDUCE_OFF_LINE * !isPv;
      r += REDUCE_CUT * cutNode;
      r += REDUCE_WORSENING * !improving;
      r += REDUCE_AFTER_CAPTURE * (tableMove.isNoisy() && !noisy);
      r -= SPARE_LINE * wasPv * (1 + isPv);
      r -= SPARE_CHECK * checks;
      r -= SPARE_KILLER * (m == f.killer);
      r -= history * 1024 / (noisy ? NOISY_HISTORY_PLY : QUIET_HISTORY_PLY);
      const int lower = std::clamp(newDepth - (r >> 10), 1, std::max(newDepth, 1));
      score = -search<NON_PV>(ply + 1, lower, -alpha - 1, -alpha, true);
      if (score > alpha && lower < newDepth) {
        const int deeper = newDepth + (score > best + LOOK_DEEPER + 8 * newDepth / 5) - (score < best + 6);
        if (deeper > lower) score = -search<NON_PV>(ply + 1, deeper, -alpha - 1, -alpha, !cutNode);
        if (!noisy) learnQuiet(ply, p, m, score <= alpha ? -120 * newDepth : score >= beta ? 120 * newDepth : 0);
      }
    } else if (!isPv || count > 1) {
      score = -search<NON_PV>(ply + 1, newDepth, -alpha - 1, -alpha, !cutNode);
    }
    if (isPv && (count == 1 || score > alpha)) score = -search<PV>(ply + 1, newDepth, -beta, -alpha, false);
    leave();
    if (stopped_) return 0;

    if (score > best) {
      best = score;
      if (score > alpha) {
        alpha = score;
        bestMove = m;
        if (isPv) {
          pv_[ply][0] = m;
          std::copy_n(pv_[ply + 1], pvLength_[ply + 1], pv_[ply] + 1);
          pvLength_[ply] = pvLength_[ply + 1] + 1;
        }
        if (alpha >= beta) break;
      }
    }
    if (m != bestMove) (noisy ? triedNoisy : triedQuiets).add(m);
  }

  if (!count && excluded) return alpha;  // the move left out is the only one
  if (!count) return inCheck ? ply - MATE_SCORE : DRAW;

  // ---- Learn from it
  if (best >= beta) {
    const int bonus = std::min(LEARN * depth - LEARN_LESS, LEARN_MOST) + (eval != NO_EVAL && eval <= originalAlpha) * 80;
    if (!bestMove.isNoisy()) {
      f.killer = bestMove;
      if (depth > 2 || triedQuiets.size > 1) learnQuiet(ply, p, bestMove, bonus);
      for (Move m : triedQuiets) learnQuiet(ply, p, m, -bonus);
    } else {
      captureHistory(p, bestMove).learn(bonus);
    }
    for (Move m : triedNoisy) captureHistory(p, m).learn(-bonus);
  }

  if (!excluded) {
    const auto bound = best >= beta ? TranspositionTable::LOWER : best > originalAlpha ? TranspositionTable::EXACT : TranspositionTable::UPPER;
    // "At least this" says that the network was wrong only when it said less, "at most" when it said more.
    const int wrong = best - eval;
    const bool says = bound == TranspositionTable::EXACT || (bound == TranspositionTable::LOWER ? wrong > 0 : wrong < 0);
    if (says && !inCheck && !bestMove.isNoisy() && !isMate(best)) learnCorrection(p, depth, wrong);
    table_.store(entry, p.key, bestMove, toTable(best, ply), raw, depth, bound, wasPv);
  }
  return best;
}

// Only captures (or every way out of a check), until the position is quiet
// enough for the network to judge.
template <Worker::NodeType NODE>
int Worker::quiesce(int ply, int alpha, int beta) {
  constexpr bool isPv = NODE == PV;
  pvLength_[ply] = 0;
  if (outOfBudget()) return 0;

  Frame& f = frames_[ply];
  const Position& p = f.position;
  const bool inCheck = p.inCheck();
  if (ply > 0 && isDraw(p, ply)) return DRAW;
  if (ply >= MAX_PLY) return inCheck ? DRAW : evaluate(p, accumulators_.evaluate(p));

  bool hit;
  TranspositionTable::Entry* entry = table_.probe(p.key, hit);
  const TranspositionTable::Entry known = *entry;
  const int tableScore = hit ? fromTable(known.score, ply) : 0;
  const bool wasPv = isPv || (hit && known.wasPv());
  const bool useful = hit && comesInTime(known.score, p.halfmoves);
  if (!isPv && useful) {
    const auto bound = known.bound();
    if (bound == TranspositionTable::EXACT || (bound == TranspositionTable::LOWER && tableScore >= beta) ||
        (bound == TranspositionTable::UPPER && tableScore <= alpha))
      return tableScore;
  }

  int raw = NO_EVAL, best = -INFINITE_SCORE, futility = -INFINITE_SCORE;
  if (!inCheck) {
    raw = hit && known.eval != NO_EVAL ? known.eval : accumulators_.evaluate(p);
    best = evaluate(p, raw);
    if (useful && known.bound() & (tableScore > best ? TranspositionTable::LOWER : TranspositionTable::UPPER)) best = tableScore;
    if (best >= beta) {
      if (!hit) table_.store(entry, p.key, Move{}, toTable(best, ply), raw, 0, TranspositionTable::LOWER, false);
      return best;
    }
    alpha = std::max(alpha, best);
    futility = best + CAPTURE_HOPE;
  }

  frames_[ply + 1].killer = Move{};
  Picker picker(*this, ply, hit ? known.move : Move{}, true);
  Move bestMove;
  int count = 0;
  while (const Move m = picker.next()) {
    if (!p.isLegal(m)) continue;
    count++;
    table_.prefetch(p.keyAfter(m));
    if (best > -MATE_BOUND) {
      if (inCheck && !m.isNoisy()) {
        picker.skipQuiets();  // one quiet way out is enough to know it is not mate
        if (count > 1) continue;
      }
      if (!inCheck) {
        if (futility <= alpha && !p.exchangeAtLeast(m, 1)) {
          best = std::max(best, futility);
          continue;
        }
        if (!p.exchangeAtLeast(m, -CAPTURE_LOSS)) continue;
      }
    }
    enter(ply, m);
    const int score = -quiesce<NODE>(ply + 1, -beta, -alpha);
    leave();
    if (stopped_) return 0;
    if (score > best) {
      best = score;
      if (score > alpha) {
        alpha = score;
        bestMove = m;
        if (isPv) {
          pv_[ply][0] = m;
          std::copy_n(pv_[ply + 1], pvLength_[ply + 1], pv_[ply] + 1);
          pvLength_[ply] = pvLength_[ply + 1] + 1;
        }
        if (alpha >= beta) break;
      }
    }
  }
  if (inCheck && !count) return -MATE_SCORE + ply;

  table_.store(entry, p.key, bestMove, toTable(best, ply), raw, 0, best >= beta ? TranspositionTable::LOWER : TranspositionTable::UPPER, wasPv);
  return best;
}

// ---------------------------------------------------------------------------

FRYFISH_SMALL Engine::Engine(size_t megabytes) : table_(megabytes), worker_(std::make_unique<Worker>(*this)) {
  attacks::init();
  static std::once_flag once;
  std::call_once(once, [] { REDUCTIONS.fill(); });
}
Engine::~Engine() = default;

#ifdef FRYFISH_TUNE
std::vector<Number> numbers() {
  return {
#define NUMBER(name, value, low, high, step) {#name, &name, low, high, step},
#include "numbers.h"
#undef NUMBER
  };
}
void numbersChanged() { REDUCTIONS.fill(); }
#endif

void Engine::clear(uint64_t nodes) {
  table_.clear(nodes);
  worker_->clear();
}

FRYFISH_SMALL Result Engine::search(const Position& root, const std::vector<Key>& played, const Limits& limits) {
  if (table_.isEmpty()) table_.clear(~0ULL);
  table_.nextSearch();
  Limits main = limits, rest = limits;
  if (limits.explain) {
    rest.lines = 1;
    rest.explain = false;
    rest.among.clear();
    rest.hardNodes = std::min(limits.hardNodes / 32, FINISH_NODES);
    if (limits.hardNodes != ~0ULL) main.hardNodes -= rest.hardNodes;
    if (limits.hardMs != INT64_MAX) main.hardMs -= limits.hardMs / 32;
  }
  worker_->start(root, played, main);
  worker_->run();
  Result result = std::move(worker_->result);
  if (!limits.explain || result.line.empty()) return result;

  size_t waiting = 1 + result.others.size();
  const auto complete = [&](std::vector<Move>& line, int score) {
    Limits part = rest;
    part.hardNodes = rest.hardNodes / waiting--;  // the same for each, and what is not needed goes to the next
    const uint64_t before = result.nodes;
    finish(line, score, root, played, part, result);
    rest.hardNodes -= std::min(rest.hardNodes, result.nodes - before);
  };
  complete(result.line, result.score);
  for (Line& line : result.others) complete(line.moves, line.score);
  return result;
}

// A line can stop before it says how the position ends: a mate, because nothing
// on the way was in doubt, or any other after a shallow search. What is missing
// is looked for from its last position. A mate goes on to the end.
FRYFISH_SMALL void Engine::finish(std::vector<Move>& line, int score, Position p, std::vector<Key> keys, Limits& left, Result& result) {
  const bool mates = isMate(score);
  const size_t length = mates ? size_t(MATE_SCORE - std::abs(score)) : LINE_LENGTH;
  const int64_t time = left.hardMs;
  const auto follow = [&](const std::vector<Move>& moves) {
    for (Move m : moves) keys.push_back(p.key), p = p.after(m);
  };
  follow(line);
  while (line.size() < length && left.hardNodes && !stopped_.load(std::memory_order_relaxed)) {
    const int missing = int(length - line.size());
    Limits limits = left;
    if (time != INT64_MAX && (limits.hardMs = time - result.ms) <= 0) break;
    limits.mate = mates ? missing : 0;
    worker_->start(p, keys, limits);
    if (worker_->isOver(int(line.size()))) break;
    worker_->run();
    const Result& next = worker_->result;
    result.nodes += next.nodes;
    result.ms += next.ms;
    left.hardNodes -= std::min(left.hardNodes, next.nodes);
    if (mates && MATE_SCORE - std::abs(next.score) > missing) break;
    follow(next.line);
    line.insert(line.end(), next.line.begin(), next.line.end());
  }
}

}  // namespace fry

// What the order of the moves is learnt from: only in the build that learns it.
#ifdef FRYFISH_RECORD
#include "../tools/record.h"
#endif
