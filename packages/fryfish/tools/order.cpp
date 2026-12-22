// Learns the order the moves are tried in, cpp/order-numbers.h, from the engine's own
// searches.
//   order record BOARDS OUT PART PARTS    searches one board in PARTS and tries every move at a few of the positions it meets
//   order fit    NUMBERS.h OUT...         moves the numbers until the moves that cut are the ones that look good
// See order.sh, which does both.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "../cpp/order.h"
#include "../cpp/search.h"
#include "tried.h"

using namespace fry;

namespace {

int record(const char* boards, const char* out, int part, int parts) {
  recordTo = std::fopen(out, "wb");
  std::ifstream file(boards);
  if (!recordTo || !file) return std::fprintf(stderr, "cannot open the files\n"), 1;
  constexpr uint64_t NODES[] = {20000, 100000, 100000, 400000};
  Engine engine;
  int i = 0;
  for (std::string fen; std::getline(file, fen); i++) {
    Position board;
    if (i % parts != part || !board.setFen(fen)) continue;
    recordQuestion = uint32_t(i);
    Limits limits;
    limits.hardNodes = NODES[i / parts % 4];
    limits.lines = i / parts % 3 ? 1 : 3;
    engine.clear();
    engine.search(board, {}, limits);
  }
  std::fclose(recordTo);
  return 0;
}

// Every number of order-numbers.h, one after the other.
struct Table {
  const char* name;
  int rows, cols;
};
constexpr Table TABLES[] = {{"TO", 6, 64}, {"FROM", 6, 64}, {"LEAVES", 6, 16}, {"ENTERS", 6, 16}, {"CHECKS", 6, 16}, {"TAKES", 6, 7}, {"HITS_DEARER", 1, 6}, {"HITS_LOOSE", 1, 6}, {"GUARDS", 1, 6}, {"NEAR_KING", 1, 6}, {"NEAR_KING_BEFORE", 1, 6}, {"LOSES", 1, 6}};
enum { TO, FROM = TO + 384, LEAVES = FROM + 384, ENTERS = LEAVES + 96, CHECKS = ENTERS + 96, TAKES = CHECKS + 96, HITS_DEARER = TAKES + 42, HITS_LOOSE = HITS_DEARER + 6, GUARDS = HITS_LOOSE + 6, NEAR_KING = GUARDS + 6, NEAR_KING_BEFORE = NEAR_KING + 6, LOSES = NEAR_KING_BEFORE + 6, CASTLES = LOSES + 6, KILLER, UNDERPROMOTES, OF_QUIET, OF_ONE_BACK, OF_TWO_BACK, OF_FOUR_BACK, OF_CAPTURE, COUNT };
using Numbers = std::vector<float>;
constexpr float UNIT = 1024, HISTORY = 4096;  // histories are read in 4096ths while learning, to weigh about as much as a sign

Numbers present() {
  Numbers w;
  const auto add = [&](const int16_t* from, size_t n) { for (size_t i = 0; i < n; i++) w.push_back(float(from[i]) / UNIT); };
  add(promise::TO[0], 384), add(promise::FROM[0], 384), add(promise::LEAVES[0], 96), add(promise::ENTERS[0], 96), add(promise::CHECKS[0], 96), add(promise::TAKES[0], 42);
  for (const int16_t* t : {promise::HITS_DEARER, promise::HITS_LOOSE, promise::GUARDS, promise::NEAR_KING, promise::NEAR_KING_BEFORE, promise::LOSES}) add(t, 6);
  for (int x : {promise::CASTLES, promise::KILLER, promise::UNDERPROMOTES}) w.push_back(float(x) / UNIT);
  for (int x : {promise::OF_QUIET, promise::OF_ONE_BACK, promise::OF_TWO_BACK, promise::OF_FOUR_BACK, promise::OF_CAPTURE}) w.push_back(float(x) / 64 * HISTORY / UNIT);
  return w;
}

// The numbers a move is rated with, as `Worker::Picker` does.
template <class F>
void eachSign(const Tried& m, const F& f) {
  const int t = m.piece;
  f(LEAVES + t * 16 + m.leaves, 1.f);
  if (m.signs & Tried::CHECKS) f(CHECKS + t * 16 + m.enters, 1.f);
  if (m.signs & Tried::NOISY) {
    f(TAKES + t * 7 + m.taken, 1.f), f(OF_CAPTURE, m.capture / HISTORY);
    if (m.signs & Tried::LOSES) f(LOSES + t, 1.f);
    return;
  }
  f(TO + t * 64 + m.to, 1.f), f(FROM + t * 64 + m.from, 1.f), f(ENTERS + t * 16 + m.enters, 1.f);
  if (m.signs & Tried::HITS_DEARER) f(HITS_DEARER + t, 1.f);
  if (m.signs & Tried::HITS_LOOSE) f(HITS_LOOSE + t, 1.f);
  if (m.signs & Tried::GUARDS) f(GUARDS + t, 1.f);
  if (m.signs & Tried::NEAR_KING) f(NEAR_KING + t, 1.f);
  if (m.signs & Tried::NEAR_KING_BEFORE) f(NEAR_KING_BEFORE + t, 1.f);
  if (m.signs & Tried::CASTLES) f(CASTLES, 1.f);
  if (m.signs & Tried::KILLER) f(KILLER, 1.f);
  if (m.signs & Tried::UNDERPROMOTES) f(UNDERPROMOTES, 1.f);
  f(OF_QUIET, m.quiet / HISTORY), f(OF_ONE_BACK, m.one / HISTORY), f(OF_TWO_BACK, m.two / HISTORY), f(OF_FOUR_BACK, m.four / HISTORY);
}
double rate(const Numbers& w, const Tried& m) {
  double sum = 0;
  eachSign(m, [&](int i, float x) { sum += w[size_t(i)] * x; });
  return sum;
}

// The moves of a position the table has no good move for, and where another one cuts:
// the only ones where the order matters.
struct Choice {
  uint32_t question;
  int weight;
  std::vector<Tried> moves;
};
std::vector<Choice> read(int files, char** paths) {
  std::vector<Choice> out;
  for (int i = 0; i < files; i++) {
    std::FILE* file = std::fopen(paths[i], "rb");
    if (!file) continue;
    for (Node node; std::fread(&node, sizeof node, 1, file) == 1;) {
      std::vector<Tried> moves(node.moves);
      if (std::fread(moves.data(), sizeof(Tried), moves.size(), file) != moves.size()) break;
      const auto known = std::find_if(moves.begin(), moves.end(), [](const Tried& m) { return m.signs & Tried::FROM_TABLE; });
      if (known != moves.end()) {
        if (known->signs & Tried::CUTS) continue;
        moves.erase(known);
      }
      if (std::none_of(moves.begin(), moves.end(), [](const Tried& m) { return m.signs & Tried::CUTS; })) continue;
      out.push_back({node.question, RECORD_ONE_IN[node.depth], std::move(moves)});
    }
    std::fclose(file);
  }
  return out;
}

bool heldOut(const Choice& c) { return c.question % 10 == 0; }

// How often the first move cuts, and how many are tried before one does.
void tell(const char* name, const Numbers& w, const std::vector<Choice>& all) {
  double right = 0, tried = 0, weight = 0;
  for (const Choice& c : all) {
    if (!heldOut(c)) continue;
    std::vector<std::pair<double, const Tried*>> order;
    for (const Tried& m : c.moves) order.push_back({-(m.signs & Tried::WINS ? 1000 : 0) - rate(w, m), &m});
    std::sort(order.begin(), order.end());
    size_t n = 0;
    while (!(order[n].second->signs & Tried::CUTS)) n++;
    right += c.weight * !n, tried += c.weight * double(n + 1), weight += c.weight;
  }
  std::printf("%-8s the first move is right %.1f%% of the times, %.2f are tried\n", name, 100 * right / weight, tried / weight);
}

// Each number is how much a sign adds to the logarithm of the chance. What is made as
// likely as it can be is that the chosen one is among the moves that cut.
Numbers learn(Numbers w, std::vector<const Choice*> all) {
  constexpr int ROUNDS = 10;
  constexpr size_t BATCH = 512;
  Numbers slope(COUNT), mean(COUNT, 0), square(COUNT, 0);
  uint64_t luck = 1234567;
  int step = 0;
  std::vector<double> chance;
  for (int round = 0; round < ROUNDS; round++) {
    for (size_t i = all.size(); i > 1; i--) {
      luck ^= luck << 13, luck ^= luck >> 7, luck ^= luck << 17;
      std::swap(all[i - 1], all[luck % i]);
    }
    const float rate_ = 0.02f * float(ROUNDS - round) / ROUNDS;
    for (size_t start = 0; start < all.size(); start += BATCH) {
      std::fill(slope.begin(), slope.end(), 0.f);
      const size_t end = std::min(all.size(), start + BATCH);
      for (size_t k = start; k < end; k++) {
        const auto& moves = all[k]->moves;
        chance.clear();
        for (const Tried& m : moves) chance.push_back(rate(w, m));
        const double top = *std::max_element(chance.begin(), chance.end());
        double sum = 0, cuts = 0;
        for (size_t i = 0; i < moves.size(); i++) {
          chance[i] = std::exp(chance[i] - top), sum += chance[i];
          if (moves[i].signs & Tried::CUTS) cuts += chance[i];
        }
        for (size_t i = 0; i < moves.size(); i++) {
          const float d = float(chance[i] / sum - (moves[i].signs & Tried::CUTS ? chance[i] / cuts : 0));
          eachSign(moves[i], [&](int j, float x) { slope[size_t(j)] += d * x; });
        }
      }
      step++;
      for (size_t j = 0; j < COUNT; j++) {
        const float g = slope[j] / float(end - start) + 1e-5f * w[j];
        mean[j] = 0.9f * mean[j] + 0.1f * g, square[j] = 0.999f * square[j] + 0.001f * g * g;
        w[j] -= rate_ * (mean[j] / (1 - std::pow(0.9f, float(step)))) / (std::sqrt(square[j] / (1 - std::pow(0.999f, float(step)))) + 1e-7f);
      }
    }
  }
  return w;
}

void write(const char* path, const Numbers& w) {
  std::ifstream in(path);
  std::string head;
  for (std::string line; std::getline(in, line) && line.rfind("//", 0) == 0;) head += line + "\n";
  std::ofstream out(path);
  out << head;
  const auto number = [&](int i) { return std::to_string(std::lround(std::clamp(w[size_t(i)], -7.9f, 7.9f) * UNIT)); };
  int at = 0;
  for (const Table& t : TABLES) {
    out << "constexpr int16_t " << t.name << (t.rows > 1 ? "[" + std::to_string(t.rows) + "]" : "") << "[" << t.cols << "] = {";
    for (int r = 0; r < t.rows; r++) {
      if (t.rows > 1) out << "\n    {";
      for (int c = 0; c < t.cols; c++) out << (!c ? "" : t.cols == 64 && c % 16 == 0 ? ",\n     " : ", ") << number(at++);
      if (t.rows > 1) out << "},";
    }
    out << (t.rows > 1 ? "\n};\n" : "};\n");
  }
  const auto history = [&](int i) { return std::to_string(std::lround(w[size_t(i)] * UNIT / HISTORY * 64)); };
  out << "constexpr int CASTLES = " << number(CASTLES) << ", KILLER = " << number(KILLER) << ", UNDERPROMOTES = " << number(UNDERPROMOTES) << ";\n";
  out << "// For each 64 of what the histories say.\n";
  out << "constexpr int OF_QUIET = " << history(OF_QUIET) << ", OF_ONE_BACK = " << history(OF_ONE_BACK) << ", OF_TWO_BACK = " << history(OF_TWO_BACK) << ", OF_FOUR_BACK = " << history(OF_FOUR_BACK) << ", OF_CAPTURE = " << history(OF_CAPTURE) << ";\n";
}

}  // namespace

int main(int argc, char** argv) {
  if (argc == 6 && !std::strcmp(argv[1], "record")) return record(argv[2], argv[3], std::atoi(argv[4]), std::atoi(argv[5]));
  if (argc < 4 || std::strcmp(argv[1], "fit")) return std::fprintf(stderr, "order record BOARDS OUT PART PARTS\norder fit NUMBERS.h OUT...\n"), 1;
  const std::vector<Choice> all = read(argc - 3, argv + 3);
  std::vector<const Choice*> learnt;
  for (const Choice& c : all) if (!heldOut(c)) learnt.push_back(&c);
  if (learnt.size() < 1000) return std::fprintf(stderr, "too few positions: %zu\n", learnt.size()), 1;
  std::printf("%zu positions to learn from, %zu to judge on\n", learnt.size(), all.size() - learnt.size());
  const Numbers before = present(), after = learn(before, learnt);
  tell("before:", before, all), tell("after:", after, all);
  write(argv[2], after);
}
