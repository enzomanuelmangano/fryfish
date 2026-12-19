// Puts the scores Lichess publishes on one teacher's scale, learnt from the
// part `label` gave to that teacher: for each number of men, what a published
// score is worth on average, in winning chances.
//   rescale OUT PUBLISHED LABELLED
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "sample.h"

static double chance(double score) { return 1 / (1 + std::exp(-score / 400)); }
static std::string keyOf(const Sample& s) { return std::string(reinterpret_cast<const char*>(&s), 24) + char(s.side); }

constexpr int EDGES[] = {0, 30, 70, 120, 180, 250, 330, 420, 520, 640, 800, 1000, 1400, 2200, 3001};
constexpr int BINS = std::size(EDGES) - 1, MEN = 8;

int main(int argc, char** argv) {
  if (argc < 4) return std::puts("rescale OUT PUBLISHED LABELLED"), 1;
  std::unordered_map<std::string, int> labels;
  Sample s;
  std::FILE* file = std::fopen(argv[3], "rb");
  while (std::fread(&s, sizeof s, 1, file)) labels[keyOf(s)] = s.score;
  std::fclose(file);

  double from[MEN][BINS] = {}, to[MEN][BINS] = {}, count[MEN][BINS] = {};
  const auto place = [](const Sample& q) { return (__builtin_popcountll(q.occupied) - 1) / 4; };
  file = std::fopen(argv[2], "rb");
  size_t found = 0;
  for (size_t i = 0; found < labels.size() && i < labels.size() * 2 + 100000 && std::fread(&s, sizeof s, 1, file); i++) {
    const auto it = labels.find(keyOf(s));
    if (it == labels.end()) continue;
    found++;
    const int size = std::abs(s.score), sign = s.score < 0 ? -1 : 1;
    const int bin = int(std::upper_bound(EDGES, EDGES + BINS + 1, size) - EDGES) - 1, m = place(s);
    from[m][bin] += size, to[m][bin] += chance(sign * it->second), count[m][bin]++;
  }
  std::printf("%zu pairs\n", found);
  for (int m = 0; m < MEN; m++) {
    double last = 0.5;
    for (int b = 0; b < BINS; b++) {
      if (count[m][b] < 30) {  // nobody to ask: as the place before
        from[m][b] = (EDGES[b] + EDGES[b + 1]) / 2.0, to[m][b] = last;
      } else from[m][b] /= count[m][b], to[m][b] /= count[m][b];
      last = to[m][b] = std::max(last, to[m][b]);
      std::printf("%.0f>%.0f ", from[m][b], 400 * std::log(to[m][b] / (1 - to[m][b])));
    }
    std::puts("");
  }

  std::rewind(file);
  std::FILE* out = std::fopen(argv[1], "wb");
  std::vector<Sample> block(1 << 16);
  while (const size_t n = std::fread(block.data(), sizeof(Sample), block.size(), file)) {
    for (size_t i = 0; i < n; i++) {
      Sample& q = block[i];
      const int size = std::abs(q.score), m = place(q);
      int b = 0;
      while (b < BINS - 1 && from[m][b] < size) b++;
      const double x0 = b ? from[m][b - 1] : 0, y0 = b ? to[m][b - 1] : 0.5;
      const double part = std::clamp((size - x0) / std::max(1.0, from[m][b] - x0), 0.0, 1.0);
      const double c = y0 + (to[m][b] - y0) * part;
      const int score = int(std::lround(400 * std::log(c / (1 - c))));
      q.score = int16_t(q.score < 0 ? -score : score);
    }
    std::fwrite(block.data(), sizeof(Sample), n, out);
  }
  std::fclose(out);
}
