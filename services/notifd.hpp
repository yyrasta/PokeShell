// SPDX-License-Identifier: MIT
// org.freedesktop.Notifications server (spec 1.2) on the session bus.
#pragma once
#include <deque>
#include <string>
#include <vector>

#include "core/signal.hpp"
#include "services/bus.hpp"

namespace ps {

struct Notification {
  uint32_t id = 0;
  std::string app, summary, body, icon, desktop_entry;
  int urgency = 1;  // 0 low 1 normal 2 critical
  int expire_ms = -1;
  std::vector<std::pair<std::string, std::string>> actions;  // key,label
  uint64_t time_ms = 0;  // wall clock
  bool transient = false;
};

class NotifD {
 public:
  explicit NotifD(EventLoop& loop) : loop_(loop) {}
  bool start();  // false if the name is already owned (another daemon running)
  Signal added;   // last_added() valid
  Signal closed;  // last_closed_id() valid
  const Notification& last_added() const { return last_; }
  uint32_t last_closed_id() const { return closed_id_; }
  const std::deque<Notification>& history() const { return history_; }
  void close(uint32_t id, uint32_t reason = 2);
  void invoke(uint32_t id, const std::string& key);
  void clear_history();
  void remove_history(uint32_t id);
  void remove_app_history(const std::string& app);
  bool dnd = false;
  size_t unread() const { return unread_; }
  void mark_read() { unread_ = 0; }

  // markup stripping is public for tests
  static std::string strip_markup(const std::string& s);
  uint32_t add(Notification n);  // also used by `ctl notify` and tests

 private:
  static int m_notify(sd_bus_message* m, void* u, sd_bus_error* e);
  static int m_close(sd_bus_message* m, void* u, sd_bus_error* e);
  static int m_caps(sd_bus_message* m, void* u, sd_bus_error* e);
  static int m_info(sd_bus_message* m, void* u, sd_bus_error* e);
  EventLoop& loop_;
  Bus bus_;
  std::deque<Notification> history_;
  Notification last_;
  uint32_t next_id_ = 1, closed_id_ = 0;
  size_t unread_ = 0;
};

}  // namespace ps
