// Puts the scores of a quick look on the scale of a deep one. A teacher that
// looks at 2,000 positions is right about who is ahead, but shy about how much:
// the same teacher after a million says more when the advantage is real, above
// all with few pieces left. Measured on 8,448 positions asked both ways; above
// +480 it goes the other way, because our own search adds to a won game.
//   deepen OUT IN
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "sample.h"

constexpr double SCORES[] = {0, 60, 120, 185, 256, 350, 480, 700, 1000};
constexpr int LAST = std::size(SCORES) - 1;
// What to add at each of those scores, by how many men are left.
constexpr double ADDED[5][LAST + 1] = {
    {0, -5, 50, 90, 100, 90, 40, -50, -150},  // up to 9
    {0, 5, 26, 70, 90, 80, 25, -50, -150},    // 10-15
    {0, 0, 5, 45, 55, 50, 10, -50, -150},     // 16-21
    {0, 0, 2, 24, 40, 40, 0, -50, -150},      // 22-27
    {0, -2, -5, 2, 5, 20, 0, -50, -150},      // 28-32
};

int main(int argc, char** argv) {
  if (argc < 3) return std::puts("deepen OUT IN"), 1;
  std::FILE *out = std::fopen(argv[1], "wb"), *in = std::fopen(argv[2], "rb");
  if (!in || !out) return 1;
  std::vector<Sample> block(1 << 16);
  while (const size_t n = std::fread(block.data(), sizeof(Sample), block.size(), in)) {
    for (size_t i = 0; i < n; i++) {
      Sample& s = block[i];
      const int size = std::abs(s.score);
      if (size >= 3000) continue;  // a mate
      const double* added = ADDED[std::clamp((__builtin_popcountll(s.occupied) - 4) / 6, 0, 4)];
      int at = 0;
      while (at < LAST - 1 && SCORES[at + 1] < size) at++;
      const double part = std::min(1.0, (size - SCORES[at]) / (SCORES[at + 1] - SCORES[at]));
      const int score = int(std::lround(size + added[at] + (added[at + 1] - added[at]) * part));
      s.score = int16_t(s.score < 0 ? -score : score);
    }
    std::fwrite(block.data(), sizeof(Sample), n, out);
  }
  std::fclose(out);
}
