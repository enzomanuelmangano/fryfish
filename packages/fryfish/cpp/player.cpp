#include "player.h"

#include <algorithm>
#include <cmath>

namespace fry {

namespace {

// In the first moves he is never quite sure, so that two games are not the same.
constexpr int OPENING_PLIES = 10;
constexpr int OPENING_BLUR = 10;

// What each level was measured to need (docs/tools.md): one row
// every 100 points from MIN_LEVEL.
constexpr Style STYLES[] = {
#include "levels.h"
};
static_assert(std::size(STYLES) == (MAX_LEVEL - MIN_LEVEL) / 100 + 1);

// splitmix64, for the choices that are not about a position.
uint64_t shuffled(uint64_t x) {
  x += 0x9E3779B97F4A7C15ULL;
  x = (x ^ x >> 30) * 0xBF58476D1CE4E5B9ULL;
  x = (x ^ x >> 27) * 0x94D049BB133111EBULL;
  return x ^ x >> 31;
}

}  // namespace

FRYFISH_SMALL Style styleOf(int level) {
  const double at = double(std::clamp(level, MIN_LEVEL, MAX_LEVEL) - MIN_LEVEL) / 100;
  const size_t below = size_t(at), above = std::min(below + 1, std::size(STYLES) - 1);
  const double t = at - double(below);
  const Style &a = STYLES[below], &b = STYLES[above];
  const auto mix = [t](double x, double y) { return x + (y - x) * t; };
  return {mix(a.careless, b.careless), mix(a.blur, b.blur), uint64_t(std::llround(std::exp(mix(std::log(double(a.nodes)), std::log(double(b.nodes))))))};
}

FRYFISH_SMALL std::optional<Game> Game::from(std::string_view fen, const std::vector<std::string>& moves) {
  attacks::init();
  Game g;
  if (!g.position.setFen(fen)) return std::nullopt;
  for (const std::string& text : moves) {
    const Move m = g.position.parse(text);
    if (!m) return std::nullopt;
    g.played.push_back(g.position.key);
    g.position = g.position.after(m);
    g.plies++;
  }
  return g;
}

FRYFISH_SMALL Choice Player::choose(const Game& game, const Style& style, uint64_t seed, int64_t hardMs) {
  const Position& p = game.position;
  // A move of a level ends any series, a careless one too.
  analysed_.clear();
  series_.clear();
  const int blur = std::max(int(std::lround(style.blur)), game.plies < OPENING_PLIES ? OPENING_BLUR : 0);
  seed = shuffled(seed);
  // The move number too: careless once in a position is not careless there for ever.
  const double luck = double(shuffled(seed ^ p.key ^ uint64_t(game.plies)) >> 11) / 9007199254740992.0;
  if (luck < style.careless) return glance(game, blur, seed);

  // What an earlier question left behind would make the answer depend on it.
  engine_.clear(style.nodes);
  Limits limits;
  limits.hardMs = hardMs;
  limits.softNodes = style.nodes;
  limits.hardNodes = style.nodes * 3;
  limits.blur = blur;
  limits.seed = seed;
  const Result r = engine_.search(p, game.played, limits);
  return {r.best(), shown(r.score, popcount(p.occupied())), r.depth, r.nodes, r.ms};
}

// The board after each of his moves, and not a move further.
FRYFISH_SMALL Choice Player::glance(const Game& game, int blur, uint64_t seed) {
  const Position& p = game.position;
  MoveList legal;
  p.generateLegal(legal);
  Choice choice;
  choice.score = -INFINITE_SCORE;
  for (Move m : legal) {
    const Position next = p.after(m);
    MoveList replies;
    next.generateLegal(replies);
    int score;
    if (!replies.size) {
      score = next.inCheck() ? MATE_SCORE - 1 : 0;
    } else if (std::find(game.played.begin(), game.played.end(), next.key) != game.played.end()) {
      score = 0;  // going round in circles is a draw, even a queen up
    } else {
      glance_->reset(next);
      score = -blurred(glance_->evaluate(next), next.key, blur, seed);
    }
    if (score > choice.score) choice.move = m, choice.score = score;
  }
  if (!choice.move) return {};
  choice.score = shown(choice.score, popcount(p.occupied()));
  choice.depth = 1;
  choice.nodes = uint64_t(legal.size);
  return choice;
}

}  // namespace fry
