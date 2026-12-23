#pragma once

#include "HybridFryfishSpec.hpp"
#include "core/player.h"
#include "core/thread.h"

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace margelo::nitro::fryfish {

/**
 * The engine in `core/` for JS: one thread, started by the first question, that
 * answers them in order. See src/Fryfish.nitro.ts for the contract.
 */
class HybridFryfish : public HybridFryfishSpec {
public:
  HybridFryfish() : HybridObject(TAG) {}
  ~HybridFryfish() override;

  std::shared_ptr<Promise<std::optional<ChosenMove>>> chooseMove(const std::string& fen, const std::vector<std::string>& moves,
                                                               double level, double seed) override;
  std::shared_ptr<Promise<Analysis>> analyze(const std::string& fen, const std::vector<std::string>& moves,
                                             const std::optional<AnalysisLimits>& limits) override;
  void stop() override;
  void release() override;

  size_t getExternalMemorySize() noexcept override;

private:
  struct Job {
    uint64_t ticket;
    bool canWait; // nobody waits for it: a job for the slow cores
    std::function<void()> run;
  };

  void enqueue(std::function<void()> run, bool canWait = false);
  void work();
  fry::Player& player();

  std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<Job> jobs_;
  uint64_t nextTicket_ = 1;
  uint64_t running_ = 0;
  uint64_t stoppedBefore_ = 0; // questions asked before this one are cut short
  bool closing_ = false;
  fry::Pace pace_;

  // Touched by the engine's thread only, except `stop`, which is made for it and
  // reached under the mutex.
  std::unique_ptr<fry::Player> player_;
  std::unique_ptr<fry::Thread> thread_;
};

} // namespace margelo::nitro::fryfish
