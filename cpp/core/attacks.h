// Which squares each piece attacks. Sliding pieces use magic bitboards.
#pragma once
#include "types.h"

namespace fry::attacks {

struct Magic {
  Bitboard mask;
  Bitboard factor;
  Bitboard* table;
  int shift;

  size_t index(Bitboard occupied) const { return size_t((occupied & mask) * factor >> shift); }
};

extern Bitboard PAWN_ATTACKS[2][64];
extern Bitboard KNIGHT_ATTACKS[64];
extern Bitboard KING_ATTACKS[64];
extern Bitboard BETWEEN[64][64];  // strictly between two squares on a line
extern Bitboard LINE[64][64];     // the whole line through two squares
extern Magic BISHOP_MAGICS[64];
extern Magic ROOK_MAGICS[64];

// Fills every table. Safe to call from several threads; the work happens once.
void init();

inline Bitboard bishop(Square s, Bitboard occupied) {
  const Magic& m = BISHOP_MAGICS[s];
  return m.table[m.index(occupied)];
}
inline Bitboard rook(Square s, Bitboard occupied) {
  const Magic& m = ROOK_MAGICS[s];
  return m.table[m.index(occupied)];
}
inline Bitboard queen(Square s, Bitboard occupied) { return bishop(s, occupied) | rook(s, occupied); }

inline Bitboard of(PieceType t, Square s, Bitboard occupied) {
  switch (t) {
    case KNIGHT: return KNIGHT_ATTACKS[s];
    case BISHOP: return bishop(s, occupied);
    case ROOK: return rook(s, occupied);
    case QUEEN: return queen(s, occupied);
    case KING: return KING_ATTACKS[s];
    default: return 0;
  }
}

}  // namespace fry::attacks
