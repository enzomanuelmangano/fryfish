// Reads the games of database.lichess.org (CC0), as they come out of zstdcat.
#pragma once
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>

#include "../cpp/position.h"

using namespace fry;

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

// The text up to `at`, which leaves `text` with what comes after.
static std::string_view cut(std::string_view& text, char at) {
  const size_t end = std::min(text.find(at), text.size());
  const std::string_view first = text.substr(0, end);
  text.remove_prefix(std::min(end + 1, text.size()));
  return first;
}
