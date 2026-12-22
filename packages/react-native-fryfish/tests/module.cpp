// The module JS talks to: its queue, its thread, its promises. Best run with
// SANITIZE=thread, which sees two threads touch the same thing.
#include <chrono>
#include <cstdio>
#include <limits>
#include <mutex>
#include <random>
#include <thread>

#include "../cpp/HybridFryfish.hpp"

using namespace margelo::nitro::fryfish;
using margelo::nitro::Promise;

static const std::string START = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
static int failures = 0;
#define CHECK(what) \
  do { \
    if (!(what)) { \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #what); \
      failures++; \
    } \
  } while (0)

static void answers() {
  HybridFryfish engine;
  engine.release(); // before anything was asked: nothing happens
  engine.stop();
  auto over = engine.chooseMove("7k/5Q2/6K1/8/8/8/8/8 b - - 0 1", {}, 1000, 1);
  auto broken = engine.chooseMove("broken", {}, 1000, 1);
  auto illegal = engine.chooseMove(START, {"e2e5"}, 1000, 1);
  over->wait(), broken->wait(), illegal->wait();
  CHECK(!over->failed && !over->value);
  CHECK(broken->failed && illegal->failed);

  auto lines = engine.analyze("6k1/5ppp/8/8/8/8/5PPP/3RR1K1 w - - 0 1", {}, AnalysisLimits{3, 20000, 60000, {}, {}});
  auto none = engine.analyze("7k/5Q2/6K1/8/8/8/8/8 b - - 0 1", {}, std::nullopt);
  auto wrong = engine.analyze("broken", {}, std::nullopt);
  lines->wait(), none->wait(), wrong->wait();
  CHECK(lines->value.lines.size() == 3 && lines->value.lines[0].mate == 1);
  CHECK(!none->failed && none->value.lines.empty());
  CHECK(wrong->failed);
}

// Numbers come from JS, so anything can.
static void anyNumber() {
  HybridFryfish engine;
  const double odd[] = {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(), -1, 0, 0.5, 1e300};
  for (double a : odd) {
    auto move = engine.chooseMove(START, {}, a < 1000 || a != a ? a : 400, a);
    auto lines = engine.analyze(START, {}, AnalysisLimits{a, 2000, a, {}, {}});
    move->wait(), lines->wait();
    CHECK(move->value && !lines->value.lines.empty());
  }
}

// Asked, stopped, released and destroyed from several threads at once: every
// question gets one answer, and a legal game gets a move.
static void manyThreads() {
  for (int round = 0; round < 60; round++) {
    auto engine = std::make_shared<HybridFryfish>();
    std::vector<std::shared_ptr<Promise<std::optional<ChosenMove>>>> moves;
    std::vector<std::shared_ptr<Promise<Analysis>>> analyses;
    std::mutex mutex;
    std::vector<std::thread> threads;
    for (int t = 0; t < 3; t++)
      threads.emplace_back([&, t] {
        std::mt19937 random(unsigned(round * 10 + t));
        for (int i = 0; i < 25; i++) {
          const int what = int(random() % 6);
          if (what == 0) engine->stop();
          else if (what == 1) engine->release();
          else if (what == 2) engine->getExternalMemorySize();
          else if (what == 3) {
            auto p = engine->analyze(START, {"e2e4"}, AnalysisLimits{double(random() % 4), double(random() % 20000), std::nullopt, random() % 2 == 0, {}});
            std::lock_guard lock(mutex);
            analyses.push_back(p);
          } else {
            auto p = engine->chooseMove(random() % 9 ? START : "broken", {"e2e4"}, double(random() % 2500), double(random()));
            std::lock_guard lock(mutex);
            moves.push_back(p);
          }
          if (random() % 3 == 0) std::this_thread::sleep_for(std::chrono::microseconds(random() % 3000));
        }
      });
    for (auto& thread : threads) thread.join();
    if (round % 2) {
      engine->stop();
      for (auto& p : moves) p->wait();
    }
    engine.reset(); // answers what is left, then goes
    for (auto& p : moves) CHECK(p->done && (p->failed || p->value));
    for (auto& p : analyses) CHECK(p->done && !p->failed && !p->value.lines.empty());
  }
}

// `stop` cuts the question it finds, not the next one.
static void stopIsForNow() {
  HybridFryfish engine;
  auto cut = engine.analyze(START, {}, AnalysisLimits{1, 1e9, 60000, {}, {}});
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  engine.stop();
  auto next = engine.analyze(START, {}, AnalysisLimits{1, 60000, 60000, {}, {}});
  auto undisturbed = engine.analyze(START, {}, AnalysisLimits{1, 60000, 60000, {}, {}});
  cut->wait(), next->wait(), undisturbed->wait();
  CHECK(cut->value.nodes < 1e9 && !cut->value.lines.empty());
  CHECK(next->value.nodes > 10000 && next->value.nodes == undisturbed->value.nodes);
}

// Where the thread works changes when the answer comes, not what it says.
static void background() {
  HybridFryfish engine;
  auto here = engine.analyze(START, {"e2e4"}, AnalysisLimits{2, 30000, 60000, false, {}});
  auto there = engine.analyze(START, {"e2e4"}, AnalysisLimits{2, 30000, 60000, true, {}});
  auto again = engine.analyze(START, {"e2e4"}, AnalysisLimits{2, 30000, 60000, {}, {}});
  here->wait(), there->wait(), again->wait();
  for (auto* other : {&there, &again}) {
    CHECK((*other)->value.nodes == here->value.nodes && (*other)->value.lines.size() == here->value.lines.size());
    for (size_t i = 0; i < here->value.lines.size(); i++) CHECK((*other)->value.lines[i].moves == here->value.lines[i].moves && (*other)->value.lines[i].score == here->value.lines[i].score);
  }
}

// Only the moves asked about get a line, and one that is not legal rejects.
static void amongMoves() {
  HybridFryfish engine;
  auto whole = engine.analyze(START, {"e2e4"}, AnalysisLimits{1, 60000, 60000, {}, {}});
  auto some = engine.analyze(START, {"e2e4"}, AnalysisLimits{5, 10000, 60000, {}, std::vector<std::string>{"a7a6", "e7e5"}});
  auto wrong = engine.analyze(START, {"e2e4"}, AnalysisLimits{1, 10000, 60000, {}, std::vector<std::string>{"e2e4"}});
  auto none = engine.analyze(START, {"e2e4"}, AnalysisLimits{1, 10000, 60000, {}, std::vector<std::string>{}});
  whole->wait(), some->wait(), wrong->wait(), none->wait();
  CHECK(some->value.lines.size() == 2 && some->value.lines[0].moves[0] == "e7e5" && some->value.lines[1].moves[0] == "a7a6");
  CHECK(wrong->failed && !none->failed && none->value.lines.size() == 1);
}

int main() {
  answers();
  background();
  anyNumber();
  manyThreads();
  stopIsForNow();
  amongMoves();
  std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
  return failures ? 1 : 0;
}
