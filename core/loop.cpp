// SPDX-License-Identifier: MIT
#include "core/loop.hpp"

#include <sys/timerfd.h>

#include <cerrno>
#include <vector>

namespace ps {

EventLoop::EventLoop() {
  ep_.reset(epoll_create1(EPOLL_CLOEXEC));
  tfd_.reset(timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK));
  add_fd(tfd_.get(), EPOLLIN, [this](uint32_t) {
    uint64_t n;
    while (read(tfd_.get(), &n, sizeof n) > 0) {
    }
    armed_for_ = 0;
    fire_timers();
  });
}
EventLoop::~EventLoop() = default;

bool EventLoop::add_fd(int fd, uint32_t events, FdCb cb) {
  epoll_event ev{};
  ev.events = events;
  ev.data.fd = fd;
  if (epoll_ctl(ep_.get(), EPOLL_CTL_ADD, fd, &ev) < 0) return false;
  fds_[fd] = std::move(cb);
  return true;
}
bool EventLoop::mod_fd(int fd, uint32_t events) {
  epoll_event ev{};
  ev.events = events;
  ev.data.fd = fd;
  return epoll_ctl(ep_.get(), EPOLL_CTL_MOD, fd, &ev) == 0;
}
void EventLoop::remove_fd(int fd) {
  epoll_ctl(ep_.get(), EPOLL_CTL_DEL, fd, nullptr);
  fds_.erase(fd);
}

EventLoop::TimerId EventLoop::add_timer(uint64_t delay_ms, uint64_t interval_ms, TimerCb cb, uint64_t slack_ms) {
  TimerId id = next_id_++;
  timers_[id] = Timer{mono_ms() + delay_ms, interval_ms, slack_ms, std::move(cb)};
  rearm();
  return id;
}
void EventLoop::cancel_timer(TimerId id) {
  if (timers_.erase(id)) rearm();
}

void EventLoop::rearm() {
  uint64_t earliest = 0;
  for (auto& [id, t] : timers_)
    if (!earliest || t.deadline < earliest) earliest = t.deadline;
  if (earliest == armed_for_) return;
  itimerspec its{};
  if (earliest) {
    uint64_t now = mono_ms();
    uint64_t d = earliest > now ? earliest - now : 1;
    its.it_value.tv_sec = time_t(d / 1000);
    its.it_value.tv_nsec = long(d % 1000) * 1000000L;
  }  // zero it_value disarms
  timerfd_settime(tfd_.get(), 0, &its, nullptr);
  armed_for_ = earliest;
}

void EventLoop::fire_timers() {
  const uint64_t now = mono_ms();
  std::vector<TimerId> due;
  for (auto& [id, t] : timers_)
    if (t.deadline <= now + t.slack) due.push_back(id);
  for (TimerId id : due) {
    auto it = timers_.find(id);
    if (it == timers_.end()) continue;  // cancelled by an earlier callback
    TimerCb cb = it->second.cb;
    if (it->second.interval) it->second.deadline = now + it->second.interval;
    else timers_.erase(it);
    cb();
  }
  rearm();
}

void EventLoop::flush_deferred() {
  while (!deferred_.empty()) {
    auto batch = std::move(deferred_);
    deferred_.clear();
    for (auto& f : batch) f();
  }
}

void EventLoop::run_once(int timeout_ms) {
  flush_deferred();
  epoll_event evs[16];
  int n = epoll_wait(ep_.get(), evs, 16, timeout_ms);
  if (n < 0) return;
  ++wakeups_;
  for (int i = 0; i < n; ++i) {
    auto it = fds_.find(evs[i].data.fd);
    if (it == fds_.end()) continue;
    FdCb cb = it->second;  // copy: callback may remove_fd itself
    cb(evs[i].events);
  }
  flush_deferred();
}

void EventLoop::run() {
  while (!quit_) run_once(-1);
}

}  // namespace ps
