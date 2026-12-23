// What a recorded search says of the moves of a position: written by record.h, read by
// order.cpp.
#pragma once
#include <cstdint>
#include <cstdio>

namespace fry {

// A move that was tried: the signs of order-numbers.h, one by one.
struct Tried {
  enum Sign : uint16_t { CHECKS = 1, HITS_DEARER = 2, HITS_LOOSE = 4, GUARDS = 8, NEAR_KING = 16, NEAR_KING_BEFORE = 32, CASTLES = 64, UNDERPROMOTES = 128, KILLER = 256, FROM_TABLE = 512, NOISY = 1024, WINS = 2048, LOSES = 4096, CUTS = 8192 };
  uint8_t piece, from, to, taken, leaves, enters;
  uint16_t signs;
  int16_t quiet, one, two, four, capture;
};
struct Node {
  uint32_t question;  // the ones of the same question are alike: they are kept together
  uint8_t depth, moves;
};

inline std::FILE* recordTo = nullptr;
inline uint32_t recordQuestion = 0;
// One position in so many is looked at: there are far more of the shallow ones.
constexpr int RECORD_ONE_IN[] = {0, 0, 900, 700, 450, 300, 200, 130, 90, 60};

}  // namespace fry
