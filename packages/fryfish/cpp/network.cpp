#include "network.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <optional>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace fry {

namespace {

bool isMirrored(const Position& p, Color view) { return fileOf(p.king(view)) >= 4; }

// Where a point of view's king is at home, twice, plus one if its board is
// mirrored: in the corner, in the middle, a step up, further out.
int homeOf(const Position& p, Color view) {
  const bool mirrored = isMirrored(p, view);
  const Square k = p.king(view) ^ (view == BLACK ? 56 : 0) ^ (mirrored ? 7 : 0);
  const int home = k < 8 ? k / 2 : k < 16 ? 2 : 3;
  return 2 * home + mirrored;
}

// Where each piece's 64 rows start, for each point of view: ours first.
constexpr std::array<std::array<uint16_t, 12>, 2> makeFirstRows() {
  std::array<std::array<uint16_t, 12>, 2> first{};
  for (int view = 0; view < 2; view++)
    for (int piece = 0; piece < 12; piece++) first[view][piece] = uint16_t(((piece / 6 != view) * 6 + piece % 6) * 64);
  return first;
}
constexpr auto FIRST_ROWS = makeFirstRows();

// What turns a square of the board into one of the view's.
int flipOf(Color view, bool mirrored) { return (view == BLACK ? 56 : 0) ^ (mirrored ? 7 : 0); }

// out = in + rows added - rows removed, a block at a time: the block stays in the
// registers however many rows there are.
template <int ADDED = 0, int REMOVED = 0>
inline void combine(int16_t* out, const int16_t* in, const int16_t* const* added, const int16_t* const* removed, int addedCount = ADDED, int removedCount = REMOVED) {
#if defined(__ARM_NEON)
  constexpr int BLOCK = 8;
  for (int i = 0; i < HIDDEN; i += 8 * BLOCK) {
    int16x8_t v[BLOCK];
    for (int k = 0; k < BLOCK; k++) v[k] = vld1q_s16(in + i + 8 * k);
    for (int n = 0; n < addedCount; n++)
      for (int k = 0; k < BLOCK; k++) v[k] = vaddq_s16(v[k], vld1q_s16(added[n] + i + 8 * k));
    for (int n = 0; n < removedCount; n++)
      for (int k = 0; k < BLOCK; k++) v[k] = vsubq_s16(v[k], vld1q_s16(removed[n] + i + 8 * k));
    for (int k = 0; k < BLOCK; k++) vst1q_s16(out + i + 8 * k, v[k]);
  }
#else
  constexpr int BLOCK = 64;
  for (int i = 0; i < HIDDEN; i += BLOCK) {
    int16_t v[BLOCK];
    for (int k = 0; k < BLOCK; k++) v[k] = in[i + k];
    for (int n = 0; n < addedCount; n++)
      for (int k = 0; k < BLOCK; k++) v[k] = int16_t(v[k] + added[n][i + k]);
    for (int n = 0; n < removedCount; n++)
      for (int k = 0; k < BLOCK; k++) v[k] = int16_t(v[k] - removed[n][i + k]);
    for (int k = 0; k < BLOCK; k++) out[i + k] = v[k];
  }
#endif
}

// Sum of clamp(v, 0, QA)^2 * w. The square fits 16 bits, so the weight can use
// all of its own. The products go into 32 sums, 16 in each, that fit 32 bits as
// long as no weight is over 8 (a test looks); those are added up in 64.
int64_t activate(const int16_t* values, const int16_t* weights) {
  static_assert(Network::QA * Network::QA <= INT16_MAX && HIDDEN / 32 * (8LL * Network::QB) * (Network::QA * Network::QA) <= INT32_MAX);
#if defined(__ARM_NEON)
  const int16x8_t zero = vdupq_n_s16(0), one = vdupq_n_s16(Network::QA);
  int32x4_t sums[8];
  for (int32x4_t& s : sums) s = vdupq_n_s32(0);
  const auto add = [&](int k, const int16_t* v16, const int16_t* w16) {
    const int16x8_t v = vminq_s16(vmaxq_s16(vld1q_s16(v16), zero), one);
    const int16x8_t square = vmulq_s16(v, v), w = vld1q_s16(w16);
    sums[k] = vmlal_s16(sums[k], vget_low_s16(square), vget_low_s16(w));
    sums[k + 1] = vmlal_s16(sums[k + 1], vget_high_s16(square), vget_high_s16(w));
  };
  for (int i = 0; i < HIDDEN; i += 32)
    for (int k = 0; k < 4; k++) add(2 * k, values + i + 8 * k, weights + i + 8 * k);
  int64x2_t total = vpaddlq_s32(sums[0]);
  for (int k = 1; k < 8; k++) total = vpadalq_s32(total, sums[k]);
  return vgetq_lane_s64(total, 0) + vgetq_lane_s64(total, 1);
#else
  int32_t sums[32] = {};
  for (int i = 0; i < HIDDEN; i += 32)
    for (int k = 0; k < 32; k++) {
      const int v = values[i + k] < 0 ? 0 : values[i + k] > Network::QA ? Network::QA : values[i + k];
      sums[k] += v * v * weights[i + k];
    }
  int64_t total = 0;
  for (int32_t sum : sums) total += sum;
  return total;
#endif
}

// Reads the numbers back. They come in groups: how many of a number's low bits
// are written as they are (15: the whole group is zero), then each number as
// the rest in unary and those bits. Signs are folded in: 0, -1, 1, -2, 2...
class Unpacker {
 public:
  void read(int16_t* out, int count) {
    const int low = int(bits(4));
    if (low == 15) return std::memset(out, 0, size_t(count) * sizeof *out), void();
    for (int i = 0; i < count; i++) {
      const uint32_t high = zeros(), folded = high << low | bits(low);
      out[i] = int16_t(folded & 1 ? -int(folded >> 1) - 1 : int(folded >> 1));
    }
  }

 private:
  uint32_t bits(int count) {
    if (ready_ < count) more();
    ready_ -= count;
    return uint32_t(window_ >> ready_) & ((1u << count) - 1);
  }
  // How many zeros come before the next one, which is read too.
  uint32_t zeros() {
    uint32_t count = 0;
    for (;; count += uint32_t(ready_), ready_ = 0, more()) {
      const uint64_t left = window_ & ((uint64_t(1) << ready_) - 1);
      if (!left) continue;
      const int after = 63 - __builtin_clzll(left);
      count += uint32_t(ready_ - 1 - after);
      ready_ = after;
      return count;
    }
  }
  void more() { window_ = window_ << 32 | *next_++, ready_ += 32; }
  const uint32_t* next_ = PACKED_NETWORK;
  uint64_t window_ = 0;
  int ready_ = 0;  // bits of the window not read yet
};

// Against a king alone the network says the same wherever he stands: games end before
// that, and with few positions to look at nobody would find the mate. The way is known:
// he goes to the edge, or to a corner of the bishop's colour when a knight helps it, and
// our king comes near. Two things are known never to win, and the network does not know
// them: two knights, and pawns on an edge file whose corner he stands by, with no bishop
// that reaches it. Nothing when what is left does not decide by itself.
constexpr int WON = 2000, TO_THE_EDGE = 60, KING_AWAY = 20;

FRYFISH_SMALL std::optional<int> againstKing(const Position& p, Color strong) {
  const Bitboard light = p.types[BISHOP] & LIGHT_SQUARES, dark = p.types[BISHOP] & ~LIGHT_SQUARES;
  const bool anywhere = p.types[QUEEN] || p.types[ROOK] || (light && dark);
  if (!anywhere && !(p.types[BISHOP] && p.types[KNIGHT])) {
    const Bitboard pawns = p.types[PAWN];
    if (!pawns) return popcount(p.types[KNIGHT]) == 2 ? std::optional(0) : std::nullopt;
    const int file = fileOf(lsb(pawns));
    if (p.types[KNIGHT] || (file != 0 && file != 7) || (pawns & ~(FILE_A << file))) return std::nullopt;
    const Square corner = file + (strong == WHITE ? 56 : 0), his = p.king(~strong);
    const bool reached = (LIGHT_SQUARES & bit(corner)) ? light : dark;
    return !reached && std::max(std::abs(file - fileOf(his)), std::abs(rankOf(corner) - rankOf(his))) <= 1 ? std::optional(0) : std::nullopt;
  }
  if (p.side != strong) {
    MoveList replies;
    p.generateLegal(replies);
    if (!replies.size) return 0;
    // What he takes is lost: what is left says the rest, and if only pawns can win it, the network.
    std::optional<int> left;
    for (Move m : replies) {
      if (!m.isCapture()) continue;
      const Position after = p.after(m);
      const auto worth = againstKing(after, strong);
      if (!worth && after.types[PAWN]) return std::nullopt;
      left = std::min(left.value_or(INT_MAX), worth.value_or(0));
    }
    if (left) return left;
  }
  const Square his = p.king(~strong), ours = p.king(strong);
  const int file = fileOf(his), rank = rankOf(his);
  const int out = anywhere ? std::max(3 - file, file - 4) + std::max(3 - rank, rank - 4) : light ? std::abs(file - rank) : std::abs(7 - file - rank);
  int worth = WON + TO_THE_EDGE * out - KING_AWAY * (std::abs(file - fileOf(ours)) + std::abs(rank - rankOf(ours)));
  for (PieceType t : {PAWN, KNIGHT, BISHOP, ROOK, QUEEN}) worth += EXCHANGE_VALUE[t] * popcount(p.types[t]);
  return worth;
}

std::mutex opening;
std::shared_ptr<const Network> chosen;
std::weak_ptr<const Network> opened;

}  // namespace

std::shared_ptr<const Network> openNetwork() {
  std::lock_guard lock(opening);
  if (chosen) return chosen;
  if (auto shared = opened.lock()) return shared;
  const std::shared_ptr<Network> network(new Network);
  Unpacker packed;
  for (auto& row : network->features) packed.read(row, HIDDEN);
  packed.read(network->bias, HIDDEN);
  for (auto& row : network->output) packed.read(row, 2 * HIDDEN);
  packed.read(network->outputBias, OUTPUT_BUCKETS);
  opened = network;
  return network;
}

void useNetwork(std::shared_ptr<const Network> other) {
  std::lock_guard lock(opening);
  chosen = std::move(other);
}

Change Change::of(const Position& before, Move m) {
  Change c;
  const Color us = before.side;
  const uint8_t piece = before.at(m.from());
  const auto add = [&c](uint8_t p, Square s) { c.added[c.addedCount++] = {p, uint8_t(s)}; };
  const auto remove = [&c](uint8_t p, Square s) { c.removed[c.removedCount++] = {p, uint8_t(s)}; };

  remove(piece, m.from());
  add(m.isPromotion() ? makePiece(us, m.promotion()) : piece, m.to());
  if (m.isEnPassant()) remove(makePiece(~us, PAWN), m.to() + (us == WHITE ? -8 : 8));
  else if (m.isCapture()) remove(before.at(m.to()), m.to());
  else if (m.isCastle()) {
    const bool isShort = m.kind() == Move::SHORT;
    remove(makePiece(us, ROOK), isShort ? m.from() + 3 : m.from() - 4);
    add(makePiece(us, ROOK), isShort ? m.from() + 1 : m.from() - 1);
  }
  return c;
}

void Accumulators::reset(const Position& root) {
  for (auto& view : cache_)
    for (Cached& c : view) {
      std::memcpy(c.values, network_->bias, sizeof c.values);
      std::memset(c.pieces, 0, sizeof c.pieces);
    }
  top_ = 0;
  refresh(root, WHITE);
  refresh(root, BLACK);
}

void Accumulators::push(const Position& before, const Position& after, Move m) {
  Entry& e = entries_[++top_];
  e.change = Change::of(before, m);
  const bool kingMoved = typeOf(before.at(m.from())) == KING;
  for (Color view : {WHITE, BLACK}) {
    e.ready[view] = false;
    e.kingChanged[view] = kingMoved && view == before.side && homeOf(before, view) != homeOf(after, view);
  }
}

void Accumulators::pushNull() {
  Entry& e = entries_[++top_];
  e.change = {};
  for (Color view : {WHITE, BLACK}) e.ready[view] = e.kingChanged[view] = false;
}

void Accumulators::refresh(const Position& p, Color view) {
  const int home = homeOf(p, view), flip = flipOf(view, home & 1);
  Cached& c = cache_[view][home];
  const int16_t *added[32], *removed[32];
  int addedCount = 0, removedCount = 0;
  for (int piece = 0; piece < 12; piece++) {
    const Bitboard now = p.pieces(colorOf(piece), typeOf(piece));
    const int16_t(*rows)[HIDDEN] = network_->features + home / 2 * 768 + FIRST_ROWS[view][size_t(piece)];
    Bitboard on = now & ~c.pieces[piece], off = c.pieces[piece] & ~now;
    c.pieces[piece] = now;
    while (on) added[addedCount++] = rows[popLsb(on) ^ flip];
    while (off) removed[removedCount++] = rows[popLsb(off) ^ flip];
  }
  Entry& e = entries_[top_];
  combine(c.values, c.values, added, removed, addedCount, removedCount);
  std::memcpy(e.values[view], c.values, sizeof c.values);
  e.ready[view] = true;
}

void Accumulators::update(const Position& p, Color view) {
  int from = top_;
  while (!entries_[from].ready[view]) {
    if (entries_[from].kingChanged[view]) return refresh(p, view);
    from--;
  }
  if (from == top_) return;
  const int home = homeOf(p, view), flip = flipOf(view, home & 1);
  const auto row = [&](Change::Item item) { return network_->features[home / 2 * 768 + FIRST_ROWS[view][item.piece] + (item.square ^ flip)]; };
  for (int i = from + 1; i <= top_; i++) {
    Entry& e = entries_[i];
    const Change& c = e.change;
    int16_t* now = e.values[view];
    const int16_t* before = entries_[i - 1].values[view];
    e.ready[view] = true;
    if (!c.addedCount) {
      std::memcpy(now, before, sizeof e.values[view]);
      continue;
    }
    const int16_t* added[2] = {row(c.added[0]), nullptr};
    const int16_t* removed[2] = {row(c.removed[0]), nullptr};
    if (c.removedCount == 1) {
      combine<1, 1>(now, before, added, removed);
      continue;
    }
    removed[1] = row(c.removed[1]);
    if (c.addedCount == 1) {
      combine<1, 2>(now, before, added, removed);
    } else {
      added[1] = row(c.added[1]);
      combine<2, 2>(now, before, added, removed);
    }
  }
}

int Accumulators::evaluate(const Position& p) {
  for (Color strong : {WHITE, BLACK})
    if (!(p.colors[~strong] & ~p.types[KING]))
      if (const auto won = againstKing(p, strong)) return p.side == strong ? *won : -*won;
  update(p, WHITE);
  update(p, BLACK);
  const Entry& e = entries_[top_];
  const int bucket = (popcount(p.occupied()) - 2) / 4;
  const int16_t* weights = network_->output[bucket];
  constexpr int64_t ONE = Network::QA * Network::QA;
  const int64_t sum = activate(e.values[p.side], weights) + activate(e.values[~p.side], weights + HIDDEN);
  return int((sum + network_->outputBias[bucket] * ONE) * Network::SCALE / (ONE * Network::QB));
}

}  // namespace fry
