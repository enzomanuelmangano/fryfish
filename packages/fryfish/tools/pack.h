// A position as a training board, with the score the side to move sees.
#pragma once
#include "../cpp/position.h"
#include "sample.h"

inline Sample pack(const fry::Position& p, int score) {
  Sample s{};
  s.occupied = p.occupied();
  fry::Bitboard b = s.occupied;
  for (int i = 0; b; i++) s.pieces[i / 2] |= uint8_t(p.at(fry::popLsb(b)) << (i % 2 * 4));
  s.score = int16_t(p.side == fry::WHITE ? score : -score);
  s.side = p.side;
  return s;
}
