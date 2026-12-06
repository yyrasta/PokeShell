// SPDX-License-Identifier: MIT
// Thin RAII wrapper that drives an sd_bus connection from the shell's epoll loop (no extra thread, no GLib).
#pragma once
#include <systemd/sd-bus.h>

#include "core/loop.hpp"

namespace ps {

class Bus {
 public:
  Bus() = default;
  ~Bus() { close(); }
  Bus(const Bus&) = delete;
  Bus& operator=(const Bus&) = delete;

  bool open(EventLoop& loop, bool system) {
    loop_ = &loop;
    int r = system ? sd_bus_open_system(&bus_) : sd_bus_open_user(&bus_);
    if (r < 0) {
      LOGW("dbus", "cannot open %s bus: %s", system ? "system" : "session", strerror(-r));
      bus_ = nullptr;
      return false;
    }
    fd_ = sd_bus_get_fd(bus_);
    loop.add_fd(fd_, EPOLLIN, [this](uint32_t) { pump(); });
    update();
    return true;
  }
  void close() {
    if (!bus_) return;
    if (timer_) loop_->cancel_timer(timer_);
    loop_->remove_fd(fd_);
    sd_bus_flush_close_unref(bus_);
    bus_ = nullptr;
  }
  sd_bus* get() const { return bus_; }
  explicit operator bool() const { return bus_ != nullptr; }
  void pump() {
    if (!bus_) return;
    int r;
    while ((r = sd_bus_process(bus_, nullptr)) > 0) {
    }
    if (r < 0) LOGW("dbus", "process: %s", strerror(-r));
    update();
  }
  // Call after issuing requests so the outgoing queue is flushed and timeouts re-armed.
  void update() {
    if (!bus_) return;
    sd_bus_flush(bus_);
    uint64_t usec = 0;
    if (sd_bus_get_timeout(bus_, &usec) >= 0 && usec != UINT64_MAX) {
      timespec ts;
      clock_gettime(CLOCK_MONOTONIC, &ts);
      uint64_t now = uint64_t(ts.tv_sec) * 1000000 + uint64_t(ts.tv_nsec) / 1000;
      uint64_t d = usec > now ? (usec - now) / 1000 + 1 : 1;
      if (timer_) loop_->cancel_timer(timer_);
      timer_ = loop_->add_timer(d, 0, [this] {
        timer_ = 0;
        pump();
      }, 50);
    }
  }

 private:
  sd_bus* bus_ = nullptr;
  EventLoop* loop_ = nullptr;
  int fd_ = -1;
  EventLoop::TimerId timer_ = 0;
};

}  // namespace ps
