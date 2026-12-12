// SPDX-License-Identifier: MIT
// Brightness (sysfs + logind), network state (NetworkManager), power profile (power-profiles-daemon), memory/load.
// Every piece degrades to "unavailable" on its own; nothing here is required to start the shell.
#pragma once
#include <string>
#include <vector>

#include "core/signal.hpp"
#include "services/bus.hpp"

namespace ps {

enum class NetKind { Unknown, None, Wifi, Wired };

class SysInfo {
 public:
  explicit SysInfo(EventLoop& loop) : loop_(loop) {}
  ~SysInfo();
  void start();

  // brightness
  bool has_brightness() const { return max_br_ > 0; }
  float brightness() const;  // 0..1
  void set_brightness(float v);
  Signal brightness_changed;

  // network
  NetKind net_kind() const { return net_; }
  const std::string& net_name() const { return net_name_; }
  bool wifi_enabled() const { return wifi_on_; }
  bool has_network_manager() const { return nm_ok_; }
  void set_wifi_enabled(bool on);
  Signal net_changed;

  // bluetooth (BlueZ over the system bus; absent => has_bluetooth() false)
  bool has_bluetooth() const { return bt_ok_; }
  bool bluetooth_enabled() const { return bt_on_; }
  const std::string& bluetooth_device() const { return bt_dev_; }  // first connected device (alias)
  int bluetooth_connected() const { return bt_conn_; }
  void set_bluetooth_enabled(bool on);
  void read_bluetooth();
  Signal bt_changed;

  // power profile
  bool has_profiles() const { return !profile_.empty(); }
  const std::string& profile() const { return profile_; }
  void cycle_profile();
  Signal profile_changed;

  // cheap snapshots, read on demand only (control center open)
  static int mem_percent();
  static float load1();
  static std::string uptime_text();

 private:
  void read_brightness();
  void read_nm();
  void read_profile();
  EventLoop& loop_;
  Bus sys_;
  std::string bl_dir_, bl_name_;
  long max_br_ = 0, br_ = 0;
  NetKind net_ = NetKind::Unknown;
  std::string net_name_, profile_;
  bool wifi_on_ = false, nm_ok_ = false;
  bool bt_ok_ = false, bt_on_ = false;
  std::string bt_dev_, bt_path_;
  int bt_conn_ = 0;
  std::vector<sd_bus_slot*> slots_;
  Fd inotify_;
};

}  // namespace ps
