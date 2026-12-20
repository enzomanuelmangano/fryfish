#include "network.h"

#include <cstring>
#include <mutex>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace fry {

namespace {

bool isMirrored(const Position& p, Color view) { return fileOf(p.king(view)) >= 4; }

int featureIndex(uint8_t piece, Square s, Color view, bool mirrored) {
  if (view == BLACK) s = flipRank(s);
  if (mirrored) s ^= 7;
  const int theirs = colorOf(piece) != view;
  return (theirs * 6 + typeOf(piece)) * 64 + s;
}

// out = in + rows added - rows removed. Plain loops: the compiler vectorises them.
template <int ADDED, int REMOVED>
void apply(int16_t* __restrict out, const int16_t* __restrict in, const int16_t* const* added, const int16_t* const* removed) {
  const int16_t* __restrict a0 = added[0];
  const int16_t* __restrict r0 = removed[0];
  const int16_t* __restrict a1 = ADDED > 1 ? added[1] : a0;
  const int16_t* __restrict r1 = REMOVED > 1 ? removed[1] : r0;
  for (int i = 0; i < HIDDEN; i++) {
    int v = in[i] + a0[i] - r0[i];
    if (ADDED > 1) v += a1[i];
    if (REMOVED > 1) v -= r1[i];
    out[i] = int16_t(v);
  }
}

void addRow(int16_t* __restrict values, const int16_t* __restrict row) {
  for (int i = 0; i < HIDDEN; i++) values[i] = int16_t(values[i] + row[i]);
}
void removeRow(int16_t* __restrict values, const int16_t* __restrict row) {
  for (int i = 0; i < HIDDEN; i++) values[i] = int16_t(values[i] - row[i]);
}

// Sum of clamp(v, 0, QA)^2 * w. `clamp * w` fits 16 bits because |w| <= 127.
int32_t activate(const int16_t* values, const int16_t* weights) {
#if defined(__ARM_NEON)
  const int16x8_t zero = vdupq_n_s16(0), one = vdupq_n_s16(Network::QA);
  int32x4_t low = vdupq_n_s32(0), high = vdupq_n_s32(0);
  for (int i = 0; i < HIDDEN; i += 8) {
    const int16x8_t v = vminq_s16(vmaxq_s16(vld1q_s16(values + i), zero), one);
    const int16x8_t t = vmulq_s16(v, vld1q_s16(weights + i));
    low = vmlal_s16(low, vget_low_s16(v), vget_low_s16(t));
    high = vmlal_s16(high, vget_high_s16(v), vget_high_s16(t));
  }
  const int32x4_t sum = vaddq_s32(low, high);
  const int32x2_t half = vadd_s32(vget_low_s32(sum), vget_high_s32(sum));
  return vget_lane_s32(vpadd_s32(half, half), 0);
#else
  int32_t sum = 0;
  for (int i = 0; i < HIDDEN; i++) {
    const int v = values[i] < 0 ? 0 : values[i] > Network::QA ? Network::QA : values[i];
    sum += int16_t(v * weights[i]) * v;
  }
  return sum;
#endif
}

// Reads the numbers back. They come in groups: how many of a number's low bits
// are written as they are (15: the whole group is zero), then each number as
// the rest in unary and those bits. Signs are folded in: 0, -1, 1, -2, 2...
class Unpacker {
 public:
  void read(int16_t* out, int count) {
    const int low = int(bits(4));
    for (int i = 0; i < count; i++) {
      if (low == 15) {
        out[i] = 0;
        continue;
      }
      uint32_t high = 0;
      while (!bits(1)) high++;
      const uint32_t folded = high << low | bits(low);
      out[i] = int16_t(folded & 1 ? -int(folded >> 1) - 1 : int(folded >> 1));
    }
  }

 private:
  uint32_t bits(int count) {
    while (ready_ < count) window_ = window_ << 32 | *next_++, ready_ += 32;
    ready_ -= count;
    return uint32_t(window_ >> ready_) & ((1u << count) - 1);
  }
  const uint32_t* next_ = PACKED_NETWORK;
  uint64_t window_ = 0;
  int ready_ = 0;
};

std::mutex opening;
std::shared_ptr<const Network> chosen;
std::weak_ptr<const Network> opened;

}  // namespace

std::shared_ptr<const Network> openNetwork() {
  std::lock_guard lock(opening);
  if (chosen) return chosen;
  if (auto shared = opened.lock()) return shared;
  auto network = std::make_shared<Network>();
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
  for (Color view : {WHITE, BLACK}) {
    e.ready[view] = false;
    e.mirrorChanged[view] = isMirrored(before, view) != isMirrored(after, view);
  }
}

void Accumulators::pushNull() {
  Entry& e = entries_[++top_];
  e.change = {};
  for (Color view : {WHITE, BLACK}) e.ready[view] = e.mirrorChanged[view] = false;
}

void Accumulators::refresh(const Position& p, Color view) {
  const bool mirrored = isMirrored(p, view);
  Cached& c = cache_[view][mirrored];
  for (int piece = 0; piece < 12; piece++) {
    const Bitboard now = p.pieces(colorOf(piece), typeOf(piece));
    Bitboard added = now & ~c.pieces[piece], removed = c.pieces[piece] & ~now;
    c.pieces[piece] = now;
    while (added) addRow(c.values, network_->features[featureIndex(piece, popLsb(added), view, mirrored)]);
    while (removed) removeRow(c.values, network_->features[featureIndex(piece, popLsb(removed), view, mirrored)]);
  }
  Entry& e = entries_[top_];
  std::memcpy(e.values[view], c.values, sizeof c.values);
  e.ready[view] = true;
}

void Accumulators::update(const Position& p, Color view) {
  int from = top_;
  while (!entries_[from].ready[view]) {
    if (entries_[from].mirrorChanged[view]) return refresh(p, view);
    from--;
  }
  const bool mirrored = isMirrored(p, view);
  for (int i = from + 1; i <= top_; i++) {
    Entry& e = entries_[i];
    const int16_t* before = entries_[i - 1].values[view];
    const int16_t *added[2], *removed[2];
    for (int k = 0; k < e.change.addedCount; k++)
      added[k] = network_->features[featureIndex(e.change.added[k].piece, e.change.added[k].square, view, mirrored)];
    for (int k = 0; k < e.change.removedCount; k++)
      removed[k] = network_->features[featureIndex(e.change.removed[k].piece, e.change.removed[k].square, view, mirrored)];

    if (e.change.addedCount == 0) std::memcpy(e.values[view], before, sizeof e.values[view]);
    else if (e.change.addedCount == 2) apply<2, 2>(e.values[view], before, added, removed);
    else if (e.change.removedCount == 2) apply<1, 2>(e.values[view], before, added, removed);
    else apply<1, 1>(e.values[view], before, added, removed);
    e.ready[view] = true;
  }
}

int Accumulators::evaluate(const Position& p) {
  update(p, WHITE);
  update(p, BLACK);
  const Entry& e = entries_[top_];
  const int bucket = (popcount(p.occupied()) - 2) / 4;
  const int16_t* weights = network_->output[bucket];
  const int32_t sum = activate(e.values[p.side], weights) + activate(e.values[~p.side], weights + HIDDEN);
  return int((sum / Network::QA + network_->outputBias[bucket]) * int64_t(Network::SCALE) / (Network::QA * Network::QB));
}

}  // namespace fry
