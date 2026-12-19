// Gives training positions one teacher's scores, all on the same scale: the ones
// Lichess publishes come from many versions of Stockfish, and a centipawn did
// not mean the same in all of them.
//   label OUT IN FIRST COUNT TEACHER NODES THREADS
// TEACHER is a UCI engine on this computer. Samples do not say who may still
// castle: a king and a rook at home are taken to be able to.
#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../cpp/position.h"
#include "sample.h"

using namespace fry;

static std::string fenOf(const Sample& s) {
  char board[64] = {};
  Bitboard b = s.occupied;
  for (int i = 0; b; i++) board[popLsb(b)] = "PNBRQKpnbrqk"[s.pieces[i / 2] >> (i % 2 * 4) & 15];
  std::string fen;
  for (int rank = 7; rank >= 0; rank--) {
    int empty = 0;
    for (int file = 0; file < 8; file++) {
      const char c = board[rank * 8 + file];
      if (!c) {
        empty++;
        continue;
      }
      if (empty) fen += char('0' + empty);
      empty = 0;
      fen += c;
    }
    if (empty) fen += char('0' + empty);
    if (rank) fen += '/';
  }
  std::string castles;
  if (board[4] == 'K' && board[7] == 'R') castles += 'K';
  if (board[4] == 'K' && board[0] == 'R') castles += 'Q';
  if (board[60] == 'k' && board[63] == 'r') castles += 'k';
  if (board[60] == 'k' && board[56] == 'r') castles += 'q';
  return fen + (s.side ? " b " : " w ") + (castles.empty() ? "-" : castles) + " - 0 1";
}

class Teacher {
 public:
  explicit Teacher(const char* path) {
    int in[2], out[2];
    if (pipe(in) || pipe(out)) std::exit(1);
    if (!fork()) {
      dup2(in[0], 0), dup2(out[1], 1);
      for (int fd : {in[0], in[1], out[0], out[1]}) close(fd);
      execl(path, path, nullptr);
      _exit(1);
    }
    close(in[0]), close(out[1]);
    to_ = fdopen(in[1], "w"), from_ = fdopen(out[0], "r");
    std::fputs("setoption name Hash value 4\n", to_);
  }
  // Centipawns for the side to move; false when it has nothing to say.
  bool judge(const std::string& fen, const char* nodes, int& score) {
    std::fprintf(to_, "position fen %s\ngo nodes %s\n", fen.c_str(), nodes);
    std::fflush(to_);
    char line[4096];
    bool found = false;
    while (std::fgets(line, sizeof line, from_)) {
      if (!std::strncmp(line, "bestmove", 8)) return found;
      if (const char* cp = std::strstr(line, "score cp ")) score = std::atoi(cp + 9), found = true;
      else if (const char* mate = std::strstr(line, "score mate ")) score = mate[11] == '-' ? -3000 : 3000, found = true;
    }
    std::exit(1);
  }

 private:
  std::FILE *to_, *from_;
};

int main(int argc, char** argv) {
  if (argc < 8) return std::puts("label OUT IN FIRST COUNT TEACHER NODES THREADS"), 1;
  signal(SIGPIPE, SIG_IGN);
  std::FILE* in = std::fopen(argv[2], "rb");
  if (!in) return 1;
  fseeko(in, off_t(std::atof(argv[3])) * off_t(sizeof(Sample)), SEEK_SET);
  std::FILE* out = std::fopen(argv[1], "ab");
  const uint64_t count = uint64_t(std::atof(argv[4]));
  uint64_t taken = 0;
  std::atomic<uint64_t> written{0};
  std::mutex mutex;
  std::vector<std::thread> threads;
  for (int t = 0; t < std::atoi(argv[7]); t++) {
    auto* teacher = new Teacher(argv[5]);
    threads.emplace_back([&, teacher] {
      std::vector<Sample> block(256), done;
      while (true) {
        size_t n;
        {
          std::lock_guard lock(mutex);
          n = taken < count ? std::fread(block.data(), sizeof(Sample), block.size(), in) : 0;
          taken += n;
        }
        if (!n) return;
        done.clear();
        for (size_t i = 0; i < n; i++) {
          int score;
          if (!teacher->judge(fenOf(block[i]), argv[6], score)) continue;
          Sample s = block[i];
          s.score = int16_t(std::clamp(s.side ? -score : score, -3000, 3000));
          done.push_back(s);
        }
        std::lock_guard lock(mutex);
        std::fwrite(done.data(), sizeof(Sample), done.size(), out);
        const uint64_t before = written.fetch_add(done.size());
        if (before / 100000 != (before + done.size()) / 100000) std::fprintf(stderr, "%.1fM\n", double(before + done.size()) / 1e6), std::fflush(out);
      }
    });
  }
  for (auto& thread : threads) thread.join();
  std::fclose(out);
}
