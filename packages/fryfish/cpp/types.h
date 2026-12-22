// The vocabulary of the engine: squares, pieces, bitboards and moves.
#pragma once
#include <cstdint>
#include <string>

// In front of what runs once a question or once a depth: built small, not fast.
#ifdef __clang__
#define FRYFISH_SMALL __attribute__((minsize))
#else
#define FRYFISH_SMALL __attribute__((cold))
#endif

namespace fry {

using Bitboard = uint64_t;
using Key = uint64_t;

enum Color : uint8_t { WHITE, BLACK };
enum PieceType : uint8_t { PAWN, KNIGHT, BISHOP, ROOK, QUEEN, KING, NO_TYPE };
enum Castling : uint8_t { WHITE_SHORT = 1, WHITE_LONG = 2, BLACK_SHORT = 4, BLACK_LONG = 8 };

constexpr Color operator~(Color c) { return Color(c ^ 1); }

// Squares run a1 = 0, b1 = 1 … h8 = 63. A piece on the board is colour * 6 + type.
using Square = int;
constexpr Square NO_SQUARE = 64;
constexpr uint8_t NO_PIECE = 12;

constexpr uint8_t makePiece(Color c, PieceType t) { return uint8_t(c * 6 + t); }
constexpr PieceType typeOf(uint8_t piece) { return piece == NO_PIECE ? NO_TYPE : PieceType(piece % 6); }
constexpr Color colorOf(uint8_t piece) { return Color(piece >= 6); }
constexpr int fileOf(Square s) { return s & 7; }
constexpr int rankOf(Square s) { return s >> 3; }
constexpr Square flipRank(Square s) { return s ^ 56; }

constexpr Bitboard bit(Square s) { return 1ULL << s; }
constexpr Bitboard FILE_A = 0x0101010101010101ULL;
constexpr Bitboard FILE_H = FILE_A << 7;
constexpr Bitboard RANK_1 = 0xFFULL;
constexpr Bitboard LIGHT_SQUARES = 0x55AA55AA55AA55AAULL;

inline int popcount(Bitboard b) { return __builtin_popcountll(b); }
inline Square lsb(Bitboard b) { return __builtin_ctzll(b); }
inline Square popLsb(Bitboard& b) {
  const Square s = lsb(b);
  b &= b - 1;
  return s;
}

// 16 bits: from, to, kind.
struct Move {
  enum Kind : uint16_t { QUIET = 0, DOUBLE_PUSH = 1, SHORT = 2, LONG = 3, CAPTURE = 4, EN_PASSANT = 5, PROMOTION = 8 };

  uint16_t raw = 0;

  constexpr Move() = default;
  constexpr explicit Move(uint16_t r) : raw(r) {}
  constexpr Move(Square from, Square to, int kind) : raw(uint16_t(from | to << 6 | kind << 12)) {}

  constexpr Square from() const { return raw & 63; }
  constexpr Square to() const { return raw >> 6 & 63; }
  constexpr int kind() const { return raw >> 12; }
  constexpr bool isCapture() const { return kind() & CAPTURE; }
  constexpr bool isEnPassant() const { return kind() == EN_PASSANT; }
  constexpr bool isCastle() const { return kind() == SHORT || kind() == LONG; }
  constexpr bool isPromotion() const { return kind() & PROMOTION; }
  constexpr PieceType promotion() const { return PieceType(KNIGHT + (kind() & 3)); }
  // Captures and queen promotions: the moves that change the material.
  constexpr bool isNoisy() const { return isCapture() || (isPromotion() && promotion() == QUEEN); }
  constexpr explicit operator bool() const { return raw != 0; }
  constexpr bool operator==(Move o) const { return raw == o.raw; }
  constexpr bool operator!=(Move o) const { return raw != o.raw; }

  std::string uci() const;
};

struct MoveList {
  // In a union so that nobody clears it: a list is made at every position, and
  // `size` says how much of it is written.
  union {
    Move moves[256];
  };
  int size = 0;

  MoveList() {}

  // No position `setFen` takes has this many moves; the check costs nothing.
  void add(Move m) {
    if (size < 256) moves[size++] = m;
  }
  const Move* begin() const { return moves; }
  const Move* end() const { return moves + size; }
  Move operator[](int i) const { return moves[i]; }
};

constexpr int MAX_PLY = 128;
constexpr int INFINITE_SCORE = 32000;
constexpr int MATE_SCORE = 31000;
constexpr int MATE_BOUND = MATE_SCORE - MAX_PLY;

}  // namespace fry
