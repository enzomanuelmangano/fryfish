#include "position.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <sstream>
#include <utility>

namespace fry {

using namespace attacks;

const char* const Position::START = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

namespace {

struct Zobrist {
  Key piece[12][64];
  Key castling[16];
  Key enPassant[8];
  Key side;
};

constexpr Zobrist makeZobrist() {
  Zobrist z{};
  uint64_t state = 0x2545F4914F6CDD1DULL;
  const auto next = [&state] {  // splitmix64
    uint64_t x = state += 0x9E3779B97F4A7C15ULL;
    x = (x ^ x >> 30) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ x >> 27) * 0x94D049BB133111EBULL;
    return x ^ x >> 31;
  };
  for (auto& row : z.piece)
    for (Key& k : row) k = next();
  for (Key& k : z.castling) k = next();
  for (Key& k : z.enPassant) k = next();
  z.side = next();
  return z;
}
constexpr Zobrist ZOBRIST = makeZobrist();

// The castling rights that survive a move from or to each square.
constexpr std::array<uint8_t, 64> makeCastlingMask() {
  std::array<uint8_t, 64> m{};
  for (auto& v : m) v = 15;
  m[0] = 15 & ~WHITE_LONG;
  m[7] = 15 & ~WHITE_SHORT;
  m[4] = 15 & ~(WHITE_LONG | WHITE_SHORT);
  m[56] = 15 & ~BLACK_LONG;
  m[63] = 15 & ~BLACK_SHORT;
  m[60] = 15 & ~(BLACK_LONG | BLACK_SHORT);
  return m;
}
constexpr std::array<uint8_t, 64> CASTLING_MASK = makeCastlingMask();

constexpr char PIECE_LETTERS[] = "PNBRQKpnbrqk";

}  // namespace

std::string Move::uci() const {
  if (!raw) return "0000";
  std::string s{char('a' + fileOf(from())), char('1' + rankOf(from())), char('a' + fileOf(to())), char('1' + rankOf(to()))};
  if (isPromotion()) s += "nbrq"[kind() & 3];
  return s;
}

void Position::put(uint8_t piece, Square s) {
  const Color c = colorOf(piece);
  const PieceType t = typeOf(piece);
  const Key k = ZOBRIST.piece[piece][s];
  board[s] = piece;
  colors[c] |= bit(s);
  types[t] |= bit(s);
  key ^= k;
  if (t == PAWN) pawnKey ^= k;
  else pieceKeys[c] ^= k;
}

void Position::remove(Square s) {
  const uint8_t piece = board[s];
  const Color c = colorOf(piece);
  const PieceType t = typeOf(piece);
  const Key k = ZOBRIST.piece[piece][s];
  board[s] = NO_PIECE;
  colors[c] ^= bit(s);
  types[t] ^= bit(s);
  key ^= k;
  if (t == PAWN) pawnKey ^= k;
  else pieceKeys[c] ^= k;
}

FRYFISH_SMALL bool Position::setFen(std::string_view text) {
  std::memset(this, 0, sizeof *this);
  std::memset(board, NO_PIECE, sizeof board);
  enPassant = NO_SQUARE;

  std::istringstream in{std::string(text)};
  std::string placement, turn, rights, ep;
  int half = 0, full = 1;
  if (!(in >> placement >> turn)) return false;
  if (!(in >> rights)) rights = "-";
  if (!(in >> ep)) ep = "-";
  if (!(in >> half)) half = 0;
  if (!(in >> full)) full = 1;

  int file = 0, rank = 7;
  for (char c : placement) {
    if (c == '/') {
      if (file != 8 || rank == 0) return false;
      file = 0;
      rank--;
    } else if (c >= '1' && c <= '8') {
      file += c - '0';
      if (file > 8) return false;
    } else {
      const char* at = std::strchr(PIECE_LETTERS, c);
      if (!c || !at || file > 7) return false;
      put(uint8_t(at - PIECE_LETTERS), rank * 8 + file++);
    }
  }
  if (rank != 0 || file != 8) return false;
  if (popcount(pieces(WHITE, KING)) != 1 || popcount(pieces(BLACK, KING)) != 1) return false;
  if (types[PAWN] & (RANK_1 | RANK_1 << 56)) return false;
  // No more pieces than eight pawns could have become.
  for (Color c : {WHITE, BLACK}) {
    int pawns = popcount(pieces(c, PAWN));
    for (const auto& [t, atStart] : {std::pair{KNIGHT, 2}, {BISHOP, 2}, {ROOK, 2}, {QUEEN, 1}}) pawns += std::max(popcount(pieces(c, t)) - atStart, 0);
    if (pawns > 8) return false;
  }

  if (turn != "w" && turn != "b") return false;
  side = turn == "w" ? WHITE : BLACK;
  if (side == BLACK) key ^= ZOBRIST.side;

  // A right counts only with the king and that rook at home.
  for (char c : rights) {
    const auto home = [&](Color who, Square k, Square r) {
      return at(k) == makePiece(who, KING) && at(r) == makePiece(who, ROOK);
    };
    if (c == 'K' && home(WHITE, 4, 7)) castling |= WHITE_SHORT;
    if (c == 'Q' && home(WHITE, 4, 0)) castling |= WHITE_LONG;
    if (c == 'k' && home(BLACK, 60, 63)) castling |= BLACK_SHORT;
    if (c == 'q' && home(BLACK, 60, 56)) castling |= BLACK_LONG;
  }
  key ^= ZOBRIST.castling[castling];

  if (ep.size() == 2 && ep[0] >= 'a' && ep[0] <= 'h' && ep[1] == (side == WHITE ? '6' : '3')) {
    const Square s = (ep[1] - '1') * 8 + ep[0] - 'a';
    const Square pawn = side == WHITE ? s - 8 : s + 8;
    if (at(s) == NO_PIECE && at(pawn) == makePiece(~side, PAWN) && (PAWN_ATTACKS[~side][s] & pieces(side, PAWN))) {
      enPassant = uint8_t(s);
      key ^= ZOBRIST.enPassant[fileOf(s)];
    }
  }
  halfmoves = uint8_t(half < 0 ? 0 : half > 200 ? 200 : half);
  fullmove = uint16_t(full < 1 ? 1 : full > 9999 ? 9999 : full);

  if (isAttacked(king(~side), side, occupied())) return false;
  refreshChecks();
  return true;
}

FRYFISH_SMALL std::string Position::fen() const {
  std::string out;
  for (int r = 7; r >= 0; r--) {
    int empty = 0;
    for (int f = 0; f < 8; f++) {
      const uint8_t p = at(r * 8 + f);
      if (p == NO_PIECE) {
        empty++;
        continue;
      }
      if (empty) out += char('0' + empty);
      empty = 0;
      out += PIECE_LETTERS[p];
    }
    if (empty) out += char('0' + empty);
    if (r) out += '/';
  }
  out += side == WHITE ? " w " : " b ";
  if (!castling) out += '-';
  if (castling & WHITE_SHORT) out += 'K';
  if (castling & WHITE_LONG) out += 'Q';
  if (castling & BLACK_SHORT) out += 'k';
  if (castling & BLACK_LONG) out += 'q';
  out += ' ';
  if (enPassant == NO_SQUARE) out += '-';
  else out += {char('a' + fileOf(enPassant)), char('1' + rankOf(enPassant))};
  return out + ' ' + std::to_string(halfmoves) + ' ' + std::to_string(fullmove);
}

Bitboard Position::attackersTo(Square s, Bitboard occ) const {
  return (PAWN_ATTACKS[BLACK][s] & pieces(WHITE, PAWN)) | (PAWN_ATTACKS[WHITE][s] & pieces(BLACK, PAWN)) |
         (KNIGHT_ATTACKS[s] & types[KNIGHT]) | (KING_ATTACKS[s] & types[KING]) |
         (bishop(s, occ) & (types[BISHOP] | types[QUEEN])) | (rook(s, occ) & (types[ROOK] | types[QUEEN]));
}

bool Position::isAttacked(Square s, Color by, Bitboard occ) const {
  return (PAWN_ATTACKS[~by][s] & pieces(by, PAWN)) || (KNIGHT_ATTACKS[s] & pieces(by, KNIGHT)) ||
         (KING_ATTACKS[s] & pieces(by, KING)) ||
         (bishop(s, occ) & colors[by] & (types[BISHOP] | types[QUEEN])) ||
         (rook(s, occ) & colors[by] & (types[ROOK] | types[QUEEN]));
}

Bitboard Position::inFrontOf(Color c) const {
  const Square k = king(c);
  const Bitboard all = occupied();
  Bitboard out = 0;
  Bitboard snipers = colors[~c] & ((bishop(k, 0) & (types[BISHOP] | types[QUEEN])) | (rook(k, 0) & (types[ROOK] | types[QUEEN])));
  while (snipers) {
    const Bitboard blockers = BETWEEN[k][popLsb(snipers)] & all;
    if (!(blockers & (blockers - 1))) out |= blockers;
  }
  return out;
}

void Position::refreshChecks() {
  const Square k = king(side);
  const Bitboard all = occupied(), theirs = colors[~side];
  checkers = theirs & ((PAWN_ATTACKS[side][k] & types[PAWN]) | (KNIGHT_ATTACKS[k] & types[KNIGHT]));
  pinned = 0;
  // Pieces that would see the king on an empty board: with nothing in between they
  // give check, with one piece of ours it is pinned.
  Bitboard snipers = theirs & ((bishop(k, 0) & (types[BISHOP] | types[QUEEN])) | (rook(k, 0) & (types[ROOK] | types[QUEEN])));
  while (snipers) {
    const Square s = popLsb(snipers);
    const Bitboard blockers = BETWEEN[k][s] & all;
    if (!blockers) checkers |= bit(s);
    else if (!(blockers & (blockers - 1))) pinned |= blockers & colors[side];
  }
}

template <bool NOISY>
void Position::generate(MoveList& list) const {
  const Color us = side, them = ~side;
  const Bitboard occ = occupied(), empty = ~occ, enemies = colors[them];
  const Square k = king(us);

  if (popcount(checkers) < 2) {
    // In check, every other piece must take the checker or step in between.
    const Bitboard evade = checkers ? checkers | BETWEEN[k][lsb(checkers)] : ~0ULL;
    const Bitboard targets = evade & (NOISY ? enemies : empty);

    const int up = us == WHITE ? 8 : -8;
    const Bitboard pawns = pieces(us, PAWN);
    const Bitboard seventh = us == WHITE ? RANK_1 << 48 : RANK_1 << 8;
    const Bitboard third = us == WHITE ? RANK_1 << 16 : RANK_1 << 40;
    const auto push = [us](Bitboard b) { return us == WHITE ? b << 8 : b >> 8; };

    Bitboard promoting = push(pawns & seventh) & empty & evade;
    while (promoting) {
      const Square to = popLsb(promoting);
      if (NOISY) list.add(Move(to - up, to, Move::PROMOTION | 3));
      else
        for (PieceType t : {KNIGHT, ROOK, BISHOP}) list.add(Move(to - up, to, Move::PROMOTION | (t - KNIGHT)));
    }
    if (NOISY) {
      Bitboard takers = pawns;
      while (takers) {
        const Square from = popLsb(takers);
        Bitboard hits = PAWN_ATTACKS[us][from] & targets;
        while (hits) {
          const Square to = popLsb(hits);
          if (bit(from) & seventh)
            for (int t = 3; t >= 0; t--) list.add(Move(from, to, Move::PROMOTION | Move::CAPTURE | t));
          else list.add(Move(from, to, Move::CAPTURE));
        }
      }
      if (enPassant != NO_SQUARE) {
        Bitboard from = PAWN_ATTACKS[them][enPassant] & pawns;
        while (from) list.add(Move(popLsb(from), enPassant, Move::EN_PASSANT));
      }
    } else {
      const Bitboard one = push(pawns & ~seventh) & empty;
      Bitboard single = one & evade, twice = push(one & third) & empty & evade;
      while (single) {
        const Square to = popLsb(single);
        list.add(Move(to - up, to, Move::QUIET));
      }
      while (twice) {
        const Square to = popLsb(twice);
        list.add(Move(to - 2 * up, to, Move::DOUBLE_PUSH));
      }
    }

    for (PieceType t : {KNIGHT, BISHOP, ROOK, QUEEN}) {
      Bitboard from = pieces(us, t);
      while (from) {
        const Square s = popLsb(from);
        Bitboard to = of(t, s, occ) & targets;
        while (to) list.add(Move(s, popLsb(to), NOISY ? Move::CAPTURE : Move::QUIET));
      }
    }
  }

  Bitboard steps = KING_ATTACKS[k] & (NOISY ? enemies : empty);
  while (steps) list.add(Move(k, popLsb(steps), NOISY ? Move::CAPTURE : Move::QUIET));

  if (!NOISY && !checkers) {
    const uint8_t rights = us == WHITE ? castling : castling >> 2;
    const Bitboard path = us == WHITE ? 1ULL : 1ULL << 56;
    if ((rights & WHITE_SHORT) && !(occ & path * 0x60)) list.add(Move(k, k + 2, Move::SHORT));
    if ((rights & WHITE_LONG) && !(occ & path * 0x0E)) list.add(Move(k, k - 2, Move::LONG));
  }
}

void Position::generateNoisy(MoveList& list) const { generate<true>(list); }
void Position::generateQuiet(MoveList& list) const { generate<false>(list); }

void Position::generateLegal(MoveList& list) const {
  MoveList all;
  generateNoisy(all);
  generateQuiet(all);
  for (Move m : all)
    if (isLegal(m)) list.add(m);
}

bool Position::isLegalForKing(Move m) const {
  const Color us = side, them = ~side;
  const Square from = m.from(), to = m.to(), k = king(us);

  if (m.isEnPassant()) {
    // Two pawns leave the same rank at once: look at the board as it will be.
    const Square taken = to + (us == WHITE ? -8 : 8);
    const Bitboard occ = (occupied() ^ bit(from) ^ bit(taken)) | bit(to);
    return !(bishop(k, occ) & colors[them] & (types[BISHOP] | types[QUEEN])) &&
           !(rook(k, occ) & colors[them] & (types[ROOK] | types[QUEEN])) &&
           !(checkers & (types[KNIGHT] | types[PAWN]) & ~bit(taken));
  }
  if (from == k) {
    if (m.isCastle()) {
      const int step = to > from ? 1 : -1;
      for (Square s = from + step; s != to + step; s += step)
        if (isAttacked(s, them, occupied())) return false;
      return true;
    }
    return !isAttacked(to, them, occupied() ^ bit(k));
  }
  return !(pinned & bit(from)) || (LINE[k][from] & bit(to));
}

bool Position::isPseudoLegal(Move m) const {
  if (!m) return false;
  const uint8_t piece = at(m.from());
  if (piece == NO_PIECE || colorOf(piece) != side) return false;
  // Moves out of the ordinary and replies to a check are rare: look them up.
  if (checkers || m.isCastle() || m.isPromotion() || m.isEnPassant()) {
    MoveList list;
    if (m.isCapture() || (m.isPromotion() && m.promotion() == QUEEN)) generateNoisy(list);
    else generateQuiet(list);
    for (Move x : list)
      if (x == m) return true;
    return false;
  }
  if (typeOf(piece) == PAWN) {
    const int ahead = side == WHITE ? 8 : -8;
    if (bit(m.to()) & (0xFFULL << 56 | 0xFFULL)) return false;  // it would have to promote
    if (m.kind() == Move::CAPTURE) return PAWN_ATTACKS[side][m.from()] & colors[~side] & bit(m.to());
    if (occupied() & bit(m.to())) return false;
    if (m.kind() == Move::QUIET) return m.to() == m.from() + ahead;
    return m.kind() == Move::DOUBLE_PUSH && rankOf(m.from()) == (side == WHITE ? 1 : 6) && m.to() == m.from() + 2 * ahead && !(occupied() & bit(m.from() + ahead));
  }
  if (m.kind() != Move::QUIET && m.kind() != Move::CAPTURE) return false;
  const Bitboard goal = m.isCapture() ? colors[~side] : ~occupied();
  return of(typeOf(piece), m.from(), occupied()) & goal & bit(m.to());
}

Key Position::keyAfter(Move m) const {
  const uint8_t piece = at(m.from()), taken = at(m.to());
  Key k = key ^ ZOBRIST.side ^ ZOBRIST.piece[piece][m.from()] ^ ZOBRIST.piece[piece][m.to()];
  if (taken != NO_PIECE) k ^= ZOBRIST.piece[taken][m.to()];
  if (enPassant != NO_SQUARE) k ^= ZOBRIST.enPassant[fileOf(enPassant)];
  return k;
}

void Position::play(Move m) {
  const Color us = side;
  const Square from = m.from(), to = m.to();
  const uint8_t piece = at(from);

  halfmoves = typeOf(piece) == PAWN || m.isCapture() ? 0 : uint8_t(halfmoves < 200 ? halfmoves + 1 : 200);
  if (us == BLACK) fullmove++;
  if (enPassant != NO_SQUARE) key ^= ZOBRIST.enPassant[fileOf(enPassant)];
  enPassant = NO_SQUARE;

  if (m.isEnPassant()) remove(to + (us == WHITE ? -8 : 8));
  else if (m.isCapture()) remove(to);
  remove(from);
  put(m.isPromotion() ? makePiece(us, m.promotion()) : piece, to);

  if (m.isCastle()) {
    const bool isShort = m.kind() == Move::SHORT;
    const Square rookFrom = isShort ? from + 3 : from - 4, rookTo = isShort ? from + 1 : from - 1;
    remove(rookFrom);
    put(makePiece(us, ROOK), rookTo);
  }
  if (m.kind() == Move::DOUBLE_PUSH) {
    const Square behind = (from + to) / 2;
    if (PAWN_ATTACKS[us][behind] & pieces(~us, PAWN)) {
      enPassant = uint8_t(behind);
      key ^= ZOBRIST.enPassant[fileOf(behind)];
    }
  }
  const uint8_t left = castling & CASTLING_MASK[from] & CASTLING_MASK[to];
  if (left != castling) key ^= ZOBRIST.castling[castling] ^ ZOBRIST.castling[left];
  castling = left;

  side = ~us;
  key ^= ZOBRIST.side;
  refreshChecks();
}

void Position::pass() {
  if (enPassant != NO_SQUARE) key ^= ZOBRIST.enPassant[fileOf(enPassant)];
  enPassant = NO_SQUARE;
  if (halfmoves < 200) halfmoves++;
  side = ~side;
  key ^= ZOBRIST.side;
  refreshChecks();
}

// The two sides take in turns on one square, each with the cheapest man it has. Whoever
// is to take what stands there, worth `prize`, has to come out `need` ahead. If he
// does, the other faces the same question about the man that took: to be ahead by
// `prize - need + 1`, which is just enough to spoil it.
bool Position::exchangeAtLeast(Move m, int threshold, Bitboard theirPinned) const {
  if (m.isCastle()) return threshold <= 0;
  const Square from = m.from(), to = m.to(), emptied = m.isEnPassant() ? to ^ 8 : to;
  const int moved = EXCHANGE_VALUE[typeOf(at(from))];
  int prize = m.isPromotion() ? EXCHANGE_VALUE[m.promotion()] : moved;
  int need = EXCHANGE_VALUE[typeOf(at(emptied))] + prize - moved - threshold + 1;
  if (need <= 0) return false;
  if (need > prize) return true;

  Bitboard men = (occupied() & ~(bit(from) | bit(emptied))) | bit(to);
  Bitboard able = attackersTo(to, men) & men, held = theirPinned;
  // Who is pinned takes only along the line, and stands free when the piece that pins
  // him is the one that moves.
  for (Bitboard pinned = held; pinned;)
    if (const Square s = popLsb(pinned); LINE[king(~side)][s] & (bit(from) | bit(to))) held ^= bit(s);

  for (Color turn = ~side;; turn = ~turn) {
    const Bitboard mine = able & colors[turn] & ~held;
    if (!mine) return turn != side;
    int cheapest = PAWN;
    while (!(mine & types[cheapest])) cheapest++;
    // A king cannot take what is guarded, were it by someone pinned.
    if (cheapest == KING && able & colors[~turn]) return turn != side;
    need = prize - need + 1;
    prize = EXCHANGE_VALUE[cheapest];
    if (need > prize) return turn == side;
    // He leaves his square, and whoever looked through it on the same line can take next.
    const Square s = lsb(mine & types[cheapest]);
    men ^= bit(s);
    able ^= bit(s);
    if (const Bitboard line = LINE[to][s]) {
      const bool straight = fileOf(s) == fileOf(to) || rankOf(s) == rankOf(to);
      able |= line & men & (types[QUEEN] | types[straight ? ROOK : BISHOP]) & (straight ? rook(to, men) : bishop(to, men));
    }
  }
}

bool Position::insufficientMaterial() const {
  if (types[PAWN] | types[ROOK] | types[QUEEN]) return false;
  if (popcount(occupied()) <= 3) return true;
  // Only bishops, all on one colour.
  return !types[KNIGHT] && (!(types[BISHOP] & LIGHT_SQUARES) || !(types[BISHOP] & ~LIGHT_SQUARES));
}

FRYFISH_SMALL Move Position::parse(std::string_view text) const {
  MoveList list;
  generateLegal(list);
  for (Move m : list)
    if (m.uci() == text) return m;
  return {};
}

}  // namespace fry
