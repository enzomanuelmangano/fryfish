// The evaluation: a small neural network trained on the engine's own games.
//
// 768 inputs per point of view (piece, colour, square; the board mirrored so
// the king stands on the a–d side) → HIDDEN → squared clipped ReLU → one output
// chosen by how many pieces are left. The first layer is kept as a running sum
// that each move only touches in two to four rows.
#pragma once
#include "position.h"

namespace fry {

#ifndef FRYFISH_HIDDEN
#define FRYFISH_HIDDEN 256
#endif
constexpr int HIDDEN = FRYFISH_HIDDEN;
constexpr int OUTPUT_BUCKETS = 8;

struct Network {
  // Fixed point: 1.0 is QA in the first layer, QB in the output layer.
  static constexpr int QA = 255;
  static constexpr int QB = 64;
  static constexpr int SCALE = 400;

  alignas(64) int16_t features[768][HIDDEN];
  int16_t bias[HIDDEN];
  int16_t output[OUTPUT_BUCKETS][2 * HIDDEN];
  int16_t outputBias[OUTPUT_BUCKETS];
};

// The network in use: the one compiled in, unless a tool loads another.
extern const Network* network;

// The pieces a move took off and put on the board.
struct Change {
  struct Item {
    uint8_t piece;
    uint8_t square;
  };
  Item added[2], removed[2];
  uint8_t addedCount = 0, removedCount = 0;

  static Change of(const Position& before, Move m);
};

class Accumulators {
 public:
  void reset(const Position& root);
  void push(const Position& before, const Position& after, Move m);
  void pushNull();
  void pop() { top_--; }

  // Centipawns for the side to move. `p` is the position on top of the stack.
  int evaluate(const Position& p);

 private:
  struct alignas(64) Entry {
    int16_t values[2][HIDDEN];
    Change change;
    bool ready[2];
    bool mirrorChanged[2];
  };
  // For each point of view and king side, the last board summed from scratch:
  // the next refresh only adds and removes the difference.
  struct alignas(64) Cached {
    int16_t values[HIDDEN];
    Bitboard pieces[12];
  };

  void update(const Position& p, Color view);
  void refresh(const Position& p, Color view);

  Entry entries_[MAX_PLY + 8];
  Cached cache_[2][2];
  int top_ = 0;
};

}  // namespace fry
