// SPDX-License-Identifier: MIT
#pragma once
#include "core/loop.hpp"
#include "core/signal.hpp"

namespace ps {

class Battery {
 public:
  explicit Battery(EventLoop& loop) : loop_(loop) {}
  ~Battery();
  bool start();  // false => no battery present (desktop): modules hide themselves
  bool present() const { return present_; }
  int percent() const { return pct_; }
  bool charging() const { return charging_; }
  bool plugged() const { return ac_; }
  int minutes_left() const { return mins_; }
  Signal changed;

  // pure helper for tests
  static void parse(const std::string& status, int capacity, bool& charging);
  void set_sysfs_root(const std::string& r) { root_ = r; }
  void read_now();

 private:
  EventLoop& loop_;
  std::string root_ = "/sys/class/power_supply";
  std::string bat_dir_;
  bool present_ = false, charging_ = false, ac_ = false;
  int pct_ = 0, mins_ = -1;
  Fd nl_;
  EventLoop::TimerId slow_ = 0;
};

}  // namespace ps
