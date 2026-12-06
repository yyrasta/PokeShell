// SPDX-License-Identifier: MIT
#include "services/battery.hpp"

#include <dirent.h>
#include <linux/netlink.h>
#include <sys/socket.h>

#include <cstring>

namespace ps {

Battery::~Battery() {
  if (nl_) loop_.remove_fd(nl_.get());
  if (slow_) loop_.cancel_timer(slow_);
}

static long read_long(const std::string& p, long def = -1) {
  std::string t;
  if (!read_file(p, t)) return def;
  return std::atol(t.c_str());
}

void Battery::parse(const std::string& status, int, bool& charging) {
  std::string s = trim(status);
  charging = s == "Charging";
}

void Battery::read_now() {
  int old_pct = pct_;
  bool old_chg = charging_, old_ac = ac_;
  std::string t;
  if (!bat_dir_.empty()) {
    pct_ = int(read_long(bat_dir_ + "/capacity", pct_));
    if (read_file(bat_dir_ + "/status", t)) parse(t, pct_, charging_);
    long now = read_long(bat_dir_ + "/energy_now", read_long(bat_dir_ + "/charge_now"));
    long rate = read_long(bat_dir_ + "/power_now", read_long(bat_dir_ + "/current_now"));
    long full = read_long(bat_dir_ + "/energy_full", read_long(bat_dir_ + "/charge_full"));
    mins_ = -1;
    if (rate > 0 && now >= 0) {
      if (!charging_) mins_ = int(60.0 * double(now) / double(rate));
      else if (full > now) mins_ = int(60.0 * double(full - now) / double(rate));
    }
  }
  ac_ = false;
  if (DIR* d = opendir(root_.c_str())) {
    while (auto* e = readdir(d)) {
      std::string n = e->d_name;
      if (n == "." || n == "..") continue;
      std::string ty;
      if (read_file(root_ + "/" + n + "/type", ty) && trim(ty) == "Mains" && read_long(root_ + "/" + n + "/online", 0) == 1) ac_ = true;
    }
    closedir(d);
  }
  if (pct_ != old_pct || charging_ != old_chg || ac_ != old_ac) changed.emit();
}

bool Battery::start() {
  if (DIR* d = opendir(root_.c_str())) {
    while (auto* e = readdir(d)) {
      std::string n = e->d_name, ty;
      if (read_file(root_ + "/" + n + "/type", ty) && trim(ty) == "Battery") {
        bat_dir_ = root_ + "/" + n;
        break;
      }
    }
    closedir(d);
  }
  present_ = !bat_dir_.empty();
  if (!present_) return false;
  read_now();
  // Event-driven: raw kernel uevents (power_supply "change"). The slow timer is only a safety net for drivers
  // that do not emit them often (5 s slack so it coalesces with other wakeups).
  Fd nl(socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_KOBJECT_UEVENT));
  if (nl) {
    sockaddr_nl sa{};
    sa.nl_family = AF_NETLINK;
    sa.nl_groups = 1;
    if (bind(nl.get(), reinterpret_cast<sockaddr*>(&sa), sizeof sa) == 0) {
      nl_ = std::move(nl);
      loop_.add_fd(nl_.get(), EPOLLIN, [this](uint32_t) {
        char buf[4096];
        bool relevant = false;
        ssize_t n;
        while ((n = recv(nl_.get(), buf, sizeof buf - 1, 0)) > 0) {
          buf[n] = 0;
          if (std::strstr(buf, "SUBSYSTEM=power_supply")) relevant = true;
        }
        if (relevant) read_now();
      });
    }
  }
  slow_ = loop_.add_timer(60000, 60000, [this] { read_now(); }, 5000);
  return true;
}

}  // namespace ps
