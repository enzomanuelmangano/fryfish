// Generation zero. Linked in place of network.cpp, this gives the engine a
// plain hand-written opinion (material, activity, passed pawns, king shelter),
// just good enough to play the first games a network can learn from.
#include <cstdlib>

#include "../cpp/network.h"

namespace fry {

std::shared_ptr<const Network> openNetwork() { return nullptr; }
void useNetwork(std::shared_ptr<const Network>) {}

namespace {

struct Score {
  int middle = 0, end = 0;
  void add(int m, int e) { middle += m, end += e; }
};

// 0 on the rim, 6 in the centre.
int centrality(Square s) { return 7 - (std::abs(2 * fileOf(s) - 7) + std::abs(2 * rankOf(s) - 7)) / 2; }

Score sideScore(const Position& p, Color us) {
  Score score;
  const Bitboard occupied = p.occupied(), ourPawns = p.pieces(us, PAWN), theirPawns = p.pieces(~us, PAWN);
  const Square theirKing = p.king(~us), ourKing = p.king(us);
  const Bitboard zone = attacks::KING_ATTACKS[theirKing];
  static constexpr int MIDDLE[5] = {85, 330, 345, 480, 980}, END[5] = {110, 300, 320, 540, 970};

  for (int t = PAWN; t <= QUEEN; t++) {
    Bitboard pieces = p.pieces(us, PieceType(t));
    if (t == BISHOP && popcount(pieces) > 1) score.add(30, 45);
    while (pieces) {
      const Square s = popLsb(pieces);
      const int rank = us == WHITE ? rankOf(s) : 7 - rankOf(s);
      score.add(MIDDLE[t], END[t]);
      if (t == PAWN) {
        score.add(centrality(s) * 4 - 10, rank * 5 - 10);
        const Bitboard file = FILE_A << fileOf(s);
        const Bitboard near = file | (fileOf(s) ? file >> 1 : 0) | (fileOf(s) < 7 ? file << 1 : 0);
        const Bitboard ahead = us == WHITE ? (rankOf(s) < 7 ? ~0ULL << 8 * (rankOf(s) + 1) : 0) : (1ULL << 8 * rankOf(s)) - 1;
        if (!(theirPawns & near & ahead)) score.add(rank * rank * 2, rank * rank * 5);
        if (ourPawns & file & ahead) score.add(-12, -22);
        if (!(ourPawns & (near & ~file))) score.add(-12, -14);
        continue;
      }
      const Bitboard reach = attacks::of(PieceType(t), s, occupied);
      const int moves = popcount(reach & ~p.colors[us]);
      const int weight = t == QUEEN ? 2 : t == ROOK ? 4 : 6;
      score.add((moves - 4) * weight, (moves - 4) * weight);
      score.add(popcount(reach & zone) * 9, 0);
      if (t == KNIGHT) score.add(centrality(s) * 6 - 18, centrality(s) * 4 - 12);
      if (t == ROOK && !(ourPawns & FILE_A << fileOf(s))) score.add(22, 10);
    }
  }
  score.add(popcount(attacks::KING_ATTACKS[ourKing] & ourPawns) * 14 - centrality(ourKing) * 12, centrality(ourKing) * 9);
  return score;
}

}  // namespace

void Accumulators::reset(const Position&) { top_ = 0; }
void Accumulators::push(const Position&, const Position&, Move) { top_++; }
void Accumulators::pushNull() { top_++; }

int Accumulators::evaluate(const Position& p) {
  const Score us = sideScore(p, p.side), them = sideScore(p, ~p.side);
  int phase = popcount(p.types[KNIGHT] | p.types[BISHOP]) + 2 * popcount(p.types[ROOK]) + 4 * popcount(p.types[QUEEN]);
  if (phase > 24) phase = 24;
  return ((us.middle - them.middle) * phase + (us.end - them.end) * (24 - phase)) / 24 + 12;
}

}  // namespace fry
