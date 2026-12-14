// SPDX-License-Identifier: MIT
// Wi-Fi + Bluetooth selectors' backend: NetworkManager and BlueZ over the system bus.
// Nothing runs at idle: the bus connection, signal matches, scans and the pairing agent exist only between
// acquire() and release() (i.e. while a selector page is on screen). All calls are real D-Bus calls; when a service
// is missing the corresponding `*_available()` is false and lists stay empty (no placeholder data).
#pragma once
#include <string>
#include <utility>
#include <vector>

#include "core/signal.hpp"
#include "services/bus.hpp"

namespace ps {

struct WifiAp {
  std::string path, ssid;
  int strength = 0;     // 0..100
  bool secured = false;
  bool active = false;  // currently connected to this one
  bool known = false;   // a saved NetworkManager profile exists
  std::string security; // "Open", "WPA2", "WPA3", "WPA", "WEP", "802.1X"
};

struct BtDevice {
  std::string path, name, addr, icon, kind;  // kind: audio | input | phone | computer | other
  bool paired = false, connected = false, trusted = false;
  int battery = -1;  // percent, -1 = unknown
  int rssi = 0;      // 0 = unknown (not in range)
};

class NetBt {
 public:
  explicit NetBt(EventLoop& loop) : loop_(loop) {}
  ~NetBt();

  // Reference counted: the first acquire opens the bus, the last release tears everything down.
  void acquire();
  void release();
  bool active() const { return users_ > 0; }

  // ---- Wi-Fi
  bool wifi_available() const { return wifi_dev_ != ""; }
  bool wifi_enabled() const { return wifi_on_; }
  const std::vector<WifiAp>& aps() const { return aps_; }
  const std::string& wifi_status() const { return wifi_status_; }  // "", "Connecting to X…", "Connected", "Failed: …"
  bool wifi_busy() const { return wifi_busy_; }
  void wifi_refresh();
  void wifi_scan();
  void wifi_set_enabled(bool on);
  void wifi_connect(const std::string& ssid, const std::string& password);  // empty password: saved profile / open network
  void wifi_disconnect();
  void wifi_forget(const std::string& ssid);
  Signal wifi_changed;

  // ---- Bluetooth
  bool bt_available() const { return bt_adapter_ != ""; }
  bool bt_enabled() const { return bt_on_; }
  bool bt_scanning() const { return bt_scanning_; }
  const std::vector<BtDevice>& bt_devices() const { return bt_devs_; }
  const std::string& bt_status() const { return bt_status_; }
  const std::string& bt_busy_path() const { return bt_busy_; }
  void bt_refresh();
  void bt_set_enabled(bool on);
  void bt_scan(bool on);
  void bt_pair(const std::string& path);  // pair -> trust -> connect
  void bt_connect(const std::string& path);
  void bt_disconnect(const std::string& path);
  void bt_remove(const std::string& path);
  Signal bt_changed;

  // used by the sd-bus callbacks
  void on_wifi_signal();
  void on_bt_signal();
  void wifi_device_state(unsigned state, unsigned reason);
  void bt_async_done(const std::string& what, const std::string& path, const char* err_msg);
  void wifi_async_done(const char* err_msg, const std::string& created_profile);
  void set_wifi_status(const std::string& s) { wifi_status_ = s; }

 private:
  void open_bus();
  void close_bus();
  void schedule(bool wifi);
  void register_agent();
  Bus bus_;
  EventLoop& loop_;
  int users_ = 0;
  std::vector<sd_bus_slot*> slots_;
  uint64_t wifi_timer_ = 0, bt_timer_ = 0;

  std::string wifi_dev_;
  bool wifi_on_ = false, wifi_busy_ = false;
  std::vector<WifiAp> aps_;
  std::string wifi_status_, pending_ssid_, pending_profile_;
  std::vector<std::pair<std::string, std::string>> known_;  // ssid -> saved profile path

  std::string bt_adapter_, bt_status_, bt_busy_;
  bool bt_on_ = false, bt_scanning_ = false, bt_we_scan_ = false, agent_registered_ = false;
  std::vector<BtDevice> bt_devs_;
};

}  // namespace ps
