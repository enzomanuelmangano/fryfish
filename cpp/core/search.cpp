#include "search.h"

#include <sys/mman.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <new>

namespace fry {

namespace {

constexpr int NO_EVAL = INFINITE_SCORE;
constexpr int DRAW = 0;

// Mate scores count from the root in the search and from the node in the table.
int toTable(int score, int ply) {
  return score >= MATE_BOUND ? score + ply : score <= -MATE_BOUND ? score - ply : score;
}
int fromTable(int score, int ply) {
  return score >= MATE_BOUND ? score - ply : score <= -MATE_BOUND ? score + ply : score;
}

// How many plies a late move is searched less, by depth and move number.
struct Reductions {
  int8_t quiet[64][64];
  int8_t noisy[64][64];
  void fill() {
    for (int d = 1; d < 64; d++)
      for (int n = 1; n < 64; n++) {
        quiet[d][n] = int8_t(0.85 + std::log(d) * std::log(n) / 2.1);
        noisy[d][n] = int8_t(0.1 + std::log(d) * std::log(n) / 3.2);
      }
  }
};
// Filled by the first engine, not when the app is loaded.
Reductions REDUCTIONS;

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

int centipawns(int score, const Position& p) {
  // What wins half of the games with 14, 18, 22, 26 and 30 men on the board.
  // With fewer, most advantages are won or drawn for good: no unit fits them.
  constexpr int WINS_HALF[] = {202, 166, 142, 123, 110};
  const int at = std::clamp(popcount(p.occupied()), 14, 30) - 14;
  const int below = at / 4, above = std::min(below + 1, 4);
  const int unit = WINS_HALF[below] + (WINS_HALF[above] - WINS_HALF[below]) * (at % 4) / 4;
  return score * 100 / unit;
}

// ---------------------------------------------------------------------------
// Transposition table

TranspositionTable::TranspositionTable(size_t megabytes)
    : capacity_(megabytes * 1024 * 1024 / sizeof(Cluster)) {
  // Straight from the system: `free` keeps a block this big for the next one who
  // asks, and the app would stay as heavy as during the game.
  void* memory = mmap(nullptr, capacity_ * sizeof(Cluster), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
  if (memory == MAP_FAILED) throw std::bad_alloc();
  clusters_ = static_cast<Cluster*>(memory);
}

TranspositionTable::~TranspositionTable() { munmap(clusters_, capacity_ * sizeof(Cluster)); }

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
    if (e.key == tag && e.bound() != NONE) {
      hit = true;
      return &e;
    }
    const int staleness = (age_ - (e.ageBound >> 3)) & 31;
    const int worth = e.bound() == NONE ? -1000 : e.depth - 4 * staleness;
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
  if (m || e->key != tag) e->move = m;
  if (bound != EXACT && e->key == tag && (e->ageBound >> 3) == age_ && depth + 4 + 2 * pv <= e->depth) return;
  e->key = tag;
  e->score = int16_t(score);
  e->eval = int16_t(eval);
  e->depth = uint8_t(std::max(depth, 0));
  e->ageBound = uint8_t(age_ << 3 | pv << 2 | bound);
}

// ---------------------------------------------------------------------------
// The search itself

class Worker {
 public:
  Worker(Engine& engine) : engine_(engine), table_(engine.table_) { clear(); }

  void clear() {
    std::memset(static_cast<void*>(&learned_), 0, sizeof learned_);
  }

  void start(const Position& root, const std::vector<Key>& played, const Limits& limits);
  void run();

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

  int aspirate(int depth, int guess);
  void searchOthers(int depth);
  bool isDraw(const Position& p, int ply) const;
  bool hasLegalMove(const Position& p) const;
  bool outOfBudget();
  int evaluate(const Position& p, int raw) const;
  void learnCorrection(const Position& p, int depth, int difference);
  int quietHistory(int ply, const Position& p, Move m) const;
  void learnQuiet(int ply, const Position& p, Move m, int bonus);
  History& captureHistory(const Position& p, Move m) {
    const PieceType taken = m.isEnPassant() ? PAWN : typeOf(p.at(m.to()));
    return learned_.capture[p.at(m.from())][m.to()][taken == NO_TYPE ? PAWN : taken];
  }

  void enter(int ply, const Position& next, Move m, bool null);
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

  MoveList rootMoves_;
  MoveList taken_;  // root moves that already have their line
  Limits limits_;
  std::chrono::steady_clock::time_point started_;
  uint64_t nodes_ = 0;
  uint64_t rootNodes_[64][64];
  int nullMoveFrom_ = 0;
  bool stopped_ = false;
};

// Hands out moves best first, generating them only when they are needed.
class Worker::Picker {
 public:
  Picker(Worker& worker, int ply, Move tableMove, bool noisyOnly)
      : w_(worker), p_(worker.frames_[ply].position), ply_(ply), tableMove_(tableMove), killer_(worker.frames_[ply].killer), noisyOnly_(noisyOnly) {
    stage_ = p_.isPseudoLegal(tableMove) && (!noisyOnly || tableMove.isNoisy() || p_.inCheck()) ? TABLE : GENERATE_NOISY;
  }

  void skipQuiets() { skipQuiets_ = true; }
  bool onLosingCaptures() const { return stage_ == LOSING; }

  Move next() {
    switch (stage_) {
      case TABLE:
        stage_ = GENERATE_NOISY;
        return tableMove_;
      case GENERATE_NOISY:
        p_.generateNoisy(list_);
        for (int i = 0; i < list_.size; i++) {
          const Move m = list_[i];
          const PieceType taken = m.isEnPassant() ? PAWN : typeOf(p_.at(m.to()));
          scores_[i] = 16 * EXCHANGE_VALUE[taken] + (m.isPromotion() ? (m.promotion() == QUEEN ? 16000 : -20000) : 0) + w_.captureHistory(p_, m) / 4;
        }
        stage_ = WINNING;
        [[fallthrough]];
      case WINNING:
        while (at_ < list_.size) {
          const int score = pullBest();
          const Move m = list_[at_++];
          if (m == tableMove_) continue;
          if (!p_.exchangeAtLeast(m, -score / 48)) {
            losing_.add(m);
            continue;
          }
          return m;
        }
        stage_ = KILLER;
        [[fallthrough]];
      case KILLER:
        stage_ = GENERATE_QUIET;
        if (wantsQuiets() && killer_ != tableMove_ && !killer_.isNoisy() && p_.isPseudoLegal(killer_)) return killer_;
        [[fallthrough]];
      case GENERATE_QUIET:
        if (wantsQuiets()) {
          list_.size = at_ = 0;
          p_.generateQuiet(list_);
          for (int i = 0; i < list_.size; i++) scores_[i] = w_.quietHistory(ply_, p_, list_[i]);
        }
        stage_ = QUIET;
        [[fallthrough]];
      case QUIET:
        while (wantsQuiets() && at_ < list_.size) {
          pullBest();
          const Move m = list_[at_++];
          if (m != tableMove_ && m != killer_) return m;
        }
        stage_ = LOSING;
        at_ = 0;
        [[fallthrough]];
      case LOSING:
        if (noisyOnly_ && !p_.inCheck()) return {};
        return at_ < losing_.size ? losing_[at_++] : Move{};
    }
    return {};
  }

 private:
  enum Stage { TABLE, GENERATE_NOISY, WINNING, KILLER, GENERATE_QUIET, QUIET, LOSING };

  bool wantsQuiets() const { return !skipQuiets_ && (!noisyOnly_ || p_.inCheck()); }
  int pullBest() {
    int best = at_;
    for (int i = at_ + 1; i < list_.size; i++)
      if (scores_[i] > scores_[best]) best = i;
    std::swap(scores_[at_], scores_[best]);
    std::swap(list_.moves[at_], list_.moves[best]);
    return scores_[at_];
  }

  Worker& w_;
  const Position& p_;
  const int ply_;
  const Move tableMove_, killer_;
  const bool noisyOnly_;
  bool skipQuiets_ = false;
  Stage stage_;
  MoveList list_, losing_;
  int scores_[256];
  int at_ = 0;
};

void Worker::start(const Position& root, const std::vector<Key>& played, const Limits& limits) {
  limits_ = limits;
  started_ = std::chrono::steady_clock::now();
  nodes_ = 0;
  nullMoveFrom_ = 0;
  stopped_ = false;
  keys_.reserve(played.size() + MAX_PLY + 8);
  keys_ = played;
  keys_.push_back(root.key);
  std::memset(rootNodes_, 0, sizeof rootNodes_);
  for (Frame& f : frames_) {
    f.continuation = &learned_.none;
    f.move = f.excluded = f.killer = Move{};
    f.eval = NO_EVAL;
  }
  frames_[0].position = root;
  accumulators_.reset(root);
  rootMoves_.size = taken_.size = 0;
  root.generateLegal(rootMoves_);
  result = {};
}

void Worker::run() {
  if (!rootMoves_.size) return;
  Move lastBest;
  int steady = 0;

  for (int depth = 1; depth <= std::min(limits_.depth, MAX_PLY - 8); depth++) {
    const int score = aspirate(depth, result.score);
    if (stopped_) break;
    if (limits_.lines > 1 && !result.line.empty()) result.others.insert(result.others.begin(), {result.line, result.score});
    result.score = score;
    result.line.assign(pv_[0], pv_[0] + pvLength_[0]);
    result.depth = depth;
    if (limits_.lines > 1) {
      searchOthers(depth);
      if (stopped_) break;
    }

    const Move best = result.best();
    steady = best == lastBest ? std::min(steady + 1, 8) : 0;
    lastBest = best;
    // A best move that took most of the effort, and has not changed, is settled.
    const double effort = double(rootNodes_[best.from()][best.to()]) / double(std::max<uint64_t>(nodes_, 1));
    const double patience = (1.75 - effort) * (1.2 - 0.05 * steady);
    if (double(nodes_) >= double(limits_.softNodes) * patience) break;
    if (limits_.softMs != INT64_MAX && double(elapsed()) >= double(limits_.softMs) * patience) break;
    if (rootMoves_.size == 1 && depth >= 8) break;
  }
  // Stopped before the first look was over.
  if (result.line.empty()) result.line = {rootMoves_[0]};
  result.nodes = nodes_;
  result.ms = elapsed();
}

// The next best moves, each found by searching again without the better ones.
void Worker::searchOthers(int depth) {
  std::vector<Line> found;
  taken_.size = 0;
  taken_.add(result.best());
  while (int(found.size()) + 1 < limits_.lines && taken_.size < rootMoves_.size) {
    const size_t at = found.size();
    const int score = aspirate(depth, at + 1 < result.others.size() ? result.others[at + 1].score : result.score);
    if (stopped_) break;
    found.push_back({std::vector<Move>(pv_[0], pv_[0] + pvLength_[0]), score});
    taken_.add(pv_[0][0]);
  }
  taken_.size = 0;
  // Cut short: the places not reached keep what the depth before said.
  for (const Line& old : result.others) {  // the best of the depth before is among them
    if (int(found.size()) + 1 >= limits_.lines) break;
    const auto same = [&](const Line& l) { return l.moves[0] == old.moves[0]; };
    if (old.moves[0] != result.best() && std::none_of(found.begin(), found.end(), same)) found.push_back(old);
  }
  std::stable_sort(found.begin(), found.end(), [](const Line& a, const Line& b) { return a.score > b.score; });
  result.others = std::move(found);
  if (!result.others.empty() && result.others[0].score > result.score) {
    std::swap(result.line, result.others[0].moves);
    std::swap(result.score, result.others[0].score);
  }
}

int Worker::aspirate(int depth, int guess) {
  if (depth < 4 || isMate(guess)) return search<PV>(0, depth, -INFINITE_SCORE, INFINITE_SCORE, false);
  int window = 14, reduced = 0;
  int alpha = std::max(guess - window, -INFINITE_SCORE), beta = std::min(guess + window, INFINITE_SCORE);
  while (true) {
    const int score = search<PV>(0, std::max(depth - reduced, 1), alpha, beta, false);
    if (stopped_) return score;
    if (score <= alpha) {
      beta = (alpha + beta) / 2;
      alpha = std::max(score - window, -INFINITE_SCORE);
      reduced = 0;
    } else if (score >= beta) {
      beta = std::min(score + window, INFINITE_SCORE);
      reduced = std::min(reduced + 1, 3);
    } else {
      return score;
    }
    window += window;
    if (window > 800) alpha = -INFINITE_SCORE, beta = INFINITE_SCORE;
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

bool Worker::isDraw(const Position& p, int ply) const {
  if (p.insufficientMaterial()) return true;
  if (p.halfmoves >= 100) return !p.inCheck() || hasLegalMove(p);
  // Inside the search one repetition is enough; of the game's own positions it takes two.
  int seen = 0;
  const int last = int(keys_.size()) - 1;
  for (int back = 4; back <= p.halfmoves && back <= last; back += 2) {
    if (keys_[last - back] != p.key) continue;
    if (back < ply || ++seen == 2) return true;
  }
  return false;
}

void Worker::enter(int ply, const Position& next, Move m, bool null) {
  Frame& f = frames_[ply];
  f.move = m;
  f.continuation = null ? &learned_.none : &learned_.continuation[f.position.at(m.from())][m.to()];
  if (null) accumulators_.pushNull();
  else accumulators_.push(f.position, next, m);
  frames_[ply + 1].position = next;
  keys_.push_back(next.key);
  nodes_++;
}

int Worker::quietHistory(int ply, const Position& p, Move m) const {
  const uint8_t piece = p.at(m.from());
  int h = 2 * learned_.quiet[p.side][m.from()][m.to()];
  for (int back : {1, 2, 4})
    if (ply >= back) h += (*frames_[ply - back].continuation)[piece][m.to()];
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
  const int value = raw * (220 - p.halfmoves) / 220 + correction / 16;
  return std::clamp(blurred(value, p.key, limits_.blur, limits_.seed), -MATE_BOUND + 1, MATE_BOUND - 1);
}

void Worker::learnCorrection(const Position& p, int depth, int difference) {
  const int bonus = std::clamp(difference * depth / 8, -256, 256);
  learned_.pawns[p.side][p.pawnKey % CORRECTION_SIZE].learn(bonus);
  learned_.pieces[p.side][WHITE][p.pieceKeys[WHITE] % CORRECTION_SIZE].learn(bonus);
  learned_.pieces[p.side][BLACK][p.pieceKeys[BLACK] % CORRECTION_SIZE].learn(bonus);
}

template <Worker::NodeType NODE>
int Worker::search(int ply, int depth, int alpha, int beta, bool cutNode) {
  constexpr bool isPv = NODE == PV;
  const bool isRoot = ply == 0;
  pvLength_[ply] = 0;
  if (depth <= 0) return quiesce<NODE>(ply, alpha, beta);
  if (!isRoot && outOfBudget()) return 0;

  Frame& f = frames_[ply];
  const Position& p = f.position;
  const bool inCheck = p.inCheck();
  const Move excluded = f.excluded;

  if (!isRoot) {
    if (isDraw(p, ply)) return DRAW;
    if (ply >= MAX_PLY) return inCheck ? DRAW : evaluate(p, accumulators_.evaluate(p));
    // No line from here can beat a mate already found closer to the root.
    alpha = std::max(alpha, -MATE_SCORE + ply);
    beta = std::min(beta, MATE_SCORE - ply - 1);
    if (alpha >= beta) return alpha;
  }

  // ---- What is already known
  bool hit;
  TranspositionTable::Entry* entry = table_.probe(p.key, hit);
  const TranspositionTable::Entry known = *entry;
  if (excluded) hit = false;
  const Move tableMove = hit ? known.move : Move{};
  const int tableScore = hit ? fromTable(known.score, ply) : 0;
  const bool wasPv = isPv || (hit && known.wasPv());
  if (!isPv && hit && known.depth >= depth && p.halfmoves < 90) {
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
    }
  }
  f.eval = eval;
  int better = eval;  // the glance, improved by a search result when one applies
  if (hit && !inCheck) {
    const auto bound = known.bound();
    if (bound == TranspositionTable::EXACT || (bound == TranspositionTable::LOWER ? tableScore > eval : tableScore < eval)) better = tableScore;
  }
  const bool improving = !inCheck && ((ply >= 2 && frames_[ply - 2].eval != NO_EVAL)   ? eval > frames_[ply - 2].eval
                                      : (ply >= 4 && frames_[ply - 4].eval != NO_EVAL) ? eval > frames_[ply - 4].eval
                                                                                       : true);
  frames_[ply + 1].killer = Move{};

  if (!isPv && !inCheck && !excluded) {
    // So far ahead that a quiet move will do. Not for the first reply: there it
    // would hide a quiet mate for many depths.
    if (depth <= 8 && ply > 1 && !isMate(better) && !isMate(beta) && better - 75 * (depth - improving) >= beta) return (better + beta) / 2;
    // So far behind that only captures can help.
    if (depth <= 3 && better + 220 + 230 * depth < alpha) {
      const int score = quiesce<NON_PV>(ply, alpha, alpha + 1);
      if (score <= alpha || stopped_) return score;
    }
    // Let them move twice: if that still does not hurt, this node is won.
    if (depth >= 3 && better >= beta && eval >= beta - 18 * depth + 120 && p.hasPieces(p.side) && frames_[ply - 1].move && !isMate(beta) && ply >= nullMoveFrom_) {
      const int r = 4 + depth / 4 + std::min((better - beta) / 200, 3);
      enter(ply, p.afterNull(), Move{}, true);
      int score = -search<NON_PV>(ply + 1, depth - r, -beta, -beta + 1, !cutNode);
      leave();
      if (stopped_) return 0;
      if (score >= beta) {
        if (isMate(score)) score = beta;
        if (nullMoveFrom_ || depth < 14) return score;
        // Deep down, make sure it was not zugzwang.
        nullMoveFrom_ = ply + 3 * (depth - r) / 4;
        const int check = search<NON_PV>(ply, depth - r, beta - 1, beta, false);
        nullMoveFrom_ = 0;
        if (check >= beta) return score;
        if (stopped_) return 0;
      }
    }
    // A capture that wins by far at a lower depth wins here too.
    const int probBeta = beta + 190 - 50 * improving;
    if (depth >= 5 && !isMate(beta) && !(hit && known.depth >= depth - 3 && tableScore < probBeta)) {
      Picker picker(*this, ply, tableMove.isNoisy() ? tableMove : Move{}, true);
      while (const Move m = picker.next()) {
        if (!p.exchangeAtLeast(m, probBeta - eval) || !p.isLegal(m)) continue;
        const Position next = p.after(m);
        table_.prefetch(next.key);
        enter(ply, next, m, false);
        int score = -quiesce<NON_PV>(ply + 1, -probBeta, -probBeta + 1);
        if (score >= probBeta) score = -search<NON_PV>(ply + 1, depth - 4, -probBeta, -probBeta + 1, !cutNode);
        leave();
        if (stopped_) return 0;
        if (score >= probBeta) {
          table_.store(entry, p.key, m, toTable(score, ply), raw, depth - 3, TranspositionTable::LOWER, wasPv);
          return isMate(score) ? score : score - (probBeta - beta);
        }
      }
    }
  }

  // Nothing known here: look less deep now, and come back with a move to try first.
  if ((isPv || cutNode) && depth >= 4 && !tableMove && !excluded) depth--;

  // ---- The moves
  Picker picker(*this, ply, tableMove, false);
  MoveList triedQuiets, triedNoisy;
  const int originalAlpha = alpha;
  int best = -INFINITE_SCORE, count = 0;
  Move bestMove;

  while (const Move m = picker.next()) {
    if (m == excluded) continue;
    if (isRoot && std::find(taken_.begin(), taken_.end(), m) != taken_.end()) continue;
    if (!p.isLegal(m)) continue;
    count++;

    const bool noisy = m.isNoisy();
    const int history = noisy ? int(captureHistory(p, m)) : quietHistory(ply, p, m);

    // ---- Moves not worth a search
    if (!isRoot && best > -MATE_BOUND && p.hasPieces(p.side)) {
      const int reduced = std::max(depth - REDUCTIONS.quiet[std::min(depth, 63)][std::min(count, 63)] + history / 12000, 0);
      if (!noisy) {
        if (count >= (4 + depth * depth) / (2 - improving)) picker.skipQuiets();
        if (!inCheck && reduced <= 8 && eval + 110 + 95 * reduced <= alpha && !isMate(alpha)) {
          picker.skipQuiets();
          continue;
        }
        if (depth <= 4 && history < -4200 * depth) continue;
        if (reduced <= 9 && !p.exchangeAtLeast(m, -26 * reduced * reduced)) continue;
      } else if (depth <= 8 && picker.onLosingCaptures() && !p.exchangeAtLeast(m, -95 * depth)) {
        continue;
      }
    }

    // ---- Is this the only good move? Then look further.
    int extension = 0;
    if (!isRoot && depth >= 7 && m == tableMove && !excluded && known.depth >= depth - 3 && known.bound() != TranspositionTable::UPPER && !isMate(tableScore) && ply < 2 * result.depth + 16) {
      const int singleBeta = tableScore - depth * (wasPv && !isPv ? 3 : 2);
      f.excluded = m;
      const int score = search<NON_PV>(ply, (depth - 1) / 2, singleBeta - 1, singleBeta, cutNode);
      f.excluded = Move{};
      if (stopped_) return 0;
      if (score < singleBeta) extension = !isPv && score < singleBeta - 18 ? 2 : 1;
      else if (singleBeta >= beta) return singleBeta;  // several moves are too good
      else if (tableScore >= beta) extension = -2;
      else if (cutNode) extension = -1;
    }

    const Position next = p.after(m);
    table_.prefetch(next.key);
    const uint64_t nodesBefore = nodes_;
    enter(ply, next, m, false);
    const int newDepth = depth - 1 + extension;
    int score = 0;

    if (depth >= 2 && count > 1 + isRoot && !(isPv && noisy && count < 4)) {
      // ---- Late moves are probably worse: check that cheaply first
      int r = (noisy ? REDUCTIONS.noisy : REDUCTIONS.quiet)[std::min(depth, 63)][std::min(count, 63)];
      r += !isPv;
      r += cutNode * 2;
      r += !improving;
      r -= wasPv * (1 + isPv);
      r -= next.inCheck();
      r -= m == f.killer;
      r += tableMove.isNoisy() && !noisy;
      r -= history / (noisy ? 7000 : 9500);
      const int lower = std::clamp(newDepth - r, 1, std::max(newDepth, 1));
      score = -search<NON_PV>(ply + 1, lower, -alpha - 1, -alpha, true);
      if (score > alpha && lower < newDepth) {
        const int deeper = newDepth + (score > best + 45 + 2 * newDepth) - (score < best + 8);
        if (deeper > lower) score = -search<NON_PV>(ply + 1, deeper, -alpha - 1, -alpha, !cutNode);
        if (!noisy) learnQuiet(ply, p, m, score <= alpha ? -120 * newDepth : score >= beta ? 120 * newDepth : 0);
      }
    } else if (!isPv || count > 1) {
      score = -search<NON_PV>(ply + 1, newDepth, -alpha - 1, -alpha, !cutNode);
    }
    if (isPv && (count == 1 || score > alpha)) score = -search<PV>(ply + 1, newDepth, -beta, -alpha, false);
    leave();
    if (stopped_) return 0;
    if (isRoot) rootNodes_[m.from()][m.to()] += nodes_ - nodesBefore;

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

  if (!count) return excluded ? alpha : inCheck ? -MATE_SCORE + ply : DRAW;

  // Without its best moves the root says nothing about the position.
  if (isRoot && taken_.size) return best;

  // ---- Learn from it
  if (best >= beta) {
    const int bonus = std::min(170 * depth - 60, 1700) + (eval != NO_EVAL && eval <= originalAlpha) * 80;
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
    if (!inCheck && !bestMove.isNoisy() && !isMate(best) && !(bound == TranspositionTable::LOWER && best <= eval) && !(bound == TranspositionTable::UPPER && best >= eval))
      learnCorrection(p, depth, best - eval);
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
  if (!isPv && hit) {
    const auto bound = known.bound();
    if (bound == TranspositionTable::EXACT || (bound == TranspositionTable::LOWER && tableScore >= beta) ||
        (bound == TranspositionTable::UPPER && tableScore <= alpha))
      return tableScore;
  }

  int raw = NO_EVAL, best = -INFINITE_SCORE, futility = -INFINITE_SCORE;
  if (!inCheck) {
    raw = hit && known.eval != NO_EVAL ? known.eval : accumulators_.evaluate(p);
    best = evaluate(p, raw);
    if (hit) {
      const auto bound = known.bound();
      if (bound == TranspositionTable::EXACT || (bound == TranspositionTable::LOWER ? tableScore > best : tableScore < best)) best = tableScore;
    }
    if (best >= beta) {
      if (!hit) table_.store(entry, p.key, Move{}, toTable(best, ply), raw, 0, TranspositionTable::LOWER, false);
      return best;
    }
    alpha = std::max(alpha, best);
    futility = best + 170;
  }

  frames_[ply + 1].killer = Move{};
  Picker picker(*this, ply, hit ? known.move : Move{}, true);
  Move bestMove;
  int count = 0;
  while (const Move m = picker.next()) {
    if (!p.isLegal(m)) continue;
    count++;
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
        if (!p.exchangeAtLeast(m, -30)) continue;
      }
    }
    const Position next = p.after(m);
    table_.prefetch(next.key);
    enter(ply, next, m, false);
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

Engine::Engine(size_t megabytes) : table_(megabytes), worker_(std::make_unique<Worker>(*this)) {
  attacks::init();
  static std::once_flag once;
  std::call_once(once, [] { REDUCTIONS.fill(); });
}
Engine::~Engine() = default;

void Engine::clear(uint64_t nodes) {
  table_.clear(nodes);
  worker_->clear();
}

Result Engine::search(const Position& root, const std::vector<Key>& played, const Limits& limits) {
  if (table_.isEmpty()) table_.clear(~0ULL);
  table_.nextSearch();
  worker_->start(root, played, limits);
  worker_->run();
  return std::move(worker_->result);
}

}  // namespace fry
