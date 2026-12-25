// What a position looks like to a person: what the network of `people.cpp` is
// shown of it, always from the side to move, as if he were White.
#pragma once
#include <vector>

#include "network.h"
#include "position.h"

namespace fry {

struct Sight {
  // One bit a square. His pieces, theirs, who attacks what, and what moved last.
  static constexpr int PLANES = 28;
  Bitboard planes[PLANES];

  // `theirs` is the move just played, `his` the one before: empty when unknown.
  static Sight of(const Position& p, Move theirs, Move his);
};

// What a legal move does at once: steps, not centipawns.
struct Glimpse {
  static constexpr int EXCHANGES = 9, DANGERS = 6;
  uint8_t exchange;  // what the pieces taken on its square are worth, 4: nothing
  uint8_t danger;    // the best they can take after it; the last step is a mate in one
  uint8_t check;     // 1: gives check, 2: mates
  uint8_t loss;      // on the board after it, against his best move: tens of centipawns

  static void of(const Position& p, const MoveList& legal, Accumulators& eyes, Glimpse* out);
};

// What a person of a rating plays: a small network taught by games people played
// (tools/people.py). Whole numbers only, so every device agrees.
struct People {
  static constexpr int CHANNELS = 32, BLOCKS = 3, WIDTH = 16, KNOTS = 11;
  static constexpr int LOWEST = 500, STEP = 200;  // ratings 500, 700 … 2500
  static constexpr int LOSSES = 10, LAYERS = 1 + 2 * BLOCKS;
  static constexpr int ONE = 1024;  // 1.0 in an answer

  // Weights in 64ths; what is added to a layer in 2048ths; the rest in 1024ths.
  int8_t enter[CHANNELS][9][Sight::PLANES];
  int8_t layers[2 * BLOCKS][CHANNELS][9][CHANNELS];
  int8_t start[WIDTH + 1][CHANNELS], to[WIDTH + 1][CHANNELS];
  int16_t bias[LAYERS][CHANNELS], startBias[WIDTH + 1], toBias[WIDTH + 1];
  int16_t places[64][CHANNELS], who[LAYERS][KNOTS][CHANNELS];
  int16_t exchange[KNOTS][Glimpse::EXCHANGES], danger[KNOTS][Glimpse::DANGERS], check[KNOTS][3], loss[KNOTS][LOSSES], becomes[KNOTS][5];

  // How much each legal move draws a person of this rating, as logarithms in 1024ths.
  void ask(const Sight& sight, const Position& p, const MoveList& legal, const Glimpse* glimpses, int rating, int* out) const;
};
const People& people();
// Its numbers: tools/embed-people.py.
extern const uint32_t PACKED_PEOPLE[];

}  // namespace fry
