// SPDX-License-Identifier: MIT
#include "services/sysinfo.hpp"

#include <dirent.h>
#include <sys/inotify.h>

#include <algorithm>
#include <functional>
#include <cmath>
#include <cstring>

namespace ps {

SysInfo::~SysInfo() {
  for (auto* s : slots_) sd_bus_slot_unref(s);
  if (inotify_) loop_.remove_fd(inotify_.get());
}

static long rd(const std::string& p, long d = 0) {
  std::string t;
  return read_file(p, t) ? std::atol(t.c_str()) : d;
}

void SysInfo::read_brightness() {
  long old = br_;
  br_ = rd(bl_dir_ + "/brightness", br_);
  if (br_ != old) brightness_changed.emit();
}

float SysInfo::brightness() const { return max_br_ > 0 ? float(br_) / float(max_br_) : 0.f; }

void SysInfo::set_brightness(float v) {
  if (max_br_ <= 0) return;
  v = std::clamp(v, 0.02f, 1.f);  // never let the user black out the panel completely
  long val = std::lround(v * float(max_br_));
  br_ = val;
  // Unprivileged write goes through logind (no root, no udev rules needed)
  if (sys_) {
    int r = sd_bus_call_method(sys_.get(), "org.freedesktop.login1", "/org/freedesktop/login1/session/auto", "org.freedesktop.login1.Session",
                               "SetBrightness", nullptr, nullptr, "ssu", "backlight", bl_name_.c_str(), uint32_t(val));
    if (r < 0) LOGD("sysinfo", "SetBrightness: %s", strerror(-r));
  }
  brightness_changed.emit();
}

void SysInfo::read_nm() {
  if (!sys_) return;
  sd_bus_error err = SD_BUS_ERROR_NULL;
  int w = 0;
  uint32_t state = 0;
  nm_ok_ = sd_bus_get_property_trivial(sys_.get(), "org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager",
                                       "org.freedesktop.NetworkManager", "State", &err, 'u', &state) >= 0;
  sd_bus_error_free(&err);
  if (!nm_ok_) return;
  sd_bus_get_property_trivial(sys_.get(), "org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager", "org.freedesktop.NetworkManager",
                              "WirelessEnabled", nullptr, 'b', &w);
  wifi_on_ = w;
  NetKind k = NetKind::None;
  std::string name;
  char* conn = nullptr;
  if (state >= 50 && sd_bus_get_property_string(sys_.get(), "org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager",
                                                "org.freedesktop.NetworkManager", "PrimaryConnection", nullptr, &conn) >= 0 && conn) {
    char *type = nullptr, *id = nullptr;
    if (std::strcmp(conn, "/") != 0) {
      sd_bus_get_property_string(sys_.get(), "org.freedesktop.NetworkManager", conn, "org.freedesktop.NetworkManager.Connection.Active", "Type", nullptr, &type);
      sd_bus_get_property_string(sys_.get(), "org.freedesktop.NetworkManager", conn, "org.freedesktop.NetworkManager.Connection.Active", "Id", nullptr, &id);
      if (type) k = std::strstr(type, "wireless") ? NetKind::Wifi : NetKind::Wired;
      if (id) name = id;
    }
    free(type);
    free(id);
  }
  free(conn);
  if (k != net_ || name != net_name_) {
    net_ = k;
    net_name_ = name;
    net_changed.emit();
  }
}

void SysInfo::set_wifi_enabled(bool on) {
  if (!sys_ || !nm_ok_) return;
  sd_bus_set_property(sys_.get(), "org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager", "org.freedesktop.NetworkManager",
                      "WirelessEnabled", nullptr, "b", int(on));
  wifi_on_ = on;
  net_changed.emit();
}

void SysInfo::read_profile() {
  if (!sys_) return;
  char* p = nullptr;
  if (sd_bus_get_property_string(sys_.get(), "net.hadess.PowerProfiles", "/net/hadess/PowerProfiles", "net.hadess.PowerProfiles", "ActiveProfile",
                                 nullptr, &p) >= 0 && p) {
    if (profile_ != p) {
      profile_ = p;
      profile_changed.emit();
    }
  }
  free(p);
}
void SysInfo::cycle_profile() {
  if (profile_.empty() || !sys_) return;
  std::string next = profile_ == "power-saver" ? "balanced" : profile_ == "balanced" ? "performance" : "power-saver";
  if (sd_bus_set_property(sys_.get(), "net.hadess.PowerProfiles", "/net/hadess/PowerProfiles", "net.hadess.PowerProfiles", "ActiveProfile",
                          nullptr, "s", next.c_str()) >= 0) {
    profile_ = next;
    profile_changed.emit();
  }
}

// ---- Bluetooth (BlueZ) ----------------------------------------------------------------------------------------------
// One GetManagedObjects call (without activating bluetoothd) gives adapter power + connected devices. It runs at start
// and on BlueZ PropertiesChanged signals only.
void SysInfo::read_bluetooth() {
  if (!sys_) return;
  sd_bus_message* m = nullptr;
  sd_bus_message* reply = nullptr;
  sd_bus_error err = SD_BUS_ERROR_NULL;
  bool ok = false, on = false;
  int conn = 0;
  std::string dev, path;
  if (sd_bus_message_new_method_call(sys_.get(), &m, "org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects") >= 0) {
    sd_bus_message_set_auto_start(m, 0);
    if (sd_bus_call(sys_.get(), m, 500000, &err, &reply) >= 0 && reply &&
        sd_bus_message_enter_container(reply, 'a', "{oa{sa{sv}}}") >= 0) {
      const char* opath;
      while (sd_bus_message_enter_container(reply, 'e', "oa{sa{sv}}") > 0) {
        sd_bus_message_read(reply, "o", &opath);
        sd_bus_message_enter_container(reply, 'a', "{sa{sv}}");
        const char* iface;
        while (sd_bus_message_enter_container(reply, 'e', "sa{sv}") > 0) {
          sd_bus_message_read(reply, "s", &iface);
          const bool is_adapter = std::strcmp(iface, "org.bluez.Adapter1") == 0, is_dev = std::strcmp(iface, "org.bluez.Device1") == 0;
          if (is_adapter && !ok) {
            ok = true;
            path = opath;
          }
          bool connected = false;
          std::string alias;
          sd_bus_message_enter_container(reply, 'a', "{sv}");
          const char* key;
          while (sd_bus_message_enter_container(reply, 'e', "sv") > 0) {
            sd_bus_message_read(reply, "s", &key);
            char type = 0;
            const char* contents = nullptr;
            sd_bus_message_peek_type(reply, &type, &contents);
            bool handled = false;
            if (contents && contents[0] == 'b' && ((is_adapter && !std::strcmp(key, "Powered")) || (is_dev && !std::strcmp(key, "Connected")))) {
              int v = 0;
              sd_bus_message_enter_container(reply, 'v', "b");
              sd_bus_message_read(reply, "b", &v);
              sd_bus_message_exit_container(reply);
              if (is_adapter) on = v;
              else connected = v;
              handled = true;
            } else if (contents && contents[0] == 's' && is_dev && !std::strcmp(key, "Alias")) {
              const char* s = nullptr;
              sd_bus_message_enter_container(reply, 'v', "s");
              sd_bus_message_read(reply, "s", &s);
              sd_bus_message_exit_container(reply);
              if (s) alias = s;
              handled = true;
            }
            if (!handled) sd_bus_message_skip(reply, "v");
            sd_bus_message_exit_container(reply);
          }
          sd_bus_message_exit_container(reply);  // a{sv}
          sd_bus_message_exit_container(reply);  // sa{sv}
          if (is_dev && connected) {
            if (conn++ == 0) dev = alias;
          }
        }
        sd_bus_message_exit_container(reply);  // a{sa{sv}}
        sd_bus_message_exit_container(reply);  // oa{...}
      }
    }
  }
  sd_bus_error_free(&err);
  sd_bus_message_unref(m);
  sd_bus_message_unref(reply);
  if (ok != bt_ok_ || on != bt_on_ || dev != bt_dev_ || conn != bt_conn_) {
    bt_ok_ = ok;
    bt_on_ = on;
    bt_dev_ = dev;
    bt_conn_ = conn;
    bt_path_ = path;
    bt_changed.emit();
  } else bt_path_ = path;
}

void SysInfo::set_bluetooth_enabled(bool on) {
  if (!sys_ || !bt_ok_ || bt_path_.empty()) return;
  if (sd_bus_set_property(sys_.get(), "org.bluez", bt_path_.c_str(), "org.bluez.Adapter1", "Powered", nullptr, "b", int(on)) >= 0) {
    bt_on_ = on;
    if (!on) {
      bt_conn_ = 0;
      bt_dev_.clear();
    }
    bt_changed.emit();
  }
}

static int on_props(sd_bus_message*, void* u, sd_bus_error*) {
  auto* f = static_cast<std::function<void()>*>(u);
  (*f)();
  return 0;
}

void SysInfo::start() {
  if (DIR* d = opendir("/sys/class/backlight")) {
    while (auto* e = readdir(d)) {
      std::string n = e->d_name;
      if (n[0] == '.') continue;
      bl_name_ = n;
      bl_dir_ = "/sys/class/backlight/" + n;
      break;
    }
    closedir(d);
  }
  if (!bl_dir_.empty()) {
    max_br_ = rd(bl_dir_ + "/max_brightness");
    br_ = rd(bl_dir_ + "/brightness");
    // external changes (Fn keys, other tools): inotify on the attribute, zero polling
    Fd in(inotify_init1(IN_CLOEXEC | IN_NONBLOCK));
    if (in && inotify_add_watch(in.get(), (bl_dir_ + "/brightness").c_str(), IN_MODIFY) >= 0) {
      inotify_ = std::move(in);
      loop_.add_fd(inotify_.get(), EPOLLIN, [this](uint32_t) {
        char b[512];
        while (read(inotify_.get(), b, sizeof b) > 0) {
        }
        read_brightness();
      });
    }
  }
  if (!sys_.open(loop_, true)) return;
  static std::function<void()> on_nm, on_pp;  // lifetime = process; one SysInfo exists
  on_nm = [this] { read_nm(); };
  on_pp = [this] { read_profile(); };
  sd_bus_slot* s = nullptr;
  if (sd_bus_match_signal(sys_.get(), &s, "org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager", "org.freedesktop.DBus.Properties",
                          "PropertiesChanged", on_props, &on_nm) >= 0) slots_.push_back(s);
  s = nullptr;
  if (sd_bus_match_signal(sys_.get(), &s, "net.hadess.PowerProfiles", "/net/hadess/PowerProfiles", "org.freedesktop.DBus.Properties",
                          "PropertiesChanged", on_props, &on_pp) >= 0) slots_.push_back(s);
  static std::function<void()> on_bt;
  on_bt = [this] { read_bluetooth(); };
  s = nullptr;
  if (sd_bus_match_signal(sys_.get(), &s, "org.bluez", nullptr, "org.freedesktop.DBus.Properties", "PropertiesChanged", on_props, &on_bt) >= 0) slots_.push_back(s);
  read_nm();
  read_profile();
  read_bluetooth();
}

int SysInfo::mem_percent() {
  std::string t;
  if (!read_file("/proc/meminfo", t)) return 0;
  long total = 0, avail = 0;
  for (auto& l : split(t, '\n')) {
    if (l.rfind("MemTotal:", 0) == 0) total = std::atol(l.c_str() + 9);
    if (l.rfind("MemAvailable:", 0) == 0) avail = std::atol(l.c_str() + 13);
  }
  return total > 0 ? int(100.0 * double(total - avail) / double(total)) : 0;
}
float SysInfo::load1() {
  std::string t;
  return read_file("/proc/loadavg", t) ? float(std::atof(t.c_str())) : 0.f;
}
std::string SysInfo::uptime_text() {
  std::string t;
  if (!read_file("/proc/uptime", t)) return "";
  long s = std::atol(t.c_str());
  char b[48];
  if (s >= 86400) std::snprintf(b, sizeof b, "%ldd %ldh", s / 86400, (s % 86400) / 3600);
  else std::snprintf(b, sizeof b, "%ldh %ldm", s / 3600, (s % 3600) / 60);
  return b;
}

}  // namespace ps
