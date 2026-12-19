// One training position, 32 bytes: the board, what the search thought of it and
// how the game ended. Scores and results are White's.
#pragma once
#include <cstdint>

struct Sample {
  uint64_t occupied;
  uint8_t pieces[16];  // two per byte, in square order
  int16_t score;
  uint8_t result;  // 0 lost, 1 drawn, 2 won
  uint8_t side;
  uint8_t padding[4];
};
static_assert(sizeof(Sample) == 32);
