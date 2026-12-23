// How good are its answers, at the limits an app asks with? Four questions, each
// judged by a stronger engine that runs on this computer only:
//   advice   how much winning chance its best move throws away
//   lines    is what a line shows true: material it wins, mates, moves of both sides
//   bar      how far its score is from the judge's
//   moves    how far it is from the judge on what a move of a game costs: the score
//            before it less the one after, each position asked on its own
//
//   exam ask   OUT POSITIONS ENGINE LINES NODES MS [THREADS] [FIRST]   its answers to every position
//   exam judge CACHE JUDGE NODES THREADS WHAT ANSWERS...       asks the judge what is missing
//   exam tell  CACHE WHAT ANSWERS...                           the numbers, one row for each file
//
// POSITIONS has a FEN on each line. With FIRST a game is read as one series, its
// memory kept: this share of the NODES from the first board on, and the rest from the
// last one back. The judge's answers stay in CACHE and are never asked again. WHAT is any of: advice, others (the second and third lines too),
// tails (the board after 7 and 14 half moves of a line); or moves, for POSITIONS
// that follow each other in games: the other files are then held against the first.
#include <signal.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "../cpp/position.h"
#include "ask.h"

using namespace fry;

namespace {

int movesToMate(int s) { return s > 0 ? MATE - s : -(MATE + s); }

// The chance of winning people know from Lichess, from 0 to 100.
double chance(int score) { return 100 / (1 + std::exp(-0.00368208 * std::clamp(score, -2000, 2000))); }

// The same between two players who punish everything: a pawn more is worth twice as
// much. It is on such a curve that the moves of a game are marked.
double strictChance(int score) { return 100 / (1 + std::exp(-std::clamp(score, -2000, 2000) / 130.0)); }

// fen | nodes | score moves | score moves ...
std::string write(const Answer& a) {
  std::string s = a.fen + "|" + std::to_string(a.nodes);
  for (const Seen& l : a.lines) {
    s += "|" + std::to_string(l.score);
    for (const auto& m : l.moves) s += " " + m;
  }
  return s;
}
Answer read(const std::string& text) {
  std::vector<std::string> parts;
  std::istringstream in(text);
  for (std::string p; std::getline(in, p, '|');) parts.push_back(p);
  Answer a;
  a.fen = parts[0];
  a.nodes = std::strtoull(parts[1].c_str(), nullptr, 10);
  for (size_t i = 2; i < parts.size(); i++) {
    auto w = words(parts[i]);
    Seen l;
    l.score = std::atoi(w[0].c_str());
    l.moves.assign(w.begin() + 1, w.end());
    a.lines.push_back(std::move(l));
  }
  return a;
}
std::vector<Answer> readAll(const std::string& path) {
  std::ifstream in(path);
  std::vector<Answer> out;
  for (std::string line; std::getline(in, line);)
    if (!line.empty()) out.push_back(read(line));
  return out;
}

// What the judge said, by "fen" or "fen#move" when only that move was looked at.
class Judge {
 public:
  explicit Judge(std::string path) : path_(std::move(path)) {
    for (const Answer& a : readAll(path_)) known_[a.fen] = a.lines.empty() ? Seen{} : a.lines[0];
  }
  const Seen* find(const std::string& key) const {
    const auto it = known_.find(key);
    return it == known_.end() ? nullptr : &it->second;
  }
  void ask(const std::set<std::string>& keys, const std::string& engine, const std::string& nodes, int threads) {
    std::vector<std::string> todo;
    for (const auto& k : keys)
      if (!known_.count(k)) todo.push_back(k);
    std::fprintf(stderr, "%zu questions for the judge\n", todo.size());
    std::FILE* out = std::fopen(path_.c_str(), "a");
    std::atomic<size_t> next{0};
    std::mutex mutex;
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; t++)
      pool.emplace_back([&] {
        Uci judge(engine);
        judge.say("setoption name Hash value 64");
        for (size_t i; (i = next++) < todo.size();) {
          const std::string& key = todo[i];
          const size_t only = key.find('#');
          judge.say("ucinewgame");
          Answer a = judge.ask("fen " + key.substr(0, only), "nodes " + nodes + (only == key.npos ? "" : " searchmoves " + key.substr(only + 1)));
          a.fen = key;
          std::lock_guard lock(mutex);
          std::fprintf(out, "%s\n", write(a).c_str());
          std::fflush(out);
          known_[key] = a.lines.empty() ? Seen{} : a.lines[0];
        }
      });
    for (auto& t : pool) t.join();
    std::fclose(out);
  }

 private:
  std::string path_;
  std::map<std::string, Seen> known_;
};

constexpr int WORTH[] = {1, 3, 3, 5, 9, 0};

// The boards along a line, the first one included.
std::vector<Position> boards(const std::string& fen, const std::vector<std::string>& moves, size_t most) {
  std::vector<Position> out(1);
  if (!out[0].setFen(fen)) return {};
  for (size_t i = 0; i < std::min(moves.size(), most); i++) {
    const Move m = out.back().parse(moves[i]);
    if (!m) break;
    out.push_back(out.back().after(m));
  }
  return out;
}
int material(const Position& p, Color us) {
  int sum = 0;
  for (int t = PAWN; t < KING; t++) sum += WORTH[t] * (popcount(p.pieces(us, PieceType(t))) - popcount(p.pieces(~us, PieceType(t))));
  return sum;
}
// What a line wins by half move 7 and still has at 14, in pawns. Nothing when it is too short to say.
std::optional<int> wins(const std::string& fen, const std::vector<std::string>& moves) {
  const auto at = boards(fen, moves, 14);
  if (at.size() < 15) return std::nullopt;
  const Color us = at[0].side;
  int least = 99;
  for (size_t i = 7; i <= 14; i++) least = std::min(least, material(at[i], us) - material(at[0], us));
  return least;
}

struct Share {
  double sum = 0, squares = 0;
  int count = 0;
  void add(double x) { sum += x, squares += x * x, count++; }
  double mean() const { return count ? sum / count : 0; }
  double error() const { return count > 1 ? 1.96 * std::sqrt(std::max(0.0, squares / count - mean() * mean()) / count) : 0; }
};

// Whether the second board is the first after one move.
bool follows(const std::string& before, const std::string& after) {
  Position p, q;
  if (!p.setFen(before) || !q.setFen(after)) return false;
  MoveList legal;
  p.generateLegal(legal);
  return std::any_of(legal.begin(), legal.end(), [&](Move m) { return p.after(m).key == q.key; });
}

int ask(int argc, char** argv) {
  if (argc < 8) return 1;
  std::vector<std::string> fens;
  std::ifstream in(argv[3]);
  for (std::string f; std::getline(in, f);)
    if (!f.empty()) fens.push_back(f);
  const double budget = std::atof(argv[6]), first = argc > 9 ? std::atof(argv[9]) : 0;
  // Where each question, or each game read as one, starts.
  std::vector<size_t> starts;
  for (size_t i = 0; i < fens.size(); i++)
    if (argc < 10 || !i || !follows(fens[i - 1], fens[i])) starts.push_back(i);
  starts.push_back(fens.size());
  std::vector<std::string> out(fens.size());
  std::atomic<size_t> next{0};
  std::atomic<uint64_t> nodes{0};
  std::vector<std::thread> pool;
  for (int t = 0; t < (argc > 8 ? std::atoi(argv[8]) : 5); t++)
    pool.emplace_back([&] {
      Uci engine(argv[4]);
      engine.say("setoption name MultiPV value " + std::string(argv[5]) + (argc > 9 ? "\nsetoption name Series value true" : ""));
      const auto put = [&](size_t i, double share) {
        if (share <= 0) return;
        Answer a = engine.ask("fen " + fens[i], "nodes " + std::to_string(int64_t(budget * share)) + (std::atoi(argv[7]) ? " movetime " + std::string(argv[7]) : ""));
        a.fen = fens[i];
        nodes += a.nodes;
        out[i] = write(a);
      };
      for (size_t g; (g = next++) + 1 < starts.size();) {
        engine.say("ucinewgame");
        for (size_t i = starts[g]; i < starts[g + 1]; i++) put(i, first);
        for (size_t i = starts[g + 1]; i-- > starts[g];) put(i, 1 - first);
      }
    });
  for (auto& t : pool) t.join();
  std::ofstream file(argv[2]);
  for (const auto& line : out) file << line << '\n';
  std::printf("%zu answers, %.0f positions each\n", out.size(), double(nodes) / double(out.size()));
  return 0;
}

// Every question about these answers that the judge has to be asked.
std::set<std::string> questions(const std::vector<Answer>& answers, const Judge& judge, const std::string& what, bool& more) {
  std::set<std::string> keys;
  for (const Answer& a : answers) {
    if (a.lines.empty()) continue;
    if (what == "moves") keys.insert(a.fen);
    if (what.find("advice") != what.npos || what.find("others") != what.npos) {
      keys.insert(a.fen);
      const Seen* best = judge.find(a.fen);
      if (!best) more = true;
      for (size_t i = 0; i < a.lines.size() && (i == 0 || what.find("others") != what.npos); i++)
        if (best && !best->moves.empty() && a.lines[i].moves[0] != best->moves[0]) keys.insert(a.fen + "#" + a.lines[i].moves[0]);
    }
    if (what.find("tails") != what.npos)
      for (const Seen& l : a.lines) {
        const auto at = boards(a.fen, l.moves, 14);
        for (size_t k : {1, 7, 14}) {
          MoveList legal;
          if (k < at.size()) at[k].generateLegal(legal);
          if (legal.size) keys.insert(at[k].fen());
        }
      }
  }
  return keys;
}

// What each move of a game costs, where the judge gives neither side more than nine chances in ten.
int tellMoves(const Judge& judge, int count, char** files) {
  std::printf("%-28s %6s %8s | %14s %7s | %16s | %s\n", "", "moves", "nodes", "cost is off by", ">10", "than the first", "a score is off by");
  std::map<std::string, double> first;
  for (int f = 0; f < count; f++) {
    const auto answers = readAll(files[f]);
    Share off, ten, bar, nodes, less;
    for (size_t i = 0; i + 1 < answers.size(); i++) {
      const Answer &a = answers[i], &b = answers[i + 1];
      const Seen *before = judge.find(a.fen), *after = judge.find(b.fen);
      if (a.lines.empty() || b.lines.empty() || !before || !after || !follows(a.fen, b.fen)) continue;
      const double was = strictChance(before->score);
      if (was < 10 || was > 90) continue;
      const auto cost = [](int one, int other) { return strictChance(one) - (100 - strictChance(other)); };
      const double error = std::abs(cost(a.lines[0].score, b.lines[0].score) - cost(before->score, after->score));
      off.add(error), ten.add(100 * (error > 10)), nodes.add(double(a.nodes)), bar.add(std::abs(strictChance(a.lines[0].score) - was));
      if (!f) first[a.fen] = error;
      else if (const auto it = first.find(a.fen); it != first.end()) less.add(error - it->second);
    }
    const char* name = std::strrchr(files[f], '/') ? std::strrchr(files[f], '/') + 1 : files[f];
    std::printf("%-28s %6d %8.0f | %6.2f ±%.2f %6.1f%% | %+7.3f ±%.3f | %6.2f ±%.2f\n", name, off.count, nodes.mean(), off.mean(), off.error(), ten.mean(), less.mean(), less.error(), bar.mean(), bar.error());
  }
  return 0;
}

int tell(const Judge& judge, const std::string& what, int count, char** files) {
  if (what == "moves") return tellMoves(judge, count, files);
  const bool others = what.find("others") != what.npos, tails = what.find("tails") != what.npos;
  std::printf("%-28s %5s %8s | %7s %6s %6s | %6s %7s %7s | %s\n", "", "asked", "nodes", "lost", ">5%", ">10%", "bar", "in 10", "mates", "says it wins material: true / said");
  for (int f = 0; f < count; f++) {
    Share lost, five, ten, bar, close, nodes;
    int mates = 0, exact = 0, longer = 0, wrong = 0;
    Share claim[3], shown, second, drift7, drift14, bad7, bad14;
    for (const Answer& a : readAll(files[f])) {
      if (a.lines.empty()) continue;
      if (tails)
        for (const Seen& l : a.lines) {
          const auto at = boards(a.fen, l.moves, 14);
          if (at.size() < 8) continue;
          const auto worth = [&](size_t k) -> std::optional<double> {
            MoveList legal;
            at[k].generateLegal(legal);
            double c = 50;
            if (!legal.size) c = at[k].inCheck() ? 0 : 50;
            else if (const Seen* s = judge.find(at[k].fen())) c = chance(s->score);
            else return std::nullopt;
            return at[k].side == at[0].side ? c : 100 - c;
          };
          const auto start = worth(1), middle = worth(7);
          if (start && middle) drift7.add(std::abs(*middle - *start)), bad7.add(100 * (std::abs(*middle - *start) > 10));
          if (at.size() < 15) continue;
          const auto end = worth(14);
          if (start && end) drift14.add(std::abs(*end - *start)), bad14.add(100 * (std::abs(*end - *start) > 10));
        }
      const Seen* best = judge.find(a.fen);
      if (!best) continue;
      nodes.add(double(a.nodes));
      for (size_t i = 0; i < a.lines.size() && (i == 0 || others); i++) {
        const Seen& line = a.lines[i];
        const bool same = line.moves[0] == best->moves[0];
        const Seen* ours = same ? best : judge.find(a.fen + "#" + line.moves[0]);
        if (!ours || ours->moves.empty()) continue;
        if (i == 0) {
          const double loss = std::max(0.0, chance(best->score) - chance(ours->score));
          lost.add(loss), five.add(100 * (loss > 5)), ten.add(100 * (loss > 10));
          const double off = std::abs(chance(line.score) - chance(best->score));
          bar.add(off), close.add(100 * (off <= 10));
        } else {
          second.add(std::abs(chance(line.score) - chance(ours->score)));
        }
        if (isMateScore(line.score) && line.score > 0) {
          mates++;
          if (isMateScore(ours->score) && ours->score > 0) (movesToMate(line.score) <= movesToMate(ours->score) ? exact : longer)++;
          else if (ours->score < 600) wrong++;
        }
        const auto says = wins(a.fen, line.moves);
        if (says && *says >= 1) {
          // True when the judge wins as much with the same move, or something better still.
          const auto at = boards(a.fen, ours->moves, 14);
          int gain = -99;
          if (at.size() > 1) gain = material(at.back(), at[0].side) - material(at[0], at[0].side);
          const bool isTrue = gain >= *says || (isMateScore(ours->score) && ours->score > 0);
          claim[*says >= 5 ? 2 : *says >= 3 ? 1 : 0].add(100 * isTrue), shown.add(100 * isTrue);
        }
      }
    }
    const char* name = std::strrchr(files[f], '/') ? std::strrchr(files[f], '/') + 1 : files[f];
    std::printf("%-28s %5d %8.0f | %6.3f  %5.2f  %5.2f | %5.2f  %6.2f  %d/%d%s | %.1f%% ±%.1f of %d (pawn %.0f%% of %d, piece %.0f%% of %d, more %.0f%% of %d)\n", name, lost.count, nodes.mean(), lost.mean(), five.mean(), ten.mean(),
                bar.mean(), close.mean(), exact, mates, wrong ? " WRONG" : "", shown.mean(), shown.error(), shown.count, claim[0].mean(), claim[0].count, claim[1].mean(), claim[1].count, claim[2].mean(), claim[2].count);
    if (others) std::printf("%-28s other lines: score %.2f ±%.2f from the judge's, %d\n", "", second.mean(), second.error(), second.count);
    if (tails)
      std::printf("%-28s along the lines: at half move 7 %.2f ±%.2f away, %.1f%% ±%.1f past 10; at 14 %.2f ±%.2f, %.1f%% ±%.1f past 10, of %d\n", "", drift7.mean(), drift7.error(), bad7.mean(), bad7.error(), drift14.mean(),
                  drift14.error(), bad14.mean(), bad14.error(), drift14.count);
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  signal(SIGPIPE, SIG_IGN);
  attacks::init();
  const std::string verb = argc > 1 ? argv[1] : "";
  if (verb == "ask") return ask(argc, argv);
  if (verb == "judge" && argc > 7) {
    Judge judge(argv[2]);
    std::vector<Answer> answers;
    for (int i = 7; i < argc; i++)
      for (Answer& a : readAll(argv[i])) answers.push_back(std::move(a));
    // Its own best move first: the others are asked only where they differ.
    for (bool more = true; more;) {
      more = false;
      judge.ask(questions(answers, judge, argv[6], more), argv[3], argv[4], std::atoi(argv[5]));
    }
    return 0;
  }
  if (verb == "tell" && argc > 4) return tell(Judge(argv[2]), argv[3], argc - 4, argv + 4);
  std::puts("exam ask OUT POSITIONS ENGINE LINES NODES MS [THREADS]\nexam judge CACHE JUDGE NODES THREADS WHAT ANSWERS...\nexam tell CACHE WHAT ANSWERS...");
  return 1;
}
