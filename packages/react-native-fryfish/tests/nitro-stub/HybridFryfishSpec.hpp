// Stands in for what Nitro and nitrogen give the module, so its queue and its
// thread can be tested on a computer without React Native. The real ones are
// compiled by the example app. A promise answered twice aborts, as Nitro's throws.
#pragma once
#include <condition_variable>
#include <cstdlib>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace margelo::nitro {

template <class T> struct Promise {
  static std::shared_ptr<Promise> create() { return std::make_shared<Promise>(); }
  void resolve(T answer) {
    std::lock_guard lock(mutex_);
    if (done) std::abort();
    value = std::move(answer);
    done = true;
    answered_.notify_all();
  }
  void reject(std::exception_ptr) {
    std::lock_guard lock(mutex_);
    if (done) std::abort();
    done = failed = true;
    answered_.notify_all();
  }
  void wait() {
    std::unique_lock lock(mutex_);
    answered_.wait(lock, [&] { return done; });
  }
  bool done = false, failed = false;
  T value{};

private:
  std::mutex mutex_;
  std::condition_variable answered_;
};

struct HybridObject {
  explicit HybridObject(const char*) {}
  virtual ~HybridObject() = default;
  virtual size_t getExternalMemorySize() noexcept { return 0; }
};

namespace fryfish {

struct ChosenMove {
  std::string uci;
  double score;
  std::optional<double> mate;
  double depth, nodes, ms;
  ChosenMove(std::string u, double s, std::optional<double> m, double d, double n, double t) : uci(std::move(u)), score(s), mate(m), depth(d), nodes(n), ms(t) {}
};
struct AnalysisLimits {
  std::optional<double> lines, nodes, ms;
  std::optional<bool> background;
  std::optional<std::vector<std::string>> among;
};
struct AnalysisLine {
  std::vector<std::string> moves;
  double score;
  std::optional<double> mate;
  AnalysisLine(std::vector<std::string> v, double s, std::optional<double> m) : moves(std::move(v)), score(s), mate(m) {}
};
struct Analysis {
  std::vector<AnalysisLine> lines;
  double depth = 0, nodes = 0, ms = 0;
  Analysis() = default;
  Analysis(std::vector<AnalysisLine> l, double d, double n, double t) : lines(std::move(l)), depth(d), nodes(n), ms(t) {}
};

struct HybridFryfishSpec : virtual HybridObject {
  static constexpr auto TAG = "Fryfish";
  HybridFryfishSpec() : HybridObject(TAG) {}
  virtual std::shared_ptr<Promise<std::optional<ChosenMove>>> chooseMove(const std::string&, const std::vector<std::string>&, double, double) = 0;
  virtual std::shared_ptr<Promise<Analysis>> analyze(const std::string&, const std::vector<std::string>&, const std::optional<AnalysisLimits>&) = 0;
  virtual void stop() = 0;
  virtual void release() = 0;
};

} // namespace fryfish
} // namespace margelo::nitro
