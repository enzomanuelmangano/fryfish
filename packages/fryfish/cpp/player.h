// An opponent: the engine, held back to play at a given level.
#pragma once
#include <memory>
#include <optional>

#include "search.h"

namespace fry {

constexpr int MIN_LEVEL = 100;
constexpr int MAX_LEVEL = 3100;

// How a level plays. A weak player is not a random one: he misjudges what he
// sees, and at times does not look at the answer to his move. Each of the three
// moves his strength smoothly, which is what makes a level exact.
struct Style {
  // How often he only looks at the board after his own move, and not at the reply.
  double careless = 0;
  // How blurred his judgement is, in centipawns.
  double blur = 0;
  // How many positions he looks at before he decides.
  uint64_t nodes = 1;
};

Style styleOf(int level);

struct Game {
  Position position;
  std::vector<Key> played;  // keys of the positions before this one
  int plies = 0;

  // Nothing when the FEN or a move is not legal.
  static std::optional<Game> from(std::string_view fen, const std::vector<std::string>& moves);
};

struct Choice {
  Move move;  // empty when the game is over
  int score = 0;
  int depth = 0;
  uint64_t nodes = 0;
  int64_t ms = 0;
};

class Player {
 public:
  explicit Player(size_t megabytes = 16) : engine_(megabytes), glance_(new Accumulators(openNetwork())) {}

  // The same game, style and seed give the same move
  // (unless it is so slow that `hardMs` cuts it short).
  Choice choose(const Game& game, const Style& style, uint64_t seed, int64_t hardMs);
  // What he really thinks, held back by nothing. What he was asked before does not
  // matter, except that a question about some of the moves of the position he has
  // just analysed starts from what he learnt there, and costs little.
  Result analyse(const Game& game, Limits limits) {
    std::vector<Key> asked = game.played;
    asked.push_back(game.position.key);
    asked.push_back(Key(game.position.halfmoves));  // not in the key, and it decides which mates come in time
    if (limits.among.empty() || asked != analysed_) engine_.clear(limits.hardNodes);
    analysed_ = std::move(asked);
    limits.explain = true;
    Result r = engine_.search(game.position, game.played, limits);
    r.score = shown(r.score);
    for (Line& line : r.others) line.score = shown(line.score);
    return r;
  }

  Engine& engine() { return engine_; }

 private:
  Choice glance(const Game& game, int blur, uint64_t seed);

  Engine engine_;
  std::vector<Key> analysed_;  // the game of the last analysis, if `engine_` still remembers it
  std::unique_ptr<Accumulators> glance_;
};

}  // namespace fry
