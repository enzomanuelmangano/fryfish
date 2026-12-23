// Takes training boards out of games people played: quiet ones, from the seventh
// move on, one in EVERY, so that a game says something new each time.
//   zstdcat lichess_db_standard_rated_2024-05.pgn.zst | boards OUT.bin EVERY THREADS
// Every game has its moves on one line, as in the files of database.lichess.org
// (CC0). Nobody has judged the boards yet: that is for `label`.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "pack.h"

using namespace fry;

constexpr int OPENING = 12;  // half moves many games share

// The next megabytes of whole games. False when there are none left.
static bool take(std::string& games) {
  constexpr size_t BLOCK = 1 << 22;
  static std::mutex mutex;
  static std::string rest;
  std::lock_guard lock(mutex);
  games = std::move(rest), rest.clear();
  const size_t had = games.size();
  games.resize(had + BLOCK);
  const size_t read = std::fread(&games[had], 1, BLOCK, stdin);
  games.resize(had + read);
  if (read == BLOCK) {
    const size_t last = games.rfind("\n[Event ") + 1;
    rest = games.substr(last), games.resize(last);
  }
  return !games.empty();
}

static PieceType pieceOf(char letter) {
  const size_t at = std::string_view("PNBRQK").find(letter);
  return at == std::string_view::npos ? PAWN : PieceType(at);
}

// The legal move a game writes as Nbxd7+, e8=Q or O-O. An empty one when there is none.
static Move moveOf(const Position& p, std::string_view text) {
  while (!text.empty() && std::strchr("+#!?", text.back())) text.remove_suffix(1);
  MoveList list;
  p.generateNoisy(list), p.generateQuiet(list);
  if (text == "O-O" || text == "O-O-O") {
    for (Move m : list)
      if (m.kind() == (text.size() == 3 ? Move::SHORT : Move::LONG) && p.isLegal(m)) return m;
    return {};
  }
  PieceType becomes = NO_TYPE;
  if (text.size() > 2 && text[text.size() - 2] == '=') becomes = pieceOf(text.back()), text.remove_suffix(2);
  if (text.size() < 2) return {};
  const PieceType piece = pieceOf(text[0]);
  const Square to = text[text.size() - 2] - 'a' + 8 * (text.back() - '1');
  text.remove_suffix(2);
  if (piece != PAWN) text.remove_prefix(1);
  for (Move m : list) {
    if (m.to() != to || m.isCastle() || typeOf(p.at(m.from())) != piece || (m.isPromotion() ? m.promotion() : NO_TYPE) != becomes) continue;
    // What is left says which of two pieces it was: its file, its rank or both.
    const char file = char('a' + fileOf(m.from())), rank = char('1' + rankOf(m.from()));
    if (std::all_of(text.begin(), text.end(), [&](char c) { return c == 'x' || c == file || c == rank; }) && p.isLegal(m)) return m;
  }
  return {};
}

static void read(std::string_view games, uint64_t every, std::mt19937_64& random, std::vector<Sample>& found) {
  const auto cut = [](std::string_view& text, char at) {
    const size_t end = std::min(text.find(at), text.size());
    const std::string_view first = text.substr(0, end);
    text.remove_prefix(std::min(end + 1, text.size()));
    return first;
  };
  Position start;
  start.setFen(Position::START);
  int result = -1;
  while (!games.empty()) {
    std::string_view line = cut(games, '\n');
    if (line.starts_with("[Result \"")) result = line.starts_with("[Result \"1-0") ? 2 : line.starts_with("[Result \"0-1") ? 0 : line.starts_with("[Result \"1/2") ? 1 : -1;
    if (!line.starts_with("1.") || result < 0) continue;
    Position p = start;
    for (int ply = 0; !line.empty();) {
      const std::string_view word = cut(line, line[0] == '{' ? '}' : ' ');
      if (word.empty() || word[0] == '{' || (word[0] >= '0' && word[0] <= '9')) continue;
      const Move m = moveOf(p, word);
      if (!m) break;
      if (++ply > OPENING && random() % every == 0 && !m.isCapture() && !m.isPromotion() && !p.inCheck() && popcount(p.occupied()) > 2) {
        found.push_back(pack(p, 0));
        found.back().result = uint8_t(result);
      }
      p = p.after(m);
    }
  }
}

int main(int argc, char** argv) {
  if (argc < 4) return std::puts("zstdcat GAMES.pgn.zst | boards OUT EVERY THREADS"), 1;
  attacks::init();
  std::FILE* out = std::fopen(argv[1], "wb");
  if (!out) return 1;
  const uint64_t every = std::max(1ull, std::strtoull(argv[2], nullptr, 10));
  std::vector<std::thread> threads;
  for (int t = 0; t < std::atoi(argv[3]); t++)
    threads.emplace_back([=] {
      std::mt19937_64 random(uint64_t(t) + 1);
      std::vector<Sample> found;
      for (std::string games; take(games); found.clear()) {
        read(games, every, random, found);
        std::fwrite(found.data(), sizeof(Sample), found.size(), out);  // one at a time by itself
      }
    });
  for (auto& thread : threads) thread.join();
  std::fclose(out);
}
