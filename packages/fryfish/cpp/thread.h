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

// Where a thread works: on the slow cores, which take twice the time and a quarter of
// the energy, or wherever it answers soonest. Linux and Android choose the cores
// themselves: there it only gives way to other threads. One call at a time.
class Pace {
 public:
  // By the thread itself, before what it does next and after it.
  void set(bool sparing) {
#if defined(__APPLE__)
    thread_ = pthread_self();
    pthread_set_qos_class_self_np(sparing ? QOS_CLASS_BACKGROUND : QOS_CLASS_USER_INITIATED, 0);
    if (hurried_) pthread_override_qos_class_end_np(std::exchange(hurried_, nullptr));
#elif defined(__linux__)
    if (sparing && !sparing_) thread_ = gettid(), usual_ = getpriority(PRIO_PROCESS, id_t(thread_));
    if (sparing != sparing_) setpriority(PRIO_PROCESS, id_t(thread_), sparing ? 10 : usual_);
#endif
    sparing_ = sparing;
  }
  // By any other: someone waits for the end of what it does. The slow cores can be
  // late for as long as the system likes, in Low Power Mode above all.
  void hurry() {
    if (!std::exchange(sparing_, false)) return;
#if defined(__APPLE__)
    hurried_ = pthread_override_qos_class_start_np(thread_, QOS_CLASS_USER_INITIATED, 0);
#elif defined(__linux__)
    setpriority(PRIO_PROCESS, id_t(thread_), usual_);
#endif
  }

 private:
  bool sparing_ = false;
#if defined(__APPLE__)
  pthread_t thread_{};
  pthread_override_t hurried_ = nullptr;
#elif defined(__linux__)
  pid_t thread_ = 0;
  int usual_ = 0;
#endif
};

}  // namespace fry
