// Turns the positions Lichess publishes with their evaluations (CC0,
// database.lichess.org, lichess_db_eval.jsonl.zst) into training positions.
//   zstd -dc evals.jsonl.zst | convert out.bin max(M) [only one line in N]
// Each line of an evaluation also judges the board after its first move: good
// moves and bad ones, which is what an analysis is asked about.
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
#include <algorithm>
#include <cstdlib>

#include "../cpp/core/position.h"
#include "../cpp/core/attacks.h"
#include "sample.h"

using namespace fry;

static Sample pack(const Position& p, int white) {
  Sample s{};
  s.occupied = p.occupied();
  Bitboard b = s.occupied;
  for (int i = 0; b; i++) s.pieces[i / 2] |= uint8_t(p.at(popLsb(b)) << (i % 2 * 4));
  s.score = int16_t(std::clamp(white, -3000, 3000));
  s.side = p.side;
  s.result = 1;  // not known: train with a result weight of 0
  return s;
}

static std::string_view word(std::string_view& line) {
  while (!line.empty() && line[0] == ' ') line.remove_prefix(1);
  const size_t end = std::min(line.find(' '), line.size());
  const std::string_view w = line.substr(0, end);
  line.remove_prefix(end);
  return w;
}

int main(int argc, char** argv) {
  if (argc < 3) return 1;
  attacks::init();
  std::FILE* out = std::fopen(argv[1], "ab");
  const uint64_t max = uint64_t(std::atof(argv[2]) * 1e6);
  const uint64_t every = argc > 3 ? std::strtoull(argv[3], nullptr, 10) : 1;
  uint64_t lines = 0, written = 0, kept = 0;
  std::vector<char> buffer(1 << 20);
  while (written < max && std::fgets(buffer.data(), int(buffer.size()), stdin)) {
    if (lines++ % every) continue;
    const std::string_view line(buffer.data());
    const size_t f = line.find("\"fen\":\"");
    if (f == line.npos) continue;
    const std::string fen = std::string(line.substr(f + 7, line.find('"', f + 7) - f - 7)) + " 0 1";
    Position p;
    if (!p.setFen(fen)) continue;
    kept++;
    // The evaluation with the most depth that has the most lines is worth the
    // most: the file puts the widest first, the deepest last. Take the first.
    size_t at = line.find("\"pvs\":[");
    const size_t end = line.find(']', at);
    bool first = true;
    while (at < end && written < max) {
      const size_t cp = line.find("\"cp\":", at), mate = line.find("\"mate\":", at), next = std::min(cp, mate);
      if (next >= end) break;
      int score = std::atoi(line.data() + next + (next == cp ? 5 : 7));
      if (next == mate) score = score > 0 ? 3000 : -3000;
      const size_t l = line.find("\"line\":\"", next);
      if (l >= end) break;
      const size_t stop = line.find('"', l + 8);
      std::string_view moves = line.substr(l + 8, stop - l - 8);
      at = stop;
      const Move a = p.parse(word(moves));
      if (!a) continue;
      if (first && !p.inCheck() && !a.isNoisy()) {
        const Sample s = pack(p, score);
        std::fwrite(&s, sizeof s, 1, out), written++;
      }
      first = false;
      const Position child = p.after(a);
      const Move b = child.parse(word(moves));
      if (!b || child.inCheck() || b.isNoisy()) continue;
      const Sample s = pack(child, score);
      std::fwrite(&s, sizeof s, 1, out), written++;
    }
    if (kept % 2000000 == 0) std::fprintf(stderr, "%.1fM read, %.1fM written\n", double(kept) / 1e6, double(written) / 1e6);
  }
  std::fclose(out);
  std::fprintf(stderr, "%.1fM read, %.1fM written\n", double(kept) / 1e6, double(written) / 1e6);
}
