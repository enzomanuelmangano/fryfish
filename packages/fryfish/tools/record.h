// Tries every move at a few of the positions a search goes through, and writes down
// which ones cut and what the glance said of each. Only in the build of order.sh,
// where search.cpp includes it: it is what order.cpp learns from.
#pragma once
#include "tried.h"

namespace fry {

void Worker::record(int ply, int depth, int beta, Move tableMove) {
  static bool busy = false;
  static uint64_t luck = 88172645463325252ULL;
  if (busy || !recordTo || !ply || depth < 2 || depth > 9 || isMate(beta)) return;
  luck ^= luck << 13, luck ^= luck >> 7, luck ^= luck << 17;
  if ((luck >> 20) % uint64_t(RECORD_ONE_IN[depth])) return;
  const Position p = frames_[ply].position;
  MoveList legal;
  p.generateLegal(legal);
  if (legal.size < 2) return;
  busy = true;
  const Glance glance(p);
  const Color us = p.side;
  const int flip = us == WHITE ? 0 : 56;
  std::vector<Tried> all;
  for (const Move m : legal) {
    const Square from = m.from(), to = m.to();
    const PieceType t = typeOf(p.at(from)), taken = m.isEnPassant() ? PAWN : typeOf(p.at(to));
    const auto reach = [&](Square s, Bitboard occupied) { return t == PAWN ? attacks::PAWN_ATTACKS[us][s] : attacks::of(t, s, occupied); };
    const Bitboard before = reach(from, glance.all), after = reach(to, glance.all ^ bit(from));
    Tried r{uint8_t(t), uint8_t(from ^ flip), uint8_t(to ^ flip), uint8_t(taken), uint8_t(glance.danger(t, from, glance.once)), uint8_t(glance.danger(t, to, m.isCapture() ? glance.twice : glance.held(t))), 0, 0, 0, 0, 0, 0};
    const auto sign = [&](bool there, Tried::Sign s) { if (there) r.signs |= s; };
    sign(glance.checks[t] >> to & 1, Tried::CHECKS);
    sign(after & glance.dearer[t] & ~before, Tried::HITS_DEARER);
    sign(after & glance.loose, Tried::HITS_LOOSE);
    sign(after & glance.needy & ~bit(from), Tried::GUARDS);
    sign(after & glance.zone, Tried::NEAR_KING);
    sign(before & glance.zone, Tried::NEAR_KING_BEFORE);
    sign(m.isCastle(), Tried::CASTLES);
    sign(m.isPromotion() && !m.isNoisy(), Tried::UNDERPROMOTES);
    sign(m == frames_[ply].killer, Tried::KILLER);
    sign(m == tableMove, Tried::FROM_TABLE);
    sign(m.isNoisy(), Tried::NOISY);
    sign(m.isNoisy() && p.exchangeAtLeast(m, 1), Tried::WINS);
    sign(m.isNoisy() && !p.exchangeAtLeast(m, 0), Tried::LOSES);
    r.quiet = learned_.quiet[us][from][to];
    r.one = followsUp(ply, 1, p.at(from))[to], r.two = followsUp(ply, 2, p.at(from))[to], r.four = followsUp(ply, 4, p.at(from))[to];
    if (m.isNoisy()) r.capture = captureHistory(p, m);
    all.push_back(r);
  }
  for (int i = 0; i < legal.size && !stopped_; i++) {
    enter(ply, p.after(legal[i]), legal[i], false);
    frames_[ply + 1].killer = Move{};
    if (-search<NON_PV>(ply + 1, depth - 1 - (depth > 4), -beta, -beta + 1, false) >= beta) all[size_t(i)].signs |= Tried::CUTS;
    leave();
  }
  frames_[ply + 1].killer = Move{};
  const Node node{recordQuestion, uint8_t(depth), uint8_t(all.size())};
  if (!stopped_) std::fwrite(&node, sizeof node, 1, recordTo), std::fwrite(all.data(), sizeof(Tried), all.size(), recordTo);
  busy = false;
}

}  // namespace fry
