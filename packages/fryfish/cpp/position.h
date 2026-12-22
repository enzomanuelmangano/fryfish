// A chess position: the rules, the move generator and the keys the search needs.
// Small enough to copy, so a move is made on a copy and never taken back.
#pragma once
#include <string>
#include <string_view>

#include "attacks.h"
#include "types.h"

namespace fry {

struct Position {
  Bitboard colors[2];
  Bitboard types[6];
  uint8_t board[64];
  Key key;
  Key pawnKey;
  Key pieceKeys[2];  // each side's pieces without its pawns
  Bitboard checkers;
  Bitboard pinned;  // pieces of the side to move pinned to their king
  Color side;
  uint8_t castling;
  uint8_t enPassant;  // NO_SQUARE unless a pawn can really take
  uint8_t halfmoves;
  uint16_t fullmove;

  static const char* const START;

  // False when the text is not a legal position (wrong kings, side not to move in check, pawns on the edge…).
  bool setFen(std::string_view fen);
  std::string fen() const;

  Bitboard occupied() const { return colors[WHITE] | colors[BLACK]; }
  Bitboard pieces(Color c, PieceType t) const { return colors[c] & types[t]; }
  Bitboard pieces(PieceType t) const { return types[t]; }
  Square king(Color c) const { return lsb(pieces(c, KING)); }
  uint8_t at(Square s) const { return board[s]; }
  bool inCheck() const { return checkers != 0; }
  // Something besides king and pawns: null moves are unsafe without it.
  bool hasPieces(Color c) const { return colors[c] & ~(types[PAWN] | types[KING]); }

  Bitboard attackersTo(Square s, Bitboard occupied) const;
  bool isAttacked(Square s, Color by, Bitboard occupied) const;

  // Pseudo-legal moves; `isLegal` tells whether the king survives them.
  void generateNoisy(MoveList& list) const;
  void generateQuiet(MoveList& list) const;
  void generateLegal(MoveList& list) const;
  bool isPseudoLegal(Move m) const;
  bool isLegal(Move m) const {
    // Nearly always: neither the king nor a piece pinned to it.
    return (!((pinned | types[KING]) & bit(m.from())) && !m.isEnPassant()) || isLegalForKing(m);
  }

  void play(Move m);
  void pass();  // the other side moves again
  Position after(Move m) const {
    Position p = *this;
    p.play(m);
    return p;
  }
  // The key after most moves, to fetch what is known about it in good time.
  Key keyAfter(Move m) const;

  // Pieces that stand alone between a king and a slider of the other side: his own are
  // pinned, the other side's give check when they leave the line.
  Bitboard inFrontOf(Color king) const;
  // Does the exchange on the target square win at least `threshold` centipawns? Theirs
  // that are known to be pinned to their king do not take.
  bool exchangeAtLeast(Move m, int threshold, Bitboard theirPinned = 0) const;

  bool insufficientMaterial() const;
  // The legal move written this way, or an empty one.
  Move parse(std::string_view uci) const;

 private:
  void put(uint8_t piece, Square s);
  void remove(Square s);
  void refreshChecks();
  bool isLegalForKing(Move m) const;
  template <bool NOISY> void generate(MoveList& list) const;
};

constexpr int EXCHANGE_VALUE[7] = {100, 320, 330, 500, 950, 0, 0};

}  // namespace fry
