#include "player.h"
#include "people.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace fry {

namespace {

// In the first moves he plays what he likes among what is good, or two games were the same.
constexpr int OPENING_PLIES = 10;
constexpr double OPENING_WHIM = 1, OPENING_CARE = 20;

// A move fifty times less likely than the first is nobody's.
constexpr int FAR_FETCHED = 4006;  // log(50) in 1024ths
constexpr double BACK_AGAIN = 2;
constexpr int AHEAD = 100;
// A stalemate thrown to a lost side: `people()` cannot see one, and gives it to everybody
// alike. In their games people learn it late: up to 900 they do it as often as it says,
// then ever less (docs/engine.md, Levels).
constexpr double STALEMATES_UP_TO = 900, LEARNT_IN = 300;
// How to mate a king left alone is learnt as well, by steps nobody plays without knowing
// them. What a pawn lost weighs then, at least: nothing up to a rating, `KNOWN` a while on.
constexpr double MATES_FROM = 800, KNOWN_IN = 500, KNOWN = 0.05;
constexpr size_t MOST_THOUGHTS = 12;

// Pawns, as they are felt: the tenth one lost weighs less than the first. Not against
// a king alone: he knows what to do there, and every step of it counts.
double felt(int score, bool kingAlone) {
  const double pawns = double(score) / 100;
  return kingAlone ? pawns * 10 : pawns / (1 + std::abs(pawns) / 8);
}

bool isStalemate(const Position& p) {
  if (p.inCheck()) return false;
  MoveList legal;
  p.generateLegal(legal);
  return !legal.size;
}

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
  return {mix(a.rating, b.rating), mix(a.care, b.care), uint64_t(std::llround(std::exp(mix(std::log(double(a.nodes)), std::log(double(b.nodes)))))), mix(a.whim, b.whim)};
}

FRYFISH_SMALL std::optional<Game> Game::from(std::string_view fen, const std::vector<std::string>& moves) {
  attacks::init();
  Game g;
  if (!g.position.setFen(fen)) return std::nullopt;
  for (const std::string& text : moves) {
    const Move m = g.position.parse(text);
    if (!m) return std::nullopt;
    g.play(m);
  }
  return g;
}

FRYFISH_SMALL Choice Player::choose(const Game& game, const Style& style, uint64_t seed, int64_t hardMs) {
  const auto began = std::chrono::steady_clock::now();
  const auto spent = [&] { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count(); };
  const Position& p = game.position;
  // A move of a level ends any series.
  analysed_.clear();
  series_.clear();
  MoveList legal;
  p.generateLegal(legal);
  if (!legal.size) return {};
  const bool opening = game.plies < OPENING_PLIES;
  const double whim = opening ? std::max(style.whim, OPENING_WHIM) : style.whim;
  const bool kingAlone = popcount(p.colors[~p.side]) == 1;
  const double knows = kingAlone ? KNOWN * std::clamp((style.rating - MATES_FROM) / KNOWN_IN, 0.0, 1.0) : 0;
  const double care = std::max(opening ? std::min(style.care, OPENING_CARE) : style.care, knows);

  // What comes to his mind.
  Glimpse glimpses[256];
  Glimpse::of(p, legal, *eyes_, glimpses);
  int drawn[256];
  people().ask(Sight::of(p, game.last, game.before), p, legal, glimpses, int(std::lround(style.rating)), drawn);
  const int most = *std::max_element(drawn, drawn + legal.size);
  eyes_->reset(p);
  const int atGlance = eyes_->evaluate(p);
  const bool isAhead = atGlance > AHEAD;
  struct Thought {
    Move move;
    double worth;
    int score;
    bool stalemates;
  };
  std::vector<Thought> mind;
  for (int i = 0; i < legal.size; i++)
    if (drawn[i] > most - FAR_FETCHED) {
      // Who is ahead does not go back where he was: a weak player would go round in circles for ever.
      const Position after = p.after(legal[i]);
      const bool again = std::find(game.played.begin(), game.played.end(), after.key) != game.played.end();
      double worth = double(drawn[i]) / People::ONE - (again ? isAhead ? 100 : BACK_AGAIN : 0);
      const bool stalemates = isAhead && isStalemate(after);
      if (stalemates) worth -= std::max(0.0, style.rating - STALEMATES_UP_TO) / LEARNT_IN;
      mind.push_back({legal[i], worth, atGlance, stalemates});
    }
  // Never two alike: which one a library leaves first would be another move.
  std::sort(mind.begin(), mind.end(), [](const Thought& a, const Thought& b) { return a.worth != b.worth ? a.worth > b.worth : a.move.raw < b.move.raw; });
  if (mind.size() > MOST_THOUGHTS) mind.resize(MOST_THOUGHTS);

  Choice choice;
  if (care > 0) {
    // What he finds by looking, were it a move that comes to nobody's mind…
    // What an earlier question left behind would make the answer depend on it.
    engine_.clear(style.nodes);
    Limits limits;
    // Half for each look, or the second, which weighs what came to his mind, would see nothing.
    limits.hardMs = hardMs == INT64_MAX ? hardMs : std::max<int64_t>(1, (hardMs - spent()) / (whim > 0 ? 2 : 1));
    limits.softNodes = style.nodes;
    limits.hardNodes = style.nodes * 3;
    Result r = engine_.search(p, game.played, limits);
    choice = {r.best(), r.score, r.depth, r.nodes};
    if (whim <= 0) mind = {{r.best(), 0, r.score, false}};
    const auto isBest = [&](const Thought& t) { return t.move == choice.move; };
    if (std::none_of(mind.begin(), mind.end(), isBest)) {
      const auto at = std::find(legal.begin(), legal.end(), choice.move) - legal.begin();
      mind.push_back({choice.move, double(drawn[at]) / People::ONE, 0, false});
    }
    // …and what he then sees of those that came to it.
    if (mind.size() > 1) {
      limits.lines = int(mind.size());
      for (const Thought& t : mind) limits.among.push_back(t.move);
      if (hardMs != INT64_MAX) limits.hardMs = std::max<int64_t>(1, hardMs - spent());
      r = engine_.search(p, game.played, limits);
      int worst = r.score;
      for (const Line& line : r.others) worst = std::min(worst, line.score);
      for (Thought& t : mind) {
        t.score = t.move == r.best() ? r.score : worst;
        for (const Line& line : r.others)
          if (!line.moves.empty() && line.moves[0] == t.move) t.score = line.score;
        // Who knows the way to mate may still not see a stalemate on it.
        t.worth -= (t.stalemates ? style.care : care) * (felt(r.score, kingAlone) - felt(t.score, kingAlone));
      }
      choice.nodes += r.nodes;
    } else {
      mind[0].score = r.score;  // the one that came to his mind is the one he found
    }
  }

  // The move number too: a whim in a position is not a whim there for ever.
  seed = shuffled(shuffled(seed) ^ p.key ^ uint64_t(game.plies));
  double best = -1e9;
  for (const Thought& t : mind) {
    const double luck = (double(shuffled(seed ^ t.move.raw) >> 11) + 0.5) / 9007199254740992.0;
    const double worth = t.worth - whim * std::log(-std::log(luck));
    if (worth > best) best = worth, choice.move = t.move, choice.score = t.score;
  }
  choice.score = shown(choice.score, popcount(p.occupied()));
  choice.ms = spent();
  return choice;
}

}  // namespace fry
