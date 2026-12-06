// SPDX-License-Identifier: MIT
// One epoll loop, one thread. epoll_wait is always called with timeout -1: when nothing is due the process sleeps in
// the kernel. All logical timers share ONE timerfd armed for the earliest deadline ("wake votes"); a wake services
// every timer that is due within its own slack, so unrelated modules coalesce into the same wakeup.
#pragma once
#include <sys/epoll.h>

#include <cstdint>
#include <functional>
#include <map>
#include <unordered_map>

#include "core/util.hpp"

namespace ps {

class EventLoop {
 public:
  using FdCb = std::function<void(uint32_t events)>;
  using TimerCb = std::function<void()>;
  using TimerId = uint64_t;

  EventLoop();
  ~EventLoop();
  EventLoop(const EventLoop&) = delete;
  EventLoop& operator=(const EventLoop&) = delete;

  // The loop does not own fd. Callback may remove itself.
  bool add_fd(int fd, uint32_t events, FdCb cb);
  bool mod_fd(int fd, uint32_t events);
  void remove_fd(int fd);

  // One-shot (interval_ms==0) or repeating timer. slack_ms lets the loop fire it early to share a wakeup.
  TimerId add_timer(uint64_t delay_ms, uint64_t interval_ms, TimerCb cb, uint64_t slack_ms = 20);
  void cancel_timer(TimerId id);
  bool timer_active(TimerId id) const { return timers_.count(id) != 0; }
  size_t timer_count() const { return timers_.size(); }

  void defer(std::function<void()> fn) { deferred_.push_back(std::move(fn)); }
  void run();
  void quit(int code = 0) {
    quit_ = true;
    code_ = code;
  }
  // Run a single iteration, blocking at most timeout_ms (-1 = until something happens). Tests use this.
  void run_once(int timeout_ms);
  uint64_t wakeups() const { return wakeups_; }

 private:
  struct Timer {
    uint64_t deadline, interval, slack;
    TimerCb cb;
  };
  void rearm();
  void fire_timers();
  void flush_deferred();

  Fd ep_, tfd_;
  std::unordered_map<int, FdCb> fds_;
  std::map<TimerId, Timer> timers_;
  TimerId next_id_ = 1;
  std::vector<std::function<void()>> deferred_;
  bool quit_ = false;
  int code_ = 0;
  uint64_t wakeups_ = 0;
  uint64_t armed_for_ = 0;  // absolute ms deadline currently programmed, 0 = disarmed
  friend struct LoopTest;
};

}  // namespace ps
