// The networks travel packed: what the tools that embed them write, read back.
#pragma once
#include <cstdint>
#include <cstring>

namespace fry {

// Reads the numbers back. They come in groups: how many of a number's low bits
// are written as they are (15: the whole group is zero), then each number as
// the rest in unary and those bits. Signs are folded in: 0, -1, 1, -2, 2...
class Unpacker {
 public:
  explicit Unpacker(const uint32_t* packed) : next_(packed) {}
  void read(int16_t* out, int count) {
    const int low = int(bits(4));
    if (low == 15) return std::memset(out, 0, size_t(count) * sizeof *out), void();
    for (int i = 0; i < count; i++) {
      const uint32_t high = zeros(), folded = high << low | bits(low);
      out[i] = int16_t(folded & 1 ? -int(folded >> 1) - 1 : int(folded >> 1));
    }
  }

 private:
  uint32_t bits(int count) {
    if (ready_ < count) more();
    ready_ -= count;
    return uint32_t(window_ >> ready_) & ((1u << count) - 1);
  }
  // How many zeros come before the next one, which is read too.
  uint32_t zeros() {
    uint32_t count = 0;
    for (;; count += uint32_t(ready_), ready_ = 0, more()) {
      const uint64_t left = window_ & ((uint64_t(1) << ready_) - 1);
      if (!left) continue;
      const int after = 63 - __builtin_clzll(left);
      count += uint32_t(ready_ - 1 - after);
      ready_ = after;
      return count;
    }
  }
  void more() { window_ = window_ << 32 | *next_++, ready_ += 32; }
  const uint32_t* next_;
  uint64_t window_ = 0;
  int ready_ = 0;  // bits of the window not read yet
};

}  // namespace fry
