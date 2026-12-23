// The rules, checked against published node counts and by playing games out.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <random>

#include "../cpp/order.h"
#include "../cpp/position.h"

using namespace fry;

static int failures = 0;
#define CHECK(what) \
  do { \
    if (!(what)) { \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #what); \
      failures++; \
    } \
  } while (0)

static uint64_t perft(const Position& p, int depth) {
  MoveList list;
  p.generateLegal(list);
  if (depth == 1) return list.size;
  uint64_t n = 0;
  for (Move m : list) n += perft(p.after(m), depth - 1);
  return n;
}

static void perfts() {
  const struct { const char* fen; int depth; uint64_t nodes; } cases[] = {
      {Position::START, 5, 4865609},
      {"r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", 4, 4085603},
      {"8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1", 6, 11030083},
      {"r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1", 5, 15833292},
      {"rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8", 4, 2103487},
      {"r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10", 4, 3894594},
  };
  for (const auto& c : cases) {
    Position p;
    CHECK(p.setFen(c.fen));
    const uint64_t n = perft(p, c.depth);
    if (n != c.nodes) std::printf("perft %s: %llu, expected %llu\n", c.fen, (unsigned long long)n, (unsigned long long)c.nodes);
    CHECK(n == c.nodes);
  }
}

// What the order of the moves is read from: the same as asking square by square.
static void glances(const Position& p) {
  const Glance g(p);
  const Color us = p.side, them = ~us;
  for (Square s = 0; s < 64; s++) {
    const Bitboard to = p.attackersTo(s, p.occupied()), ours = to & p.colors[us], theirs = to & p.colors[them];
    const uint8_t piece = p.at(s);
    CHECK(bool(g.once & bit(s)) == (ours != 0) && bool(g.twice & bit(s)) == (popcount(ours) > 1));
    CHECK(bool(g.any & bit(s)) == (theirs != 0) && bool(g.pawns & bit(s)) == bool(theirs & p.types[PAWN]));
    for (int t = PAWN; t <= KING; t++) {
      const bool minor = t == KNIGHT || t == BISHOP;
      bool cheaper = false;
      for (int by = PAWN; by < t && t != KING; by++) cheaper |= !(minor && by != PAWN) && (theirs & p.types[by]);
      CHECK(bool(g.cheaper[t] & bit(s)) == cheaper);
      if (typeOf(piece) != NO_TYPE && colorOf(piece) == them && t != KING) {
        const int worth = typeOf(piece) == KING ? 0 : EXCHANGE_VALUE[typeOf(piece)];
        CHECK(bool(g.dearer[t] & bit(s)) == (worth > EXCHANGE_VALUE[t] && !(minor && typeOf(piece) <= BISHOP)));
      }
    }
    if (piece == NO_PIECE) continue;
    CHECK(bool(g.loose & bit(s)) == (colorOf(piece) == them && typeOf(piece) != KING && !theirs));
    CHECK(bool(g.needy & bit(s)) == (colorOf(piece) == us && theirs && !ours));
    // Without it their king would be in check.
    const bool alone = s != p.king(them) && p.isAttacked(p.king(them), us, p.occupied() ^ bit(s));
    CHECK(bool(g.pinned & bit(s)) == (alone && colorOf(piece) == them) && bool(g.unveils & bit(s)) == (alone && colorOf(piece) == us));
  }
  MoveList quiet;
  p.generateQuiet(quiet);
  for (Move m : quiet)
    if (p.isLegal(m) && !m.isCastle() && !m.isPromotion()) CHECK(g.givesCheck(typeOf(p.at(m.from())), m) == p.after(m).inCheck());
}

// What `turn` wins by taking what stands on a square, worth `prize`, or by leaving it:
// both sides in turns, always with the cheapest man.
static int takes(const Position& p, Square to, Bitboard men, Bitboard held, Color turn, int prize) {
  const Bitboard around = p.attackersTo(to, men) & men, able = around & p.colors[turn] & ~held;
  for (int t = PAWN; t <= KING; t++) {
    if (!(able & p.types[t])) continue;
    if (t == KING && around & p.colors[~turn]) return 0;
    return std::max(0, prize - takes(p, to, men ^ bit(lsb(able & p.types[t])), held, ~turn, EXCHANGE_VALUE[t]));
  }
  return 0;
}

static void exchanges(const Position& p) {
  const Bitboard pinned = Glance(p).pinned;
  MoveList list;
  p.generateLegal(list);
  for (const Move m : list) {
    const Square from = m.from(), to = m.to(), taken = m.isEnPassant() ? Square(to ^ 8) : to;
    int worth = 0;
    if (!m.isCastle()) {
      Bitboard held = 0;
      for (Bitboard b = pinned; b;)
        if (const Square s = popLsb(b); !(attacks::LINE[p.king(~p.side)][s] & (bit(from) | bit(to)))) held |= bit(s);
      const int moved = EXCHANGE_VALUE[typeOf(p.at(from))], stands = m.isPromotion() ? EXCHANGE_VALUE[m.promotion()] : moved;
      const Bitboard men = (p.occupied() & ~(bit(from) | bit(taken))) | bit(to);
      worth = EXCHANGE_VALUE[typeOf(p.at(taken))] + stands - moved - takes(p, to, men, held, ~p.side, stands);
    }
    CHECK(p.exchangeAtLeast(m, worth, pinned) && !p.exchangeAtLeast(m, worth + 1, pinned));
    CHECK(p.exchangeAtLeast(m, worth - 150, pinned) && !p.exchangeAtLeast(m, worth + 150, pinned));
  }
}

// Every incremental field equals the one rebuilt from the FEN; every move gives check exactly when it says so.
static void randomGames() {
  std::mt19937 random(7);
  for (int game = 0; game < 400; game++) {
    Position p;
    p.setFen(Position::START);
    for (int ply = 0; ply < 160; ply++) {
      MoveList list;
      p.generateLegal(list);
      if (!list.size) break;
      for (Move m : list) CHECK(p.isPseudoLegal(m));
      const Move other{uint16_t(random())};
      if (p.isPseudoLegal(other) && p.isLegal(other)) CHECK(p.parse(other.uci()) == other);
      const Move m = list[random() % list.size];
      p = p.after(m);
      Position q;
      CHECK(q.setFen(p.fen()));
      CHECK(q.key == p.key && q.pawnKey == p.pawnKey && q.pieceKeys[0] == p.pieceKeys[0] && q.pieceKeys[1] == p.pieceKeys[1]);
      CHECK(q.checkers == p.checkers && q.pinned == p.pinned && q.enPassant == p.enPassant);
      if (ply % 4 == 0) glances(p), exchanges(p);
    }
  }
}

static void exchanges() {
  const struct { const char* fen; const char* move; int value; } cases[] = {
      {"1k1r4/1pp4p/p7/4p3/8/P5P1/1PP4P/2K1R3 w - - 0 1", "e1e5", 100},
      {"1k1r3q/1ppn3p/p4b2/4p3/8/P2N2P1/1PP1R1BP/2K1Q3 w - - 0 1", "d3e5", -220},
      {"4k3/8/8/3p4/4P3/8/8/4K3 w - - 0 1", "e4d5", 100},
      {"4k3/8/4p3/3p4/4Q3/8/8/4K3 w - - 0 1", "e4d5", -850},
      // The pawn on g2 is pinned from a8, the one on e6 by the piece that moves.
      {"b6k/8/8/5q2/8/8/6P1/7K b - - 0 1", "f5h3", 0},
      {"b6k/8/8/5q2/8/8/6P1/6K1 b - - 0 1", "f5h3", -950},
      {"4k3/8/4p3/3p4/8/8/4Q3/4K3 w - - 0 1", "e2e6", 100},
  };
  for (const auto& c : cases) {
    Position p;
    p.setFen(c.fen);
    const Move m = p.parse(c.move);
    CHECK(m);
    const Bitboard pinned = Glance(p).pinned;
    CHECK(p.exchangeAtLeast(m, c.value, pinned));
    CHECK(!p.exchangeAtLeast(m, c.value + 1, pinned));
  }
}

static void badPositions() {
  Position p;
  for (const char* fen : {"", "x", "8/8/8/8/8/8/8/8 w - - 0 1", "4k3/8/8/8/8/8/8/4K2 w - - 0 1", "4k3/4R3/8/8/8/8/8/4K3 w - - 0 1", "P3k3/8/8/8/8/8/8/4K3 w - - 0 1", "4k3/8/8/8/8/8/8/4K3 x - - 0 1", "4k3/9/8/8/8/8/8/4K3 w - - 0 1"})
    CHECK(!p.setFen(fen));
}

int main() {
  attacks::init();
  perfts();
  randomGames();
  exchanges();
  badPositions();
  std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
  return failures ? 1 : 0;
}
