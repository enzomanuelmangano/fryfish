// A thread with room for the search's recursion. std::thread cannot ask for it,
// and its default of 512 KB on iOS is not enough.
#pragma once
#include <pthread.h>

#include <functional>
#include <utility>

#if defined(__APPLE__)
#include <pthread/qos.h>
#elif defined(__linux__)
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace fry {

class Thread {
 public:
  explicit Thread(std::function<void()> body) : body_(std::move(body)) {
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 8 * 1024 * 1024);
#if defined(__APPLE__)
    // Someone is waiting for the answer: not a background job for the slow cores.
    pthread_attr_set_qos_class_np(&attributes, QOS_CLASS_USER_INITIATED, 0);
#endif
    running_ = pthread_create(&handle_, &attributes, &Thread::enter, this) == 0;
    pthread_attr_destroy(&attributes);
  }
  // False when the system had no thread to give: `body` never ran.
  bool running() const { return running_; }
  ~Thread() {
    if (running_) pthread_join(handle_, nullptr);
  }
  Thread(const Thread&) = delete;
  Thread& operator=(const Thread&) = delete;

 private:
  static void* enter(void* self) {
    static_cast<Thread*>(self)->body_();
    return nullptr;
  }

  std::function<void()> body_;
  pthread_t handle_{};
  bool running_ = false;
};

// Where the calling thread works from now on: on the slow cores, which take twice
// the time and a quarter of the energy, or wherever it answers soonest.
inline void saveEnergy(bool yes) {
#if defined(__APPLE__)
  pthread_set_qos_class_self_np(yes ? QOS_CLASS_BACKGROUND : QOS_CLASS_USER_INITIATED, 0);
#elif defined(__linux__)
  setpriority(PRIO_PROCESS, id_t(gettid()), yes ? 10 : 0);
#endif
}

}  // namespace fry
