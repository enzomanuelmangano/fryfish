// The network, the search and the player: what must hold whatever the weights.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <random>
#include <thread>

#include "../cpp/people.h"
#include "../cpp/player.h"

using namespace fry;

static int failures = 0;
#define CHECK(what) \
  do { \
    if (!(what)) { \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #what); \
      failures++; \
    } \
  } while (0)

static Game game(const char* fen, const std::vector<std::string>& moves = {}) {
  auto g = Game::from(fen, moves);
  if (!g) std::printf("not a game: %s\n", fen), std::exit(1);
  return *g;
}

static Limits nodes(uint64_t n) {
  Limits l;
  l.softNodes = n;
  l.hardNodes = n * 2;
  return l;
}

// The running sums equal sums made from scratch, after any moves and take-backs.
static void runningSums() {
  auto running = std::make_unique<Accumulators>(openNetwork()), fresh = std::make_unique<Accumulators>(openNetwork());
  std::mt19937 random(3);
  for (int round = 0; round < 300; round++) {
    std::vector<Position> line(1);
    line[0].setFen(Position::START);
    running->reset(line[0]);
    for (int step = 0; step < 200; step++) {
      MoveList list;
      line.back().generateLegal(list);
      if (line.size() > 1 && (!list.size || line.size() > 120 || random() % 3 == 0)) {
        running->pop();
        line.pop_back();
      } else if (list.size) {
        const Move m = list[int(random() % unsigned(list.size))];
        const Position next = line.back().after(m);
        running->push(line.back(), next, m);
        line.push_back(next);
      }
      if (random() % 2) {
        fresh->reset(line.back());
        CHECK(running->evaluate(line.back()) == fresh->evaluate(line.back()));
      }
    }
  }
}

// The board turned round and the colours swapped is the same position.
static void symmetry() {
  auto a = std::make_unique<Accumulators>(openNetwork());
  Position p, q;
  p.setFen("r1bq1rk1/pp2ppbp/2np1np1/8/3NP3/2N1BP2/PPPQ2PP/R3KB1R w KQ - 3 9");
  q.setFen("r3kb1r/pppq2pp/2n1bp2/3np3/8/2NP1NP1/PP2PPBP/R1BQ1RK1 b kq - 3 9");
  a->reset(p);
  const int forwards = a->evaluate(p);
  a->reset(q);
  CHECK(forwards == a->evaluate(q));
}

static void mates() {
  Player player;
  const struct { const char* fen; const char* best; int in; } cases[] = {
      {"6k1/5ppp/8/8/8/8/5PPP/3R2K1 w - - 0 1", "d1d8", 1},
      {"r1bqkb1r/pppp1ppp/2n2n2/4p2Q/2B1P3/8/PPPP1PPP/RNB1K1NR w KQkq - 4 4", "h5f7", 1},
      {"r5rk/5p1p/5R2/4B3/8/8/7P/7K w - - 0 1", "f6a6", 3},
      {"kbK5/pp6/1P6/8/8/8/8/R7 w - - 0 1", "a1a6", 2},
  };
  for (const auto& c : cases) {
    const Result r = player.analyse(game(c.fen), nodes(300000));
    CHECK(r.best().uci() == c.best);
    CHECK(isMate(r.score) && mateIn(r.score) == c.in);
  }
  CHECK(player.analyse(game("7k/5Q2/6K1/8/8/8/8/8 b - - 0 1"), nodes(1000)).line.empty());  // stalemate
}

static void draws() {
  Player player;
  // A rook down, White has a check for ever and takes it.
  const Result r = player.analyse(game("6k1/6p1/8/7Q/8/8/qr3PPP/6K1 w - - 0 1"), nodes(200000));
  CHECK(r.score == 0);
  // King and bishop cannot win.
  CHECK(player.analyse(game("8/8/4k3/8/8/3BK3/8/8 w - - 0 1"), nodes(20000)).score == 0);
  // The fifty-move rule is one move away and nothing can be taken.
  CHECK(player.analyse(game("8/8/4k3/8/8/3RK3/8/8 w - - 99 80"), nodes(20000)).score == 0);
  // A mate that comes after it is none.
  Limits limits;
  limits.hardNodes = 60000;
  for (const char* fen : {"8/1R6/8/3K4/8/8/8/6k1 b - - 80 60", "2K5/8/6k1/8/8/2R5/8/8 w - - 81 60", "8/8/7k/8/3Q4/8/8/7K b - - 80 60", "8/8/8/8/2R5/8/8/K5k1 b - - 74 60"}) {
    const Game g = game(fen);
    const int score = player.analyse(g, limits).score;
    CHECK(!isMate(score) || g.position.halfmoves + MATE_SCORE - std::abs(score) <= 100);
  }
}

// The line it answers with can be played.
static void lines() {
  Player player;
  const Game g = game(Position::START);
  const Result r = player.analyse(g, nodes(60000));
  CHECK(r.line.size() > 3);
  Position p = g.position;
  for (Move m : r.line) {
    CHECK(p.isPseudoLegal(m) && p.isLegal(m));
    p = p.after(m);
  }
}

static void levels() {
  Player player, other;
  const Game g = game("r1bq1rk1/pp2ppbp/2np1np1/8/3NP3/2N1BP2/PPPQ2PP/R3KB1R w KQ - 3 9");
  MoveList legal;
  g.position.generateLegal(legal);
  for (int level = MIN_LEVEL; level <= 2500; level += 100) {
    const Choice a = player.choose(g, styleOf(level), 42, INT64_MAX);
    CHECK(std::find(legal.begin(), legal.end(), a.move) != legal.end());
    // Same question, same answer, whatever the engine did before.
    other.choose(g, styleOf(level), 7, INT64_MAX);
    CHECK(other.choose(g, styleOf(level), 42, INT64_MAX).move == a.move);
  }
  for (int level = MIN_LEVEL; level < MAX_LEVEL; level += 50) {
    const Style a = styleOf(level), b = styleOf(level + 50);
    CHECK(a.rating <= b.rating && a.care <= b.care && a.nodes <= b.nodes && a.whim >= b.whim);
    CHECK(a.rating < b.rating || a.care < b.care || a.nodes < b.nodes || a.whim > b.whim);  // never two the same
  }
  // What he looked at, he tells as he saw it, be it his only thought.
  const Choice mated = player.choose(game("7r/2B2kpp/4ppb1/8/2P3P1/Q1Nqp3/PP6/RK5R w - - 0 26"), styleOf(1500), 1, INT64_MAX);
  CHECK(mated.move.uci() == "b1c1" && mated.nodes > 0 && mated.score < -MATE_SCORE + 100);
  // Here the twelfth and the thirteenth thought are worth the same: the C++ library is not to choose
  // which one is dropped. (After a new network, another move: any, as long as all processors agree.)
  const auto tied = Game::from(Position::START, {"d2d3", "b7b6", "g1h3", "f7f5", "b2b4", "f5f4", "c2c3", "g7g5", "a2a3", "b8a6", "e1d2", "h7h5", "d1c2", "h8h7", "h1g1",
                                                 "h7h6", "g2g4", "a6b8", "c2d1", "c7c6", "b4b5", "c6c5", "e2e4", "e8f7", "d2c2"});
  CHECK(player.choose(*tied, {1219, 0, 50, 1}, 53, INT64_MAX).move.uci() == "g8f6");
  // He gives a won game away with a stalemate as people do: ever less from 900 up.
  const Game won = game("7k/8/6K1/8/8/8/8/5Q2 w - - 0 60");
  int stalemates[2] = {};
  for (uint64_t seed = 0; seed < 600; seed++)
    for (int i : {0, 1}) stalemates[i] += player.choose(won, {i ? 1300.0 : 900.0, 0, 50, 1}, seed, INT64_MAX).move.uci() == "f1f7";
  CHECK(stalemates[0] >= 6 && stalemates[1] * 2 <= stalemates[0]);
  // Stalemate and mate: nothing to play. One legal move: that one.
  CHECK(!player.choose(game("7k/5Q2/6K1/8/8/8/8/8 b - - 0 1"), styleOf(1000), 1, 1000).move);
  CHECK(!player.choose(game("7k/8/8/8/8/8/r7/1r5K w - - 0 1"), styleOf(100), 1, 1000).move);
  CHECK(player.choose(game("7k/8/8/8/8/8/r7/7K w - - 0 1"), styleOf(100), 1, 1000).move.uci() == "h1g1");
}

// A queen and a rook up, with a move that brings the same board back: however
// weak he is, he does not go round in circles.
static void noDrawWhenWinning() {
  const Game g = *Game::from("4R3/8/Pk6/6p1/8/3K2pQ/4P3/8 w - - 0 40",
                             {"e8a8", "g3g2", "h3g2", "b6b5", "g2e4", "g5g4", "e4b7", "b5c5", "b7e4", "c5b5", "e4b7", "b5c5"});
  Player player;
  int circles = 0;
  for (uint64_t seed = 0; seed < 300; seed++) circles += player.choose(g, styleOf(100 + int(seed % 10) * 100), seed, 1000).move.uci() == "b7e4";
  CHECK(!circles);
}

// Every line of an analysis: different moves, best first.
static void severalLines() {
  Player player;
  for (const char* fen : {Position::START, "r1bq1rk1/pp2ppbp/2np1np1/8/3NP3/2N1BP2/PPPQ2PP/R3KB1R w KQ - 3 9", "6k1/5ppp/8/8/8/8/5PPP/3RR1K1 w - - 0 1", "7k/8/8/8/8/8/r7/7K w - - 0 1"}) {
    for (uint64_t budget : {1000, 30000}) {
      const Game g = game(fen);
      Limits l = nodes(budget);
      l.lines = 3;
      const Result r = player.analyse(g, l);
      MoveList legal;
      g.position.generateLegal(legal);
      CHECK(int(r.others.size()) == std::min(legal.size, 3) - 1);
      int above = r.score;
      if (!r.others.empty()) CHECK(r.others[0].score <= above);
      for (size_t i = 0; i < r.others.size(); i++) {
        CHECK(!r.others[i].moves.empty() && r.others[i].moves[0] != r.best());
        CHECK(g.position.isLegal(r.others[i].moves[0]));
        if (i) CHECK(r.others[i].moves[0] != r.others[i - 1].moves[0] && r.others[i].score <= above);
        above = r.others[i].score;
      }
    }
  }
}

// +100 wins half of the games, whatever is on the board: a pawn up in the opening
// is about that, and nothing is nothing.
static void units() {
  Player player;
  const auto score = [&](const char* fen) { return player.analyse(game(fen), nodes(300000)).score; };
  CHECK(std::abs(score(Position::START)) < 60);
  const int pawn = score("rnbqkbnr/ppppp1pp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"), queen = score("rnb1kbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
  CHECK(pawn > 60 && pawn < 260 && queen > 600);
}

// The packed network is shared, and leaves the memory with the last engine.
static void sharedNetwork() {
  std::weak_ptr<const Network> seen;
  {
    Player one, two;
    seen = openNetwork();
    CHECK(seen.lock() == openNetwork());
  }
  CHECK(seen.expired());
}

static void budgets() {
  Player player;
  Limits l;
  l.hardMs = 120;
  const auto started = std::chrono::steady_clock::now();
  player.analyse(game(Position::START), l);
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
  CHECK(ms >= 100 && ms < 400);

  std::thread stopper([&] {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    player.engine().stop();
  });
  const Result r = player.analyse(game(Position::START), {});
  stopper.join();
  CHECK(r.best());
  // Stopped before it starts, it still has an answer.
  CHECK(player.analyse(game(Position::START), {}).best());
  player.engine().resume();

  CHECK(player.analyse(game(Position::START), nodes(5000)).best());

  CHECK(!Game::from(Position::START, {"e2e5"}));
  CHECK(!Game::from("nonsense", {}));
}

// With this network no sum can overflow, however the first layer lights up.
static void cannotOverflow() {
  const auto network = openNetwork();
  for (const auto& weights : network->output)
    for (int16_t w : weights) CHECK(std::abs(int(w)) <= 8 * Network::QB);
  for (int i = 0; i < HIDDEN; i++) {
    int64_t reach = std::abs(network->bias[i]);
    int biggest = 0;
    for (const auto& row : network->features) biggest = std::max(biggest, std::abs(int(row[i])));
    CHECK(reach + 32 * int64_t(biggest) <= INT16_MAX);
  }
}

// Whatever text comes in, it is refused or played: no crash, no illegal move.
static void anyInput() {
  std::mt19937 random(11);
  const std::string letters = "pnbrqkPNBRQK12345678/ wb-KQkqae36";
  Player player;
  int taken = 0;
  for (int round = 0; round < 60000; round++) {
    std::string fen = Position::START;
    if (random() % 4 == 0) {
      fen.clear();
      for (unsigned i = random() % 90; i; i--) fen += char(random());
    } else {
      for (unsigned i = 1 + random() % 12; i; i--) {
        const size_t at = random() % fen.size();
        if (random() % 5 == 0) fen.erase(at, 1);
        else if (random() % 5 == 0) fen.insert(at, 1, letters[random() % letters.size()]);
        else fen[at] = letters[random() % letters.size()];
        if (fen.empty()) break;
      }
    }
    const auto g = Game::from(fen, {});
    if (!g) continue;
    taken++;
    MoveList legal;
    g->position.generateLegal(legal);
    Style style = styleOf(100 + int(random() % 3000));
    style.nodes = std::min<uint64_t>(style.nodes, 1500);
    const Move m = player.choose(*g, style, random(), INT64_MAX).move;
    CHECK(legal.size ? std::find(legal.begin(), legal.end(), m) != legal.end() : !m);
  }
  CHECK(taken > 200);
  // Fifteen queens: more moves than any game can have.
  CHECK(!Game::from("QQQQQQQQ/QQQQQQQ1/8/8/8/8/7k/K7 w - - 0 1", {}));
}

// One legal move: a player plays it at once, and an analysis still says what the
// position is worth, which a shallow look can get the wrong way round.
static void onlyMove() {
  const Game forced = game("r4rk1/q4pR1/p7/1p1b4/P7/1P6/1B1P1PPP/2R3K1 b - - 0 1");
  Player player;
  const Result played = player.analyse(forced, nodes(200000));
  CHECK(played.best().uci() == "g8h8" && played.nodes < 60000);
  Limits limits;
  limits.hardNodes = 600000;
  limits.lines = 3;
  const Result read = player.analyse(forced, limits);
  CHECK(read.best().uci() == "g8h8" && read.depth > 8 && read.score > 0);
}

// An analysis ends when more of it would only say the same: at the same place
// every time, and soon when there is nothing to choose.
static void settled() {
  Player player;
  Limits limits;
  limits.hardNodes = 400000;
  const auto ask = [&](const char* fen) { return player.analyse(game(fen), limits); };
  const char* takeBack = "4k3/pppq1ppp/8/8/8/8/PPP2PPP/3RK3 w - - 0 1";
  const Result a = ask(takeBack), b = ask(takeBack);
  CHECK(a.best().uci() == "d1d7" && a.nodes < 300000);
  CHECK(a.nodes == b.nodes && a.score == b.score && a.line == b.line);
  CHECK(ask(Position::START).nodes <= 400000);
}

// The best among some moves: only those, best first. Right after the whole position
// was analysed it starts from there, and otherwise from nothing, so that what was
// asked before that does not matter.
static void among() {
  const Game g = game("r1bqkbnr/pppp1ppp/2n5/4p3/2B1P3/5Q2/PPPP1PPP/RNB1K1NR w KQkq - 4 4");
  Player player;
  Limits all, some;
  all.hardNodes = 60000;
  some.hardNodes = 20000;
  some.lines = 5;
  for (const char* m : {"a2a3", "d2d3", "f3f7"}) some.among.push_back(g.position.parse(m));
  const Result alone = player.analyse(g, some);
  const Result best = player.analyse(g, all), after = player.analyse(g, some), again = player.analyse(g, some);
  for (const Result* r : {&alone, &after}) {
    CHECK(r->best().uci() == "f3f7" && r->score == MATE_SCORE - 1 && r->others.size() == 2);
    for (const Line& line : r->others) CHECK(std::count(some.among.begin(), some.among.end(), line.moves[0]) == 1 && line.moves[0] != r->best());
  }
  CHECK(best.best().uci() == "f3f7" && again.score == after.score);
  // A position asked about whole never starts from what a few of its moves taught.
  const Result whole = player.analyse(g, all);
  CHECK(whole.nodes == best.nodes && whole.score == best.score && whole.line == best.line);
  // Another position in between, or a level's move: from nothing again.
  player.analyse(game(Position::START), all);
  const Result far = player.analyse(g, some);
  player.analyse(g, all);
  player.choose(g, styleOf(1200), 1, INT64_MAX);
  const Result blurred = player.analyse(g, some);
  for (const Result* r : {&far, &blurred}) CHECK(r->nodes == alone.nodes && r->line == alone.line && r->others[0].score == alone.others[0].score);
  // The same board nearer to the fifty-move rule is another question: a mate that was
  // there comes too late.
  const Game early = game("8/8/8/1K6/8/7k/8/3R4 w - - 0 60"), late = game("8/8/8/1K6/8/7k/8/3R4 w - - 88 60");
  Limits few;
  few.hardNodes = 5000;
  MoveList legal;
  late.position.generateLegal(legal);
  few.among.assign(legal.begin(), legal.end());
  const Result fresh = Player().analyse(late, few);
  player.analyse(early, all);
  const Result near = player.analyse(late, few);
  CHECK(near.nodes == fresh.nodes && near.score == fresh.score && near.line == fresh.line);
  CHECK(!isMate(near.score) || MATE_SCORE - std::abs(near.score) <= 12);
}

// The questions of one series go on from each other. The same ones in the same order
// get the same answers; another series, none, or a level's move starts from nothing.
static void series() {
  const std::vector<std::string> moves = {"e2e4", "e7e5", "g1f3", "b8c6", "f1c4", "g8f6", "f3g5", "d7d5", "e4d5", "c6a5"};
  const Game last = *Game::from(Position::START, moves), before = *Game::from(Position::START, {moves.begin(), moves.end() - 1});
  const auto same = [](const Result& a, const Result& b) { return a.nodes == b.nodes && a.score == b.score && a.line == b.line; };
  Player one, two, fresh;
  const Result first = one.analyse(last, nodes(60000), "a"), next = one.analyse(before, nodes(60000), "a");
  const Result alone = two.analyse(before, nodes(60000), "b");
  // Knowing the answers already, the same depth takes fewer positions.
  Limits deep;
  deep.depth = 12;
  Player going, starting;
  going.analyse(last, nodes(60000), "a");
  CHECK(going.analyse(before, deep, "a").nodes < starting.analyse(before, deep, "a").nodes);
  CHECK(same(two.analyse(last, nodes(60000), "a"), first) && same(two.analyse(before, nodes(60000), "a"), next));
  CHECK(same(two.analyse(before, nodes(60000)), fresh.analyse(before, nodes(60000))));
  one.choose(last, styleOf(1200), 1, INT64_MAX);
  CHECK(same(one.analyse(before, nodes(60000), "a"), alone));
}

// A mate is shown to its last move, and any other line far enough to say what it wins.
static void wholeLines() {
  Player player;
  Limits limits;
  limits.lines = 2;
  limits.hardNodes = 300000;
  int mates = 0;
  for (const char* fen : {"6k1/5ppp/8/8/8/8/5PPP/3RR1K1 w - - 0 1", "r5rk/5p1p/5R2/4B3/8/8/7P/7K w - - 0 1", "8/8/8/4k3/8/8/8/3QK3 w - - 0 1", "8/8/8/8/3k4/8/r6r/4K3 b - - 0 1", "4k3/pppq1ppp/8/8/8/8/PPP2PPP/3RK3 w - - 0 1", "r1bqkbnr/pppp1ppp/2n5/1B2p3/4P3/5N2/PPPP1PPP/RNBQK2R b KQkq - 3 3"}) {
    const Game g = game(fen);
    const Result r = player.analyse(g, limits);
    std::vector<Line> all = {{r.line, r.score}};
    all.insert(all.end(), r.others.begin(), r.others.end());
    for (const Line& line : all) {
      Position p = g.position;
      for (Move m : line.moves) {
        CHECK(p.isPseudoLegal(m) && p.isLegal(m));
        p = p.after(m);
      }
      MoveList legal;
      p.generateLegal(legal);
      if (!isMate(line.score)) {
        CHECK(line.moves.size() >= 14 || !legal.size || p.insufficientMaterial());
        continue;
      }
      mates++;
      CHECK(!legal.size && p.inCheck() && int(line.moves.size()) == MATE_SCORE - std::abs(line.score));
    }
  }
  CHECK(mates >= 4);
  // Mates far away, some found through the hash table: whoever is mated, the number
  // of half moves is odd for the side that mates and even for the other.
  limits.lines = 4;
  limits.hardNodes = 60000;
  for (const char* fen : {"8/n7/P4bk1/1b2p3/8/6p1/8/5K2 w - - 3 56", "3rQ3/2P5/5PK1/8/8/2k5/4p2p/8 b - - 90 60", "8/1Q6/8/8/8/6K1/2k5/8 w - - 0 60", "8/8/8/1K6/8/7k/8/3R4 w - - 0 60"}) {
    const Result r = player.analyse(game(fen), limits);
    std::vector<int> scores = {r.score};
    for (const Line& line : r.others) scores.push_back(line.score);
    for (int score : scores) CHECK(!isMate(score) || (MATE_SCORE - std::abs(score)) % 2 == (score > 0));
  }
}

// An answer that explains does not take the last depth at its word: its scores go a
// quarter of the way towards each new one, and stay within 25 centipawns of the
// last. A move to play is chosen by the last depth alone.
static void everyDepthCounts() {
  Engine engine;
  for (const char* fen : {"r1bq2k1/3n1p1p/p5p1/1p6/4n3/2P2NB1/PP2pPPP/R1Q1K2R b KQ - 1 16", "r1b2rk1/ppp1q1pp/3pnn2/6B1/2P5/2PQ1NP1/P3PPBP/R4RK1 b - - 6 14"}) {
    const Game g = game(fen);
    const auto ask = [&](int depth, bool explain) {
      engine.clear();
      Limits limits;
      limits.depth = depth;
      limits.explain = explain;
      limits.lines = 2;
      const Result r = engine.search(g.position, g.played, limits);
      return std::pair<int, int>(r.score, r.others[0].score);
    };
    double first = 0, second = 0;
    for (int depth = 1; depth <= 9; depth++) {
      const auto [a, b] = ask(depth, false);
      CHECK(!isMate(a) && !isMate(b));
      first = depth == 1 ? a : std::clamp(first + (a - first) / 4, a - 25., a + 25.);
      second = depth == 1 ? b : std::min(first, std::clamp(second + (b - second) / 4, b - 25., b + 25.));
    }
    const auto [a, b] = ask(9, true);
    CHECK(std::abs(a - first) < 2 && std::abs(b - second) < 2 && a >= b);
  }
}

// What wins by itself against a king alone is won by a level too, inside the fifty moves,
// whatever the king does. A board where he has no move is no win, nor is one where what
// wins is his to take.
static void kingAlone() {
  Player player, defender;
  const struct { const char* fen; int level; } cases[] = {
      {"8/8/8/3k4/8/8/8/Q3K3 w - - 0 40", 1500},   {"8/8/3k4/8/8/8/8/3K3Q w - - 0 40", 2400},  {"8/8/8/3k4/8/8/8/R3K3 w - - 0 40", 1500},
      {"8/8/4k3/8/8/8/6R1/K7 w - - 0 40", 2400},   {"7q/8/8/4k3/8/2K5/8/8 b - - 0 40", 2000},  {"r7/8/8/4k3/8/3K4/8/8 b - - 0 40", 2000},
      {"8/8/8/3k4/8/8/8/2B1KB2 w - - 0 40", 2400}, {"8/8/8/3k4/8/8/8/2B1K1N1 w - - 0 40", 3100}};
  for (const auto& c : cases) {
    Game g = game(c.fen);
    const Color strong = g.position.side;
    Choice last;
    do {
      last = g.position.side == strong ? player.choose(g, styleOf(c.level), 5, INT64_MAX) : Choice{defender.analyse(g, nodes(3000)).best()};
      if (!last.move) break;
      g.played.push_back(g.position.key);
      g.position = g.position.after(last.move);
      g.plies++;
    } while (g.position.halfmoves < 100);
    CHECK(!last.move && g.position.inCheck() && g.position.side != strong);
  }
  auto a = std::make_unique<Accumulators>(openNetwork());
  const auto says = [&](const char* fen) {
    const Position p = game(fen).position;
    a->reset(p);
    return a->evaluate(p);
  };
  CHECK(says("7k/5Q2/6K1/8/8/8/8/8 b - - 0 1") == 0 && says("8/8/8/3k4/3Q4/8/8/K7 b - - 0 1") == 0);
  // A weak one mates as people do: hardly at 200, most of the time at 1100.
  int mates[2] = {};
  for (uint64_t seed = 0; seed < 40; seed++)
    for (int i : {0, 1}) {
      Game g = game("8/8/3k4/8/8/8/4K3/7R w - - 0 60");
      MoveList legal;
      for (;;) {
        g.position.generateLegal(legal);
        if (!legal.size || g.position.halfmoves >= 100 || g.position.insufficientMaterial()) break;
        g.play(player.choose(g, styleOf(i ? 1100 : 200), seed, INT64_MAX).move);
        legal.size = 0;
      }
      mates[i] += !legal.size && g.position.inCheck();
    }
  CHECK(mates[0] < 20 && mates[1] > 20);
  // He takes the best of what is loose, wherever it stands: the rook, and a knight alone does not win.
  for (const char* loose : {"8/8/2R5/3k4/4N3/8/8/K7 b - - 0 1", "8/8/8/4R3/3k4/2N5/8/K7 b - - 0 1", "k7/8/2n5/3K4/4r3/8/8/8 w - - 0 1"}) CHECK(says(loose) == 0);
  // He takes the queen or the rook, and the pawns still win.
  for (const char* pawns : {"8/8/8/8/3kQ3/8/PPP5/K7 b - - 0 1", "8/8/8/8/3kR3/8/PPPPP3/K7 b - - 0 1", "k7/ppp5/8/3Kq3/8/8/8/8 w - - 0 1"}) CHECK(says(pawns) < -200);
  // To the corner of the bishop's colour, not to the other.
  CHECK(says("8/8/8/8/3NK3/8/3B4/k7 b - - 0 1") < says("8/8/8/8/3KN3/8/3B4/7k b - - 0 1"));
  // Known never to win: two knights, and pawns on an edge file with him by their corner
  // and no bishop that reaches it.
  for (const char* drawn : {"8/8/8/3k4/8/8/8/2N1KN2 w - - 0 1", "8/8/8/3k4/8/8/8/2N1KN2 b - - 0 1", "k7/8/1K6/P7/P7/8/5B2/8 b - - 0 1", "8/6k1/8/6KP/8/8/6B1/8 w - - 0 1",
                            "8/8/8/8/p7/3k4/1K6/1b6 w - - 0 1", "8/1k6/8/P1K5/8/8/8/8 w - - 0 1"})
    CHECK(says(drawn) == 0);
  // Not so: the bishop reaches the corner, he is far from it, a pawn stands elsewhere, or a third knight.
  for (const char* won : {"k7/8/1K6/P7/8/8/6B1/8 b - - 0 1", "8/8/1K1k4/P7/8/8/5B2/8 b - - 0 1", "k7/8/1K6/PP6/8/8/5B2/8 b - - 0 1", "8/8/8/3k4/8/8/8/1NN1KN2 b - - 0 1"})
    CHECK(says(won) < -100);
}

// What comes to a person's mind: the same for both sides, at any rating, and what
// everybody knows.
static void whatPeoplePlay() {
  Accumulators eyes(openNetwork());
  const auto ask = [&](const Game& g, int rating) {
    MoveList legal;
    g.position.generateLegal(legal);
    Glimpse glimpses[256];
    Glimpse::of(g.position, legal, eyes, glimpses);
    int out[256];
    people().ask(Sight::of(g.position, g.last, g.before), g.position, legal, glimpses, rating, out);
    std::map<std::string, int> drawn;
    for (int i = 0; i < legal.size; i++) drawn[legal[i].uci()] = out[i];
    return drawn;
  };
  const auto first = [](const std::map<std::string, int>& drawn) {
    return std::max_element(drawn.begin(), drawn.end(), [](const auto& a, const auto& b) { return a.second < b.second; })->first;
  };
  const Game white = game("r1bq1rk1/pp2ppbp/2np1np1/8/3NP3/2N1BP2/PPPQ2PP/R3KB1R w KQ - 3 9");
  const Game black = game("r3kb1r/pppq2pp/2n1bp2/3np3/8/2NP1NP1/PP2PPBP/R1BQ1RK1 b kq - 3 9");
  for (int rating = -1000; rating <= 4000; rating += 250) {
    const auto a = ask(white, rating), b = ask(black, rating);
    CHECK(a.size() == b.size());
    for (const auto& [move, drawn] : a) {
      std::string other = move;
      for (char& c : other)
        if (c >= '1' && c <= '8') c = char('1' + '8' - c);
      CHECK(b.at(other) == drawn && std::abs(drawn) < 1 << 20);
    }
  }
  for (int rating = 500; rating <= 2500; rating += 500) {
    CHECK(first(ask(*Game::from(Position::START, {}), rating)) == "e2e4");
    CHECK(first(ask(*Game::from(Position::START, {"e2e4", "d7d5", "e4d5"}), rating)) == "d8d5");
  }
}

// What is told about a score never puts two of them the other way round, says the
// same to both sides, leaves draws and mates alone, and a man less changes little.
static void told() {
  for (int men = 3; men <= 32; men++) {
    for (int score = 1; score < INFINITE_SCORE; score++) {
      CHECK(shown(score, men) >= shown(score - 1, men) && shown(-score, men) == -shown(score, men));
      CHECK(std::abs(shown(score, men) - shown(score, men - 1)) <= 24);
    }
    for (int score : {0, MATE_SCORE, MATE_SCORE - 9, MATE_BOUND, -MATE_BOUND}) CHECK(shown(score, men) == score);
  }
}

int main() {
  attacks::init();
  runningSums();
  symmetry();
  mates();
  draws();
  lines();
  whatPeoplePlay();
  levels();
  units();
  sharedNetwork();
  severalLines();
  noDrawWhenWinning();
  budgets();
  cannotOverflow();
  anyInput();
  onlyMove();
  settled();
  among();
  series();
  wholeLines();
  everyDepthCounts();
  told();
  kingAlone();
  std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
  return failures ? 1 : 0;
}
