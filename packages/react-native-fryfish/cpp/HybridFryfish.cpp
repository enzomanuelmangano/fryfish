#include "HybridFryfish.hpp"

#include <algorithm>
#include <exception>
#include <stdexcept>
#include <utility>

namespace margelo::nitro::fryfish {

namespace {

// Enough for the strongest level on the slowest phone we support, and still a
// wait someone playing 3100 accepts. A healthy phone never gets here.
constexpr int64_t MAX_MOVE_MS = 4000;
// What an analysis does when the caller sets no limit.
constexpr double ANALYSIS_NODES = 3'000'000;
constexpr double MAX_ANALYSIS_MS = 60'000;
constexpr double MAX_LINES = 10;
constexpr size_t ENGINE_BYTES = 20 * 1024 * 1024;

fry::Game gameFrom(const std::string& fen, const std::vector<std::string>& moves) {
  auto game = fry::Game::from(fen, moves);
  if (!game) throw std::invalid_argument("Fryfish: not a legal game: " + fen);
  return *std::move(game);
}

std::optional<double> mateOf(int score) {
  return fry::isMate(score) ? std::optional<double>(fry::mateIn(score)) : std::nullopt;
}

// Numbers come from JS: NaN and out-of-range ones must not reach a cast.
double clamped(double value, double low, double high) { return value >= low ? std::min(value, high) : low; }

} // namespace

HybridFryfish::~HybridFryfish() {
  {
    std::lock_guard lock(mutex_);
    closing_ = true;
    stoppedBefore_ = nextTicket_;
    pace_.hurry();
    if (player_) player_->engine().stop();
  }
  wake_.notify_one();
  thread_.reset(); // waits for it to answer what is left
}

std::shared_ptr<Promise<std::optional<ChosenMove>>> HybridFryfish::chooseMove(const std::string& fen, const std::vector<std::string>& moves,
                                                                               double level, double seed) {
  auto promise = Promise<std::optional<ChosenMove>>::create();
  const auto answer = [this, promise, fen, moves, level, seed] {
    try {
      const fry::Game game = gameFrom(fen, moves);
      const fry::Style style = fry::styleOf(int(clamped(level, fry::MIN_LEVEL, fry::MAX_LEVEL)));
      const fry::Choice c = player().choose(game, style, uint64_t(clamped(seed, 0, 9007199254740991.0)), MAX_MOVE_MS);
      if (!c.move) return promise->resolve(std::nullopt);
      promise->resolve(ChosenMove(c.move.uci(), c.score, mateOf(c.score), c.depth, double(c.nodes), double(c.ms)));
    } catch (...) {
      promise->reject(std::current_exception());
    }
  };
  try {
    enqueue(answer);
  } catch (...) {
    promise->reject(std::current_exception()); // no thread to think on
  }
  return promise;
}

std::shared_ptr<Promise<Analysis>> HybridFryfish::analyze(const std::string& fen, const std::vector<std::string>& moves,
                                                          const std::optional<AnalysisLimits>& limits) {
  auto promise = Promise<Analysis>::create();
  const bool canWait = limits && limits->background.value_or(false);
  const auto answer = [this, promise, fen, moves, limits = limits.value_or(AnalysisLimits())] {
    try {
      const fry::Game game = gameFrom(fen, moves);
      fry::Limits search;
      search.lines = int(clamped(limits.lines.value_or(1), 1, MAX_LINES));
      search.hardNodes = uint64_t(clamped(limits.nodes.value_or(ANALYSIS_NODES), 1, 1e12));
      search.hardMs = int64_t(clamped(limits.ms.value_or(MAX_MOVE_MS), 1, MAX_ANALYSIS_MS));
      for (const std::string& text : limits.among.value_or(std::vector<std::string>())) {
        const fry::Move m = game.position.parse(text);
        if (!m) throw std::invalid_argument("Fryfish: not a legal move: " + text);
        search.among.push_back(m);
      }
      const fry::Result r = player().analyse(game, search, limits.series.value_or(std::string()));
      std::vector<AnalysisLine> lines;
      const auto add = [&](const std::vector<fry::Move>& line, int score) {
        std::vector<std::string> uci;
        for (fry::Move m : line) uci.push_back(m.uci());
        lines.emplace_back(std::move(uci), score, mateOf(score));
      };
      if (!r.line.empty()) add(r.line, r.score);
      for (const fry::Line& line : r.others) add(line.moves, line.score);
      promise->resolve(Analysis(std::move(lines), r.depth, double(r.nodes), double(r.ms)));
    } catch (...) {
      promise->reject(std::current_exception());
    }
  };
  try {
    enqueue(answer, canWait);
  } catch (...) {
    promise->reject(std::current_exception());
  }
  return promise;
}

void HybridFryfish::stop() {
  std::lock_guard lock(mutex_);
  stoppedBefore_ = nextTicket_;
  pace_.hurry();
  if (player_) player_->engine().stop();
}

void HybridFryfish::release() {
  {
    std::lock_guard lock(mutex_);
    if (!thread_) return; // never asked anything
  }
  enqueue([this] {
    std::unique_ptr<fry::Player> gone;
    std::lock_guard lock(mutex_);
    gone = std::move(player_);
  });
}

size_t HybridFryfish::getExternalMemorySize() noexcept {
  std::lock_guard lock(mutex_);
  return player_ ? ENGINE_BYTES : 0;
}

void HybridFryfish::enqueue(std::function<void()> run, bool canWait) {
  {
    std::lock_guard lock(mutex_);
    if (!thread_) {
      auto thread = std::make_unique<fry::Thread>([this] { work(); });
      if (!thread->running()) throw std::runtime_error("Fryfish: no thread to think on");
      thread_ = std::move(thread);
    }
    jobs_.push_back({nextTicket_++, canWait, std::move(run)});
    if (!canWait) pace_.hurry();
  }
  wake_.notify_one();
}

void HybridFryfish::work() {
  while (true) {
    Job job;
    {
      std::unique_lock lock(mutex_);
      wake_.wait(lock, [this] { return closing_ || !jobs_.empty(); });
      if (jobs_.empty()) return;
      job = std::move(jobs_.front());
      jobs_.pop_front();
      running_ = job.ticket;
      // A question asked after the last `stop` starts with a clean slate; one
      // asked before it finds the engine already stopped and answers at once.
      const bool stopped = job.ticket < stoppedBefore_;
      if (player_ && !stopped) player_->engine().resume();
      pace_.set(!stopped && job.canWait && std::all_of(jobs_.begin(), jobs_.end(), [](const Job& next) { return next.canWait; }));
    }
    job.run();
    std::lock_guard lock(mutex_);
    pace_.set(false);
  }
}

fry::Player& HybridFryfish::player() {
  if (!player_) {
    auto fresh = std::make_unique<fry::Player>();
    std::lock_guard lock(mutex_);
    if (running_ < stoppedBefore_) fresh->engine().stop();
    player_ = std::move(fresh);
  }
  return *player_;
}

} // namespace margelo::nitro::fryfish
