// Lets the engine's own games move the numbers of cpp/numbers.h, all together: a
// pair of games is played with every number a little up or down at random against
// the same with the signs swapped, and each moves a little towards the side that
// won. Thousands of pairs make it a direction.
//   tune play  ENGINE OPENINGS STATE [pairs=15000] [threads=5] [nodes=8000] [rate=0.006]
//   tune write STATE NUMBERS.h
// ENGINE is a `uci` built with -DFRYFISH_TUNE. STATE is what was found so far: the
// same command goes on from there. See tune.sh.
#include <signal.h>

#include <atomic>
#include <cmath>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <thread>

#include "game.h"

namespace {

struct Number {
  std::string name;
  double value, low, high, step, first;
};

std::vector<Number> numbersOf(const char* path) {
  Uci engine(path);
  engine.say("numbers");
  std::vector<Number> out;
  for (std::string line; (line = engine.hear()) != "numbersok";) {
    const auto w = words(line);
    if (w.size() == 6 && w[0] == "number") out.push_back({w[1], std::atof(w[2].c_str()), std::atof(w[3].c_str()), std::atof(w[4].c_str()), std::atof(w[5].c_str()), std::atof(w[2].c_str())});
  }
  return out;
}

// "# PAIRS", then a line for each number: name, value.
int readState(const char* path, std::map<std::string, double>& values) {
  std::ifstream file(path);
  int done = 0;
  for (std::string line; std::getline(file, line);) {
    const auto w = words(line);
    if (w.size() >= 2 && w[0] == "#") done = std::atoi(w[1].c_str());
    else if (w.size() >= 2) values[w[0]] = std::atof(w[1].c_str());
  }
  return done;
}

int write(const char* state, const char* header) {
  std::map<std::string, double> values;
  readState(state, values);
  std::ifstream in(header);
  std::string out;
  size_t written = 0;
  for (std::string line; std::getline(in, line); out += line + "\n") {
    const size_t open = line.find("NUMBER("), comma = line.find(',');
    if (open != 0 || comma == line.npos) continue;
    const auto it = values.find(line.substr(7, comma - 7));
    if (it == values.end()) continue;
    line.replace(comma + 2, line.find(',', comma + 1) - comma - 2, std::to_string(std::lround(it->second)));
    written++;
  }
  in.close();
  std::ofstream(header) << out;
  std::printf("%zu numbers written\n", written);
  return written != values.size();
}

int play(int argc, char** argv) {
  std::map<std::string, std::string> set = {{"pairs", "15000"}, {"threads", "5"}, {"nodes", "8000"}, {"rate", "0.006"}};
  for (int i = 5; i < argc; i++) {
    const std::string a = argv[i];
    const size_t eq = a.find('=');
    if (eq == a.npos || !set.count(a.substr(0, eq))) return std::printf("what is %s?\n", argv[i]), 1;
    set[a.substr(0, eq)] = a.substr(eq + 1);
  }
  std::vector<std::string> openings;
  std::ifstream file(argv[3]);
  for (std::string f; std::getline(file, f);)
    if (!f.empty()) openings.push_back(f);
  std::vector<Number> numbers = numbersOf(argv[2]);
  std::map<std::string, double> known;
  int done = readState(argv[4], known);
  for (Number& n : numbers)
    if (known.count(n.name)) n.value = known[n.name];
  const int pairs = std::atoi(set["pairs"].c_str());
  const double rate = std::atof(set["rate"].c_str());
  const std::string how[2] = {"nodes " + set["nodes"], "nodes " + set["nodes"]};
  std::printf("%zu numbers, %d pairs of games played before\n", numbers.size(), done);

  std::mutex mutex;
  std::atomic<int> next{done};
  const auto save = [&](const std::string& path) {
    std::ofstream out(path + ".new");
    out << "# " << done << " pairs\n";
    for (const Number& n : numbers) out << n.name << ' ' << n.value << "   # was " << n.first << ", moved " << (n.value - n.first) / n.step << " steps\n";
    out.close();
    std::rename((path + ".new").c_str(), path.c_str());
  };
  std::vector<std::thread> pool;
  for (int t = 0; t < std::atoi(set["threads"].c_str()); t++)
    pool.emplace_back([&, t] {
      Player one(argv[2]), two(argv[2]);
      std::mt19937_64 random(uint64_t(done) * 97 + uint64_t(t));
      for (int i; (i = next++) < pairs;) {
        // Both the distance tried and what a result moves shrink on the way.
        const double wide = std::pow(double(pairs) / (i + 1), 0.101), speed = rate * std::pow(1.1 * pairs / (0.1 * pairs + i + 1), 0.602);
        std::vector<int> sign;
        std::vector<double> distance;
        {
          std::lock_guard lock(mutex);
          for (const Number& n : numbers) {
            sign.push_back(random() & 1 ? 1 : -1), distance.push_back(n.step * wide);
            for (int side : {1, -1}) {
              // Rounded up as often as the part after the point says.
              const double value = std::clamp(n.value + side * sign.back() * distance.back(), n.low, n.high), down = std::floor(value);
              const int whole = int(down) + (double(random() >> 11) / 9007199254740992.0 < value - down);
              (side > 0 ? one : two).engine.say("setoption name " + n.name + " value " + std::to_string(whole));
            }
          }
        }
        const std::string& opening = openings[size_t(i) % openings.size()];
        Player* first[2] = {&one, &two};
        Player* second[2] = {&two, &one};
        const int ahead = ::play(first, how, true, opening) - ::play(second, how, true, opening);
        std::lock_guard lock(mutex);
        for (size_t k = 0; k < numbers.size(); k++) numbers[k].value = std::clamp(numbers[k].value + speed / (wide * wide) * distance[k] * ahead * sign[k], numbers[k].low, numbers[k].high);
        if (++done % 100 == 0) save(argv[4]);
        if (done % 500 == 0) std::printf("%d pairs\n", done), std::fflush(stdout);
      }
    });
  for (auto& t : pool) t.join();
  save(argv[4]);
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  signal(SIGPIPE, SIG_IGN);
  attacks::init();
  const std::string what = argc > 1 ? argv[1] : "";
  if (what == "play" && argc >= 5) return play(argc, argv);
  if (what == "write" && argc == 4) return write(argv[2], argv[3]);
  return std::puts("tune play ENGINE OPENINGS STATE [pairs=] [threads=] [nodes=] [rate=]\ntune write STATE NUMBERS.h"), 1;
}
