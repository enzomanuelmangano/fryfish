// Stands in for what Nitro and nitrogen give the module, so its queue and its
// thread can be tested on a computer without React Native. The real ones are
// compiled by the example app. A promise answered twice aborts, as Nitro's throws.
#pragma once
#if defined(__APPLE__)
#include <mach/mach.h>
#else
#include <sys/resource.h>
#include <unistd.h>
#endif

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

// How the calling thread is scheduled: the priority it really has, or its nice value.
inline int priorityHere() {
#if defined(__APPLE__)
  thread_extended_info_data_t info{};
  mach_msg_type_number_t size = THREAD_EXTENDED_INFO_COUNT;
  thread_info(pthread_mach_thread_np(pthread_self()), THREAD_EXTENDED_INFO, thread_info_t(&info), &size);
  return info.pth_priority;
#else
  return getpriority(PRIO_PROCESS, id_t(gettid()));
#endif
}

template <class T> struct Promise {
  static std::shared_ptr<Promise> create() { return std::make_shared<Promise>(); }
  void resolve(T answer) {
    std::lock_guard lock(mutex_);
    if (done) std::abort();
    value = std::move(answer);
    priority = priorityHere();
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
  int priority = 0; // of the thread that answered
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
  std::optional<std::string> series;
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
