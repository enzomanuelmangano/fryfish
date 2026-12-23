// The evaluation: a small neural network (docs/tools.md says who taught it).
//
// 768 inputs per point of view (piece, colour, square; the board mirrored so
// the king stands on the a–d side) → HIDDEN → squared clipped ReLU → one output
// chosen by how many pieces are left. What a piece is worth depends on where its
// king stands, so there are KINGS sets of inputs. The first layer is kept as a
// running sum that each move only touches in two to four rows.
#pragma once
#include <memory>

#include "pages.h"
#include "position.h"

namespace fry {

constexpr int HIDDEN = 512;
constexpr int OUTPUT_BUCKETS = 8;
constexpr int KINGS = 4;  // which one: `homeOf` in network.cpp

struct Network : InPages {
  // Fixed point: 1.0 is QA in the first layer, the most whose square fits 16
  // bits, and QB in the output layer, whose rounding costs the most: in 64ths
  // it lost an eighth of what the network knew. One output is SCALE centipawns.
  static constexpr int QA = 181;
  static constexpr int QB = 512;
  static constexpr int SCALE = 205;

  alignas(64) int16_t features[KINGS * 768][HIDDEN];
  int16_t bias[HIDDEN];
  int16_t output[OUTPUT_BUCKETS][2 * HIDDEN];
  int16_t outputBias[OUTPUT_BUCKETS];
};

// The network compiled in, unless a tool chose another. It travels packed, less
// than half its size: the first engine unpacks it, in a few milliseconds, the
// others share it, and it leaves the memory with the last of them.
std::shared_ptr<const Network> openNetwork();
void useNetwork(std::shared_ptr<const Network> other);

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

// Written by tools/embed.py, read by `openNetwork`.
extern const uint32_t PACKED_NETWORK[];

class Accumulators : public InPages {
 public:
  explicit Accumulators(std::shared_ptr<const Network> network) : network_(std::move(network)) {}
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
    bool kingChanged[2];  // the king went where other rows are read
  };
  // For each point of view and king side, the last board summed from scratch:
  // the next refresh only adds and removes the difference.
  struct alignas(64) Cached {
    int16_t values[HIDDEN];
    Bitboard pieces[12];
  };

  void update(const Position& p, Color view);
  void refresh(const Position& p, Color view);

  std::shared_ptr<const Network> network_;
  Entry entries_[MAX_PLY + 8];
  Cached cache_[2][2 * KINGS];
  int top_ = 0;
};

}  // namespace fry
