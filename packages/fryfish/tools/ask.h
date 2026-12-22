// Asks any UCI engine, in a process of its own: what the tools that compare
// engines share.
#pragma once
#include <fcntl.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#include "spent.h"

// A mate is ±(MATE - moves), so that a faster one is worth more.
constexpr int MATE = 100000;
inline bool isMateScore(int score) { return score > MATE - 1000 || score < 1000 - MATE; }

struct Seen {
  int score = 0;  // centipawns for the side to move
  std::vector<std::string> moves;
};
struct Answer {
  std::string fen;
  uint64_t nodes = 0;
  std::vector<Seen> lines;
  std::string best;
};

inline std::vector<std::string> words(const std::string& text) {
  std::istringstream in(text);
  std::vector<std::string> out;
  for (std::string w; in >> w;) out.push_back(w);
  return out;
}

class Uci {
 public:
  explicit Uci(const std::string& path) {
    int in[2], out[2];
    if (pipe(in) || pipe(out)) std::exit(1);
    pid_ = fork();
    if (!pid_) {
      dup2(in[0], 0), dup2(out[1], 1);
      for (int fd : {in[0], in[1], out[0], out[1]}) close(fd);
      execl(path.c_str(), path.c_str(), nullptr);
      _exit(1);
    }
    close(in[0]), close(out[1]);
    // Or the engines started later would hold them open, and outlive the tool.
    for (int fd : {in[1], out[0]}) fcntl(fd, F_SETFD, FD_CLOEXEC);
    to_ = fdopen(in[1], "w"), from_ = fdopen(out[0], "r");
  }
  ~Uci() {
    say("quit");
    std::fclose(to_), std::fclose(from_);
  }
  Uci(const Uci&) = delete;
  Uci& operator=(const Uci&) = delete;

  void say(const std::string& text) { std::fprintf(to_, "%s\n", text.c_str()), std::fflush(to_); }
  // Its next line, without the end.
  std::string hear() {
    char line[8192];
    if (!std::fgets(line, sizeof line, from_)) std::fprintf(stderr, "the engine died\n"), std::exit(1);
    line[std::strcspn(line, "\r\n")] = 0;
    return line;
  }
  // `position` is what follows that word: "fen ... moves ...".
  Answer ask(const std::string& position, const std::string& how) {
    Answer a;
    say("position " + position + "\ngo " + how);
    char line[8192];
    while (std::fgets(line, sizeof line, from_)) {
      const auto w = words(line);
      if (w.empty()) continue;
      if (w[0] == "bestmove") {
        if (w.size() > 1) a.best = w[1];
        return a;
      }
      size_t rank = 1;
      Seen seen;
      bool bound = false, scored = false;
      for (size_t i = 0; i + 1 < w.size(); i++) {
        if (w[i] == "multipv") rank = size_t(std::atoi(w[i + 1].c_str()));
        if (w[i] == "nodes") a.nodes = std::strtoull(w[i + 1].c_str(), nullptr, 10);
        if (w[i] == "upperbound" || w[i] == "lowerbound") bound = true;
        if (w[i] == "score" && i + 2 < w.size()) {
          const int v = std::atoi(w[i + 2].c_str());
          seen.score = w[i + 1] == "cp" ? v : v > 0 ? MATE - v : -MATE - v;
          scored = true;
        }
        if (w[i] == "pv") {
          seen.moves.assign(w.begin() + long(i) + 1, w.end());
          break;
        }
      }
      if (!scored || bound || !rank || rank > 500) continue;
      if (a.lines.size() < rank) a.lines.resize(rank);
      if (seen.moves.empty() && !a.lines[rank - 1].moves.empty()) continue;
      a.lines[rank - 1] = std::move(seen);
    }
    std::fprintf(stderr, "the engine died on: %s\n", position.c_str());
    std::exit(1);
  }
  Spent spent() const { return spentBy(pid_); }

 private:
  pid_t pid_;
  std::FILE *to_, *from_;
};
