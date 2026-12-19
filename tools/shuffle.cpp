// Puts training positions in random order, so train can read them straight
// through: picking at random from a file bigger than the memory is too slow.
//   shuffle out.bin in.bin...
#include <algorithm>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "sample.h"

int main(int argc, char** argv) {
  if (argc < 3) return 1;
  constexpr int PILES = 32;
  std::mt19937_64 random(9);
  std::vector<std::FILE*> piles;
  const std::string name = argv[1];
  for (int i = 0; i < PILES; i++) piles.push_back(std::fopen((name + "." + std::to_string(i)).c_str(), "w+b"));
  std::vector<Sample> block(1 << 16);
  for (int i = 2; i < argc; i++) {
    std::FILE* in = std::fopen(argv[i], "rb");
    if (!in) return std::printf("cannot read %s\n", argv[i]), 1;
    while (const size_t n = std::fread(block.data(), sizeof(Sample), block.size(), in))
      for (size_t k = 0; k < n; k++) std::fwrite(&block[k], sizeof(Sample), 1, piles[random() % PILES]);
    std::fclose(in);
  }
  std::FILE* out = std::fopen(argv[1], "wb");
  for (int i = 0; i < PILES; i++) {
    std::vector<Sample> all(size_t(std::ftell(piles[size_t(i)])) / sizeof(Sample));
    std::rewind(piles[size_t(i)]);
    if (std::fread(all.data(), sizeof(Sample), all.size(), piles[size_t(i)]) != all.size()) return 1;
    std::shuffle(all.begin(), all.end(), random);
    std::fwrite(all.data(), sizeof(Sample), all.size(), out);
    std::fclose(piles[size_t(i)]);
    std::remove((name + "." + std::to_string(i)).c_str());
  }
  std::fclose(out);
}
