// How likely a move looks to be the good one, before anything is tried.
//
// The search learns what cuts while it goes (the histories), but a question starts
// with nothing learnt. A glance at the board fills in: what is attacked and by
// what, what is held, what the move would attack. How much each sign says is in
// order-numbers.h, fitted on the moves that did cut in the engine's own searches.
#pragma once
#include "attacks.h"
#include "position.h"

namespace fry {

namespace promise {
#include "order-numbers.h"
}

// What both sides look at: found once for a position whose moves have to be ordered.
struct Glance {
  Bitboard all;
  Bitboard pawns, any;   // squares they attack: with a pawn, with anything
  Bitboard once, twice;  // squares we attack: with one piece, with two
  Bitboard cheaper[6];   // squares they attack with something worth less than this piece of ours
  Bitboard dearer[6];    // their pieces worth more than it
  Bitboard checks[6];    // squares it gives check from
  Bitboard unveils;      // ours that give check when they leave the line to their king
  Bitboard pinned;       // theirs that cannot leave it
  Bitboard zone;         // around their king
  Bitboard loose;        // their pieces that nothing holds
  Bitboard needy;        // ours that are attacked and that nothing holds

  Square theirKing;

  explicit Glance(const Position& p) {
    const Color us = p.side, them = ~us;
    all = p.occupied();
    const auto pawnsOf = [&](Color c, Bitboard& left, Bitboard& right) {
      const Bitboard b = p.pieces(c, PAWN);
      left = (c == WHITE ? b << 7 : b >> 9) & ~FILE_H;
      right = (c == WHITE ? b << 9 : b >> 7) & ~FILE_A;
    };
    const auto each = [&](Color c, PieceType t, const auto& look) {
      for (Bitboard b = p.pieces(c, t); b;) look(attacks::of(t, popLsb(b), all));
    };
    Bitboard left, right;

    pawnsOf(them, left, right);
    any = pawns = left | right;
    const auto theirs = [&](Bitboard a) { any |= a; };
    each(them, KNIGHT, theirs), each(them, BISHOP, theirs);
    const Bitboard small = any;
    each(them, ROOK, theirs);
    const Bitboard big = any;
    each(them, QUEEN, theirs), each(them, KING, theirs);

    pawnsOf(us, left, right);
    once = left | right, twice = left & right;
    const auto ours = [&](Bitboard a) { twice |= once & a, once |= a; };
    each(us, KNIGHT, ours), each(us, BISHOP, ours), each(us, ROOK, ours), each(us, QUEEN, ours), each(us, KING, ours);

    cheaper[PAWN] = cheaper[KING] = 0;
    cheaper[KNIGHT] = cheaper[BISHOP] = pawns, cheaper[ROOK] = small, cheaper[QUEEN] = big;
    dearer[QUEEN] = dearer[KING] = 0;
    dearer[ROOK] = p.pieces(them, QUEEN);
    dearer[KNIGHT] = dearer[BISHOP] = dearer[ROOK] | p.pieces(them, ROOK);
    dearer[PAWN] = dearer[KNIGHT] | p.pieces(them, KNIGHT) | p.pieces(them, BISHOP);

    const Square king = p.king(them);
    checks[PAWN] = attacks::PAWN_ATTACKS[them][king], checks[KNIGHT] = attacks::KNIGHT_ATTACKS[king], checks[KING] = 0;
    checks[BISHOP] = attacks::bishop(king, all), checks[ROOK] = attacks::rook(king, all), checks[QUEEN] = checks[BISHOP] | checks[ROOK];
    const Bitboard alone = p.inFrontOf(them);
    unveils = alone & p.colors[us], pinned = alone & p.colors[them], theirKing = king;
    zone = attacks::KING_ATTACKS[king] | bit(king);
    loose = p.colors[them] & ~any & ~p.types[KING];
    needy = p.colors[us] & any & ~once;
  }

  // A quiet move of a piece of ours, castling aside.
  bool givesCheck(PieceType t, Move m) const { return checks[t] >> m.to() & 1 || (unveils >> m.from() & 1 && !(attacks::LINE[theirKing][m.from()] >> m.to() & 1)); }
  // The squares of ours that count as held once a piece has gone there: it looks at
  // the square itself, unless it is a pawn.
  Bitboard held(PieceType t) const { return t == PAWN ? once : twice; }
  // 1: they attack the square; 2: with something cheaper than the piece on it;
  // 4: with a pawn; 8: we hold it.
  int danger(PieceType t, Square s, Bitboard held) const { return int((any >> s & 1) | (cheaper[t] >> s & 1) << 1 | (pawns >> s & 1) << 2 | (held >> s & 1) << 3); }
};

}  // namespace fry
