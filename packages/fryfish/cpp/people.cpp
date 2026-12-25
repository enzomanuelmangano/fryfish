#include "people.h"

#include <algorithm>
#include <cstddef>

#include "unpacker.h"

namespace fry {

namespace {

// All the squares a side attacks, those it attacks twice, and those of its pawns.
struct Reach {
  Bitboard once = 0, twice = 0, pawns = 0;
  Bitboard by[6] = {};

  Reach(const Position& p, Color c) {
    const Bitboard occupied = p.occupied();
    for (Bitboard b = p.colors[c]; b;) {
      const Square s = popLsb(b);
      const PieceType t = typeOf(p.at(s));
      const Bitboard a = t == PAWN ? attacks::PAWN_ATTACKS[c][s] : attacks::of(t, s, occupied);
      twice |= once & a, once |= a, by[t] |= a;
    }
    pawns = by[PAWN];
  }

  // Pieces of the other side that this one takes and wins something.
  Bitboard takes(const Position& p, Color other, const Reach& defence) const {
    Bitboard won = once & p.colors[other] & ~defence.once;
    won |= by[PAWN] & (p.colors[other] & ~p.types[PAWN]);
    won |= (by[KNIGHT] | by[BISHOP]) & (p.pieces(other, ROOK) | p.pieces(other, QUEEN));
    won |= by[ROOK] & p.pieces(other, QUEEN);
    return won & ~p.types[KING];
  }
};

constexpr int STEPS[] = {-800, -400, -200, -50, 50, 200, 400, 800};

}  // namespace

Sight Sight::of(const Position& p, Move theirs, Move his) {
  const Color me = p.side, them = ~me;
  const Reach mine(p, me), other(p, them);
  Sight s;
  Bitboard* at = s.planes;
  for (const Color c : {me, them})
    for (int t = PAWN; t <= KING; t++) *at++ = p.pieces(c, PieceType(t));
  *at++ = mine.once, *at++ = mine.twice, *at++ = mine.pawns;
  *at++ = other.once, *at++ = other.twice, *at++ = other.pawns;
  *at++ = other.takes(p, me, mine), *at++ = mine.takes(p, them, other);
  Bitboard castles = 0;
  if (p.castling & WHITE_SHORT) castles |= bit(7);
  if (p.castling & WHITE_LONG) castles |= bit(0);
  if (p.castling & BLACK_SHORT) castles |= bit(63);
  if (p.castling & BLACK_LONG) castles |= bit(56);
  *at++ = castles;
  *at++ = p.enPassant == NO_SQUARE ? 0 : bit(p.enPassant);
  *at++ = theirs ? bit(theirs.from()) : 0, *at++ = theirs ? bit(theirs.to()) : 0;
  *at++ = his ? bit(his.from()) : 0, *at++ = his ? bit(his.to()) : 0;
  *at++ = p.checkers, *at++ = p.pinned;
  if (me == BLACK)
    for (Bitboard& b : s.planes) b = __builtin_bswap64(b);
  return s;
}

void Glimpse::of(const Position& p, const MoveList& legal, Accumulators& eyes, Glimpse* out) {
  int scores[256], best = -INFINITE_SCORE;
  for (int i = 0; i < legal.size; i++) {
    const Move m = legal[i];
    Glimpse& g = out[i];
    g.exchange = 0;
    if (m.isCastle()) g.exchange = 4;
    else
      for (const int step : STEPS) g.exchange += p.exchangeAtLeast(m, step);
    const Position next = p.after(m);
    MoveList replies;
    next.generateLegal(replies);
    g.danger = 0, g.check = next.inCheck();
    if (!replies.size) {
      g.check = next.inCheck() ? 2 : 0;
      scores[i] = next.inCheck() ? 3000 : 0;
    } else {
      eyes.reset(next);
      scores[i] = std::clamp(-eyes.evaluate(next), -3000, 3000);
      for (const Move r : replies) {
        while (r.isNoisy() && g.danger < 4 && next.exchangeAtLeast(r, STEPS[4 + g.danger])) g.danger++;
        const Position after = next.after(r);
        if (!after.inCheck()) continue;
        MoveList none;
        after.generateLegal(none);
        if (!none.size) {
          g.danger = DANGERS - 1;
          break;
        }
      }
    }
    best = std::max(best, scores[i]);
  }
  for (int i = 0; i < legal.size; i++) out[i].loss = uint8_t(std::min(255, (best - scores[i]) / 10));
}

namespace {

constexpr int C = People::CHANNELS;
constexpr int LOSS_AT[People::LOSSES] = {0, 2, 5, 9, 15, 25, 40, 70, 120, 255};  // as in people.py
using Board = uint8_t[64][C];

// A layer looks at a square and the eight around it. `sums` comes with what is added to it.
template <int IN, typename T>
void look(const T (&x)[64][IN], const int8_t (&weights)[C][9][IN], int32_t (&sums)[64][C]) {
  for (Square s = 0; s < 64; s++)
    for (int i = 0; i < 9; i++) {
      const int file = fileOf(s) + i % 3 - 1, rank = rankOf(s) + i / 3 - 1;
      if (file < 0 || file > 7 || rank < 0 || rank > 7) continue;
      const T* from = x[rank * 8 + file];
      for (int c = 0; c < C; c++) {
        const int8_t* w = weights[c][i];
        int32_t sum = 0;
        for (int k = 0; k < IN; k++) sum += int32_t(from[k]) * w[k];
        sums[s][c] += sum;
      }
    }
}

// From 2048ths to 32nds, none below 0 nor above 127.
void settle(const int32_t (&sums)[64][C], Board& out) {
  for (Square s = 0; s < 64; s++)
    for (int c = 0; c < C; c++) out[s][c] = uint8_t(std::clamp((sums[s][c] + 32) >> 6, 0, 127));
}

}  // namespace

void People::ask(const Sight& sight, const Position& p, const MoveList& legal, const Glimpse* glimpses, int rating, int* out) const {
  const int at = std::min(rating, LOWEST + STEP * (KNOTS - 1)) - LOWEST;
  const int low = std::clamp(at / STEP, 0, KNOTS - 2), part = at - low * STEP;
  const auto between = [&](int a, int b) { return (a * (STEP - part) + b * part) / STEP; };
  int32_t sums[64][C];
  const auto begin = [&](int layer) {
    for (int c = 0; c < C; c++) {
      const int32_t b = bias[layer][c] + between(who[layer][low][c], who[layer][low + 1][c]);
      for (Square s = 0; s < 64; s++) sums[s][c] = b;
    }
  };

  uint8_t seen[64][Sight::PLANES];
  for (Square s = 0; s < 64; s++)
    for (int k = 0; k < Sight::PLANES; k++) seen[s][k] = sight.planes[k] >> s & 1 ? 32 : 0;
  Board x, y;
  begin(0);
  for (Square s = 0; s < 64; s++)
    for (int c = 0; c < C; c++) sums[s][c] += places[s][c];
  look(seen, enter, sums), settle(sums, x);
  for (int b = 0; b < BLOCKS; b++) {
    begin(1 + 2 * b), look(x, layers[2 * b], sums), settle(sums, y);
    begin(2 + 2 * b);
    for (Square s = 0; s < 64; s++)
      for (int c = 0; c < C; c++) sums[s][c] += x[s][c] * 64;
    look(y, layers[2 * b + 1], sums), settle(sums, x);
  }

  const auto end = [&](const int8_t (&weights)[WIDTH + 1][C], const int16_t (&add)[WIDTH + 1], Square s, int w) {
    int32_t sum = add[w];
    for (int c = 0; c < C; c++) sum += int32_t(x[s][c]) * weights[w][c];
    return sum;
  };
  const int flip = p.side == BLACK ? 56 : 0;
  for (int i = 0; i < legal.size; i++) {
    const Move m = legal[i];
    const Square a = m.from() ^ flip, b = m.to() ^ flip;
    int64_t together = 0;
    for (int w = 0; w < WIDTH; w++) together += int64_t(end(start, startBias, a, w)) * end(to, toBias, b, w);
    const Glimpse& g = glimpses[i];
    const auto table = [&](const auto& t, int k) { return between(t[low][k], t[low + 1][k]); };
    int k = 1;
    while (LOSS_AT[k] < g.loss) k++;
    const int before = LOSS_AT[k - 1], after = LOSS_AT[k];
    out[i] = int(together >> 14) + (end(start, startBias, a, WIDTH) + end(to, toBias, b, WIDTH)) / 2 + table(exchange, g.exchange) + table(danger, g.danger) +
             table(check, g.check) + table(becomes, m.isPromotion() ? m.promotion() : 0) +
             (table(loss, k - 1) * (after - g.loss) + table(loss, k) * (g.loss - before)) / (after - before);
  }
}

const People& people() {
  static const People read = [] {
    constexpr int GROUP = 288, WIDE_GROUP = 32;  // as in tools/embed-people.py
    constexpr int SMALL = offsetof(People, bias), WIDE = int(sizeof(People) - SMALL) / 2;
    People p;
    Unpacker packed(PACKED_PEOPLE);
    int16_t group[GROUP];
    const auto bytes = reinterpret_cast<int8_t*>(&p);
    for (int i = 0; i < SMALL; i += GROUP) {
      const int count = std::min(GROUP, SMALL - i);
      packed.read(group, count);
      std::copy_n(group, count, bytes + i);
    }
    for (int i = 0; i < WIDE; i += WIDE_GROUP) {
      const int count = std::min(WIDE_GROUP, WIDE - i);
      packed.read(group, count);
      std::memcpy(bytes + SMALL + 2 * i, group, size_t(count) * 2);
    }
    return p;
  }();
  return read;
}

}  // namespace fry
