// SPDX-License-Identifier: MIT
#include "services/netbt.hpp"

#include <algorithm>
#include <cstring>
#include <functional>


namespace ps {

namespace {
constexpr const char* NM = "org.freedesktop.NetworkManager";
constexpr const char* NM_PATH = "/org/freedesktop/NetworkManager";
constexpr const char* NM_DEV = "org.freedesktop.NetworkManager.Device";
constexpr const char* NM_WIFI = "org.freedesktop.NetworkManager.Device.Wireless";
constexpr const char* NM_AP = "org.freedesktop.NetworkManager.AccessPoint";
constexpr const char* NM_SETTINGS = "/org/freedesktop/NetworkManager/Settings";
constexpr const char* BZ = "org.bluez";
constexpr const char* AGENT_PATH = "/org/pokeshell/agent";

struct Err {
  sd_bus_error e = SD_BUS_ERROR_NULL;
  ~Err() { sd_bus_error_free(&e); }
};

// Walk an a{sv}; `fn` returns true when it consumed the value, otherwise the value is skipped.
using PropFn = std::function<bool(const char* key, sd_bus_message* m)>;
void parse_dict(sd_bus_message* m, const PropFn& fn) {
  if (sd_bus_message_enter_container(m, 'a', "{sv}") < 0) return;
  while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
    const char* k = nullptr;
    sd_bus_message_read(m, "s", &k);
    char type = 0;
    const char* sig = nullptr;
    sd_bus_message_peek_type(m, &type, &sig);
    sd_bus_message_enter_container(m, 'v', sig);
    if (!k || !fn(k, m)) sd_bus_message_skip(m, sig);
    sd_bus_message_exit_container(m);
    sd_bus_message_exit_container(m);
  }
  sd_bus_message_exit_container(m);
}

bool get_all(sd_bus* b, const char* dest, const char* path, const char* iface, const PropFn& fn) {
  sd_bus_message* m = nullptr;
  Err err;
  if (sd_bus_call_method(b, dest, path, "org.freedesktop.DBus.Properties", "GetAll", &err.e, &m, "s", iface) < 0) return false;
  parse_dict(m, fn);
  sd_bus_message_unref(m);
  return true;
}

std::string ay_to_string(sd_bus_message* m) {
  const void* p = nullptr;
  size_t n = 0;
  if (sd_bus_message_read_array(m, 'y', &p, &n) < 0) return {};
  return std::string(static_cast<const char*>(p), n);
}

bool read_paths(sd_bus_message* m, std::vector<std::string>& out) {
  if (sd_bus_message_enter_container(m, 'a', "o") < 0) return false;
  const char* p;
  while (sd_bus_message_read(m, "o", &p) > 0) out.emplace_back(p);
  sd_bus_message_exit_container(m);
  return true;
}

// ---- dict builders for AddAndActivateConnection
int d_open(sd_bus_message* m, const char* section) {
  sd_bus_message_open_container(m, 'e', "sa{sv}");
  sd_bus_message_append(m, "s", section);
  return sd_bus_message_open_container(m, 'a', "{sv}");
}
void d_close(sd_bus_message* m) {
  sd_bus_message_close_container(m);
  sd_bus_message_close_container(m);
}
void d_str(sd_bus_message* m, const char* k, const char* v) {
  sd_bus_message_open_container(m, 'e', "sv");
  sd_bus_message_append(m, "s", k);
  sd_bus_message_open_container(m, 'v', "s");
  sd_bus_message_append(m, "s", v);
  sd_bus_message_close_container(m);
  sd_bus_message_close_container(m);
}
void d_ay(sd_bus_message* m, const char* k, const std::string& v) {
  sd_bus_message_open_container(m, 'e', "sv");
  sd_bus_message_append(m, "s", k);
  sd_bus_message_open_container(m, 'v', "ay");
  sd_bus_message_append_array(m, 'y', v.data(), v.size());
  sd_bus_message_close_container(m);
  sd_bus_message_close_container(m);
}

std::string bt_kind(const std::string& icon) {
  if (icon.rfind("audio", 0) == 0) return "audio";
  if (icon.rfind("input", 0) == 0) return "input";
  if (icon.find("phone") != std::string::npos) return "phone";
  if (icon.find("computer") != std::string::npos) return "computer";
  return "other";
}

struct Async {
  NetBt* self;
  std::string what, path;
};

int wifi_activate_cb(sd_bus_message* reply, void* ud, sd_bus_error*) {
  auto* a = static_cast<Async*>(ud);
  const sd_bus_error* e = sd_bus_message_get_error(reply);
  std::string created = a->path;
  if (e) a->self->wifi_async_done(e->message ? e->message : e->name, created);
  else a->self->wifi_async_done(nullptr, created);
  delete a;
  return 0;
}
int bt_cb(sd_bus_message* reply, void* ud, sd_bus_error*) {
  auto* a = static_cast<Async*>(ud);
  const sd_bus_error* e = sd_bus_message_get_error(reply);
  a->self->bt_async_done(a->what, a->path, e ? (e->message ? e->message : e->name) : nullptr);
  delete a;
  return 0;
}

int on_wifi_sig(sd_bus_message*, void* ud, sd_bus_error*) {
  static_cast<NetBt*>(ud)->on_wifi_signal();
  return 0;
}
int on_bt_sig(sd_bus_message*, void* ud, sd_bus_error*) {
  static_cast<NetBt*>(ud)->on_bt_signal();
  return 0;
}
int on_dev_state(sd_bus_message* m, void* ud, sd_bus_error*) {
  uint32_t ns = 0, os = 0, reason = 0;
  if (sd_bus_message_read(m, "uuu", &ns, &os, &reason) >= 0) static_cast<NetBt*>(ud)->wifi_device_state(ns, reason);
  return 0;
}

// ---- pairing agent (org.bluez.Agent1): just-works / confirmation / passkey display
int ag_ok(sd_bus_message* m, void*, sd_bus_error*) { return sd_bus_reply_method_return(m, nullptr); }
int ag_pin(sd_bus_message* m, void*, sd_bus_error*) { return sd_bus_reply_method_return(m, "s", "0000"); }
int ag_reject(sd_bus_message* m, void*, sd_bus_error*) { return sd_bus_reply_method_errorf(m, "org.bluez.Error.Rejected", "not supported"); }
int ag_passkey(sd_bus_message* m, void* ud, sd_bus_error*) {
  const char* dev;
  uint32_t pass = 0;
  uint16_t entered = 0;
  if (sd_bus_message_read(m, "ouq", &dev, &pass, &entered) >= 0) {
    char b[96];
    std::snprintf(b, sizeof b, "Type %06u on the device, then press Enter", pass);
    static_cast<NetBt*>(ud)->bt_async_done("passkey", b, nullptr);
  }
  return sd_bus_reply_method_return(m, nullptr);
}
const sd_bus_vtable agent_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Release", "", "", ag_ok, 0),
    SD_BUS_METHOD("RequestPinCode", "o", "s", ag_pin, 0),
    SD_BUS_METHOD("DisplayPinCode", "os", "", ag_ok, 0),
    SD_BUS_METHOD("RequestPasskey", "o", "u", ag_reject, 0),
    SD_BUS_METHOD("DisplayPasskey", "ouq", "", ag_passkey, 0),
    SD_BUS_METHOD("RequestConfirmation", "ou", "", ag_ok, 0),
    SD_BUS_METHOD("RequestAuthorization", "o", "", ag_ok, 0),
    SD_BUS_METHOD("AuthorizeService", "os", "", ag_ok, 0),
    SD_BUS_METHOD("Cancel", "", "", ag_ok, 0),
    SD_BUS_VTABLE_END};
}  // namespace

NetBt::~NetBt() { close_bus(); }

void NetBt::acquire() {
  if (users_++ == 0) open_bus();
}
void NetBt::release() {
  if (users_ > 0 && --users_ == 0) close_bus();
}

void NetBt::open_bus() {
  if (!bus_.open(loop_, true)) return;
  sd_bus_slot* s = nullptr;
  if (sd_bus_match_signal(bus_.get(), &s, NM, nullptr, "org.freedesktop.DBus.Properties", "PropertiesChanged", on_wifi_sig, this) >= 0) slots_.push_back(s);
  if (sd_bus_match_signal(bus_.get(), &s, NM, nullptr, NM_WIFI, "AccessPointAdded", on_wifi_sig, this) >= 0) slots_.push_back(s);
  if (sd_bus_match_signal(bus_.get(), &s, NM, nullptr, NM_WIFI, "AccessPointRemoved", on_wifi_sig, this) >= 0) slots_.push_back(s);
  if (sd_bus_match_signal(bus_.get(), &s, NM, nullptr, NM_DEV, "StateChanged", on_dev_state, this) >= 0) slots_.push_back(s);
  if (sd_bus_match_signal(bus_.get(), &s, BZ, nullptr, "org.freedesktop.DBus.Properties", "PropertiesChanged", on_bt_sig, this) >= 0) slots_.push_back(s);
  if (sd_bus_match_signal(bus_.get(), &s, BZ, "/", "org.freedesktop.DBus.ObjectManager", "InterfacesAdded", on_bt_sig, this) >= 0) slots_.push_back(s);
  if (sd_bus_match_signal(bus_.get(), &s, BZ, "/", "org.freedesktop.DBus.ObjectManager", "InterfacesRemoved", on_bt_sig, this) >= 0) slots_.push_back(s);
  wifi_refresh();
  bt_refresh();
  register_agent();
}

void NetBt::close_bus() {
  if (!bus_) return;
  if (bt_we_scan_ && !bt_adapter_.empty()) sd_bus_call_method(bus_.get(), BZ, bt_adapter_.c_str(), "org.bluez.Adapter1", "StopDiscovery", nullptr, nullptr, "");
  if (agent_registered_) sd_bus_call_method(bus_.get(), BZ, "/org/bluez", "org.bluez.AgentManager1", "UnregisterAgent", nullptr, nullptr, "o", AGENT_PATH);
  agent_registered_ = bt_we_scan_ = false;
  if (wifi_timer_) loop_.cancel_timer(wifi_timer_), wifi_timer_ = 0;
  if (bt_timer_) loop_.cancel_timer(bt_timer_), bt_timer_ = 0;
  for (auto* s : slots_) sd_bus_slot_unref(s);
  slots_.clear();
  bus_.close();
  wifi_dev_.clear();
  bt_adapter_.clear();
  aps_.clear();
  bt_devs_.clear();
  known_.clear();
  wifi_busy_ = false;
  bt_busy_.clear();
  bt_scanning_ = false;
}

void NetBt::schedule(bool wifi) {
  uint64_t& t = wifi ? wifi_timer_ : bt_timer_;
  if (t) return;
  t = loop_.add_timer(250, 0, [this, wifi] {
    (wifi ? wifi_timer_ : bt_timer_) = 0;
    if (wifi) wifi_refresh(), wifi_changed.emit();
    else bt_refresh(), bt_changed.emit();
  });
}
void NetBt::on_wifi_signal() { schedule(true); }
void NetBt::on_bt_signal() { schedule(false); }

// ================================ Wi-Fi ====================================================================================
void NetBt::wifi_refresh() {
  if (!bus_) return;
  sd_bus* b = bus_.get();
  aps_.clear();
  known_.clear();
  if (wifi_dev_.empty()) {
    sd_bus_message* m = nullptr;
    Err err;
    std::vector<std::string> devs;
    if (sd_bus_call_method(b, NM, NM_PATH, NM, "GetDevices", &err.e, &m, "") >= 0) {
      read_paths(m, devs);
      sd_bus_message_unref(m);
    }
    for (auto& d : devs) {
      uint32_t type = 0;
      Err e2;
      if (sd_bus_get_property_trivial(b, NM, d.c_str(), NM_DEV, "DeviceType", &e2.e, 'u', &type) >= 0 && type == 2) {
        wifi_dev_ = d;
        break;
      }
    }
  }
  int en = 0;
  Err e3;
  if (sd_bus_get_property_trivial(b, NM, NM_PATH, NM, "WirelessEnabled", &e3.e, 'b', &en) >= 0) wifi_on_ = en;
  if (wifi_dev_.empty()) return;

  // saved profiles: ssid -> path
  {
    sd_bus_message* m = nullptr;
    Err err;
    std::vector<std::string> conns;
    if (sd_bus_call_method(b, NM, NM_SETTINGS, "org.freedesktop.NetworkManager.Settings", "ListConnections", &err.e, &m, "") >= 0) {
      read_paths(m, conns);
      sd_bus_message_unref(m);
    }
    for (auto& c : conns) {
      sd_bus_message* r = nullptr;
      Err e;
      if (sd_bus_call_method(b, NM, c.c_str(), "org.freedesktop.NetworkManager.Settings.Connection", "GetSettings", &e.e, &r, "") < 0) continue;
      std::string type, ssid;
      if (sd_bus_message_enter_container(r, 'a', "{sa{sv}}") >= 0) {
        while (sd_bus_message_enter_container(r, 'e', "sa{sv}") > 0) {
          const char* sec = nullptr;
          sd_bus_message_read(r, "s", &sec);
          const bool is_conn = sec && !std::strcmp(sec, "connection"), is_wl = sec && !std::strcmp(sec, "802-11-wireless");
          parse_dict(r, [&](const char* k, sd_bus_message* mm) {
            if (is_conn && !std::strcmp(k, "type")) {
              const char* v = nullptr;
              sd_bus_message_read(mm, "s", &v);
              if (v) type = v;
              return true;
            }
            if (is_wl && !std::strcmp(k, "ssid")) {
              ssid = ay_to_string(mm);
              return true;
            }
            return false;
          });
          sd_bus_message_exit_container(r);
        }
        sd_bus_message_exit_container(r);
      }
      sd_bus_message_unref(r);
      if (type == "802-11-wireless" && !ssid.empty()) known_.emplace_back(ssid, c);
    }
  }

  std::string active_ap;
  {
    Err e;
    sd_bus_message* r = nullptr;
    if (sd_bus_get_property(b, NM, wifi_dev_.c_str(), NM_WIFI, "ActiveAccessPoint", &e.e, &r, "o") >= 0 && r) {
      const char* v = nullptr;
      if (sd_bus_message_read(r, "o", &v) >= 0 && v && std::strcmp(v, "/") != 0) active_ap = v;
      sd_bus_message_unref(r);
    }
  }
  std::vector<std::string> ap_paths;
  {
    sd_bus_message* m = nullptr;
    Err err;
    if (sd_bus_call_method(b, NM, wifi_dev_.c_str(), NM_WIFI, "GetAllAccessPoints", &err.e, &m, "") >= 0) {
      read_paths(m, ap_paths);
      sd_bus_message_unref(m);
    }
  }
  for (auto& p : ap_paths) {
    WifiAp ap;
    ap.path = p;
    uint32_t flags = 0, wpa = 0, rsn = 0;
    get_all(b, NM, p.c_str(), NM_AP, [&](const char* k, sd_bus_message* m) {
      if (!std::strcmp(k, "Ssid")) return ap.ssid = ay_to_string(m), true;
      if (!std::strcmp(k, "Strength")) {
        uint8_t v = 0;
        sd_bus_message_read(m, "y", &v);
        ap.strength = v;
        return true;
      }
      if (!std::strcmp(k, "Flags")) return sd_bus_message_read(m, "u", &flags), true;
      if (!std::strcmp(k, "WpaFlags")) return sd_bus_message_read(m, "u", &wpa), true;
      if (!std::strcmp(k, "RsnFlags")) return sd_bus_message_read(m, "u", &rsn), true;
      return false;
    });
    if (ap.ssid.empty()) continue;  // hidden network beacon
    if ((rsn | wpa) & 0x200) ap.security = "802.1X";
    else if (rsn & 0x400) ap.security = "WPA3";
    else if (rsn) ap.security = "WPA2";
    else if (wpa) ap.security = "WPA";
    else if (flags & 1) ap.security = "WEP";
    else ap.security = "Open";
    ap.secured = ap.security != "Open";
    ap.active = (p == active_ap);
    for (auto& k : known_)
      if (k.first == ap.ssid) ap.known = true;
    // one row per SSID: keep the strongest (or the active one)
    auto it = std::find_if(aps_.begin(), aps_.end(), [&](const WifiAp& o) { return o.ssid == ap.ssid; });
    if (it == aps_.end()) aps_.push_back(ap);
    else if (ap.active || (!it->active && ap.strength > it->strength)) *it = ap;
  }
  std::sort(aps_.begin(), aps_.end(), [](const WifiAp& a, const WifiAp& c) {
    if (a.active != c.active) return a.active;
    return a.strength > c.strength;
  });
}

void NetBt::wifi_scan() {
  if (!bus_ || wifi_dev_.empty() || !wifi_on_) return;
  sd_bus_message* m = nullptr;
  if (sd_bus_message_new_method_call(bus_.get(), &m, NM, wifi_dev_.c_str(), NM_WIFI, "RequestScan") < 0) return;
  sd_bus_message_open_container(m, 'a', "{sv}");
  sd_bus_message_close_container(m);
  sd_bus_call_async(bus_.get(), nullptr, m, nullptr, nullptr, 0);  // result arrives as AP signals
  sd_bus_message_unref(m);
  bus_.update();
}

void NetBt::wifi_set_enabled(bool on) {
  if (!bus_) return;
  sd_bus_set_property(bus_.get(), NM, NM_PATH, NM, "WirelessEnabled", nullptr, "b", int(on));
  wifi_on_ = on;
  wifi_status_.clear();
  if (on) wifi_scan();
  schedule(true);
}

void NetBt::wifi_connect(const std::string& ssid, const std::string& password) {
  if (!bus_ || wifi_dev_.empty()) return;
  pending_ssid_ = ssid;
  pending_profile_.clear();
  const WifiAp* ap = nullptr;
  for (auto& a : aps_)
    if (a.ssid == ssid) ap = &a;
  std::string known;
  for (auto& k : known_)
    if (k.first == ssid) known = k.second;
  sd_bus_message* m = nullptr;
  if (!known.empty() && password.empty()) {
    if (sd_bus_message_new_method_call(bus_.get(), &m, NM, NM_PATH, NM, "ActivateConnection") < 0) return;
    sd_bus_message_append(m, "ooo", known.c_str(), wifi_dev_.c_str(), ap ? ap->path.c_str() : "/");
  } else {
    if (sd_bus_message_new_method_call(bus_.get(), &m, NM, NM_PATH, NM, "AddAndActivateConnection") < 0) return;
    sd_bus_message_open_container(m, 'a', "{sa{sv}}");
    d_open(m, "connection");
    d_str(m, "type", "802-11-wireless");
    d_str(m, "id", ssid.c_str());
    d_close(m);
    d_open(m, "802-11-wireless");
    d_ay(m, "ssid", ssid);
    d_close(m);
    if (!password.empty()) {
      d_open(m, "802-11-wireless-security");
      d_str(m, "key-mgmt", ap && ap->security == "WPA3" ? "sae" : "wpa-psk");
      d_str(m, "psk", password.c_str());
      d_close(m);
    }
    sd_bus_message_close_container(m);
    sd_bus_message_append(m, "oo", wifi_dev_.c_str(), ap ? ap->path.c_str() : "/");
  }
  wifi_busy_ = true;
  wifi_status_ = "Connecting to " + ssid + "…";
  auto* a = new Async{this, "wifi", ""};
  sd_bus_slot* s = nullptr;
  if (sd_bus_call_async(bus_.get(), &s, m, wifi_activate_cb, a, 30ull * 1000000) < 0) {
    delete a;
    wifi_busy_ = false;
    wifi_status_ = "Failed: could not talk to NetworkManager";
  } else if (s) {
    slots_.push_back(s);
  }
  sd_bus_message_unref(m);
  bus_.update();
  wifi_changed.emit();
}

void NetBt::wifi_async_done(const char* err_msg, const std::string&) {
  wifi_busy_ = false;
  if (err_msg) wifi_status_ = std::string("Failed: ") + err_msg;
  // success only means "activation started"; the device StateChanged signal reports the outcome
  wifi_changed.emit();
}

void NetBt::wifi_device_state(unsigned state, unsigned reason) {
  if (state >= 40 && state < 100) wifi_status_ = "Connecting" + (pending_ssid_.empty() ? std::string() : " to " + pending_ssid_) + "…";
  else if (state == 100) wifi_status_ = "Connected", pending_ssid_.clear();
  else if (state == 120) {
    wifi_status_ = (reason >= 7 && reason <= 11) ? "Failed: wrong password or weak signal" : "Failed: connection error (reason " + std::to_string(reason) + ")";
    if (!pending_ssid_.empty()) {
      // an attempt with a bad password must not leave a broken saved profile behind
      for (auto& k : known_)
        if (k.first == pending_ssid_ && bus_) {
          sd_bus_call_method(bus_.get(), NM, k.second.c_str(), "org.freedesktop.NetworkManager.Settings.Connection", "Delete", nullptr, nullptr, "");
        }
    }
  } else if (state <= 30 && wifi_status_.rfind("Connect", 0) == 0) wifi_status_.clear();
  schedule(true);
  wifi_changed.emit();
}

void NetBt::wifi_disconnect() {
  if (!bus_ || wifi_dev_.empty()) return;
  Err err;
  if (sd_bus_call_method(bus_.get(), NM, wifi_dev_.c_str(), NM_DEV, "Disconnect", &err.e, nullptr, "") < 0) wifi_status_ = std::string("Failed: ") + (err.e.message ? err.e.message : "disconnect");
  else wifi_status_.clear();
  schedule(true);
  wifi_changed.emit();
}

void NetBt::wifi_forget(const std::string& ssid) {
  if (!bus_) return;
  for (auto& k : known_)
    if (k.first == ssid) sd_bus_call_method(bus_.get(), NM, k.second.c_str(), "org.freedesktop.NetworkManager.Settings.Connection", "Delete", nullptr, nullptr, "");
  schedule(true);
}

// ================================ Bluetooth ================================================================================
void NetBt::bt_refresh() {
  if (!bus_) return;
  sd_bus_message* m = nullptr;
  sd_bus_message* r = nullptr;
  Err err;
  std::string adapter;
  bool on = false, disc = false;
  std::vector<BtDevice> devs;
  if (sd_bus_message_new_method_call(bus_.get(), &m, BZ, "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects") < 0) return;
  sd_bus_message_set_auto_start(m, 0);
  if (sd_bus_call(bus_.get(), m, 500000, &err.e, &r) >= 0 && r && sd_bus_message_enter_container(r, 'a', "{oa{sa{sv}}}") >= 0) {
    while (sd_bus_message_enter_container(r, 'e', "oa{sa{sv}}") > 0) {
      const char* opath = nullptr;
      sd_bus_message_read(r, "o", &opath);
      BtDevice d;
      d.path = opath ? opath : "";
      bool is_dev = false;
      sd_bus_message_enter_container(r, 'a', "{sa{sv}}");
      while (sd_bus_message_enter_container(r, 'e', "sa{sv}") > 0) {
        const char* iface = nullptr;
        sd_bus_message_read(r, "s", &iface);
        const bool ad = iface && !std::strcmp(iface, "org.bluez.Adapter1"), dv = iface && !std::strcmp(iface, "org.bluez.Device1"),
                   bat = iface && !std::strcmp(iface, "org.bluez.Battery1");
        if (dv) is_dev = true;
        if (ad && adapter.empty()) adapter = d.path;
        std::string alias, name;
        parse_dict(r, [&](const char* k, sd_bus_message* mm) {
          auto rb = [&](bool& out) {
            int v = 0;
            sd_bus_message_read(mm, "b", &v);
            out = v;
            return true;
          };
          auto rs = [&](std::string& out) {
            const char* v = nullptr;
            sd_bus_message_read(mm, "s", &v);
            if (v) out = v;
            return true;
          };
          if (ad && adapter == d.path) {
            if (!std::strcmp(k, "Powered")) return rb(on);
            if (!std::strcmp(k, "Discovering")) return rb(disc);
          }
          if (dv) {
            if (!std::strcmp(k, "Alias")) return rs(alias);
            if (!std::strcmp(k, "Name")) return rs(name);
            if (!std::strcmp(k, "Address")) return rs(d.addr);
            if (!std::strcmp(k, "Icon")) return rs(d.icon);
            if (!std::strcmp(k, "Paired")) return rb(d.paired);
            if (!std::strcmp(k, "Connected")) return rb(d.connected);
            if (!std::strcmp(k, "Trusted")) return rb(d.trusted);
            if (!std::strcmp(k, "RSSI")) {
              int16_t v = 0;
              sd_bus_message_read(mm, "n", &v);
              d.rssi = v;
              return true;
            }
          }
          if (bat && !std::strcmp(k, "Percentage")) {
            uint8_t v = 0;
            sd_bus_message_read(mm, "y", &v);
            d.battery = v;
            return true;
          }
          return false;
        });
        if (dv) d.name = !alias.empty() ? alias : !name.empty() ? name : d.addr;
        sd_bus_message_exit_container(r);
      }
      sd_bus_message_exit_container(r);
      sd_bus_message_exit_container(r);
      if (is_dev) {
        // merge Battery1 (may come on the same object after Device1 in the list)
        d.kind = bt_kind(d.icon);
        devs.push_back(d);
      }
    }
    sd_bus_message_exit_container(r);
  }
  if (r) sd_bus_message_unref(r);
  sd_bus_message_unref(m);
  bt_adapter_ = adapter;
  bt_on_ = on;
  bt_scanning_ = disc;
  // cached, out-of-range, unpaired devices are noise
  std::erase_if(devs, [](const BtDevice& d) { return !d.paired && !d.connected && d.rssi == 0; });
  std::sort(devs.begin(), devs.end(), [](const BtDevice& a, const BtDevice& b) {
    if (a.connected != b.connected) return a.connected;
    if (a.paired != b.paired) return a.paired;
    return a.rssi > b.rssi;
  });
  bt_devs_ = std::move(devs);
}

void NetBt::register_agent() {
  if (!bus_ || agent_registered_) return;
  sd_bus_slot* s = nullptr;
  if (sd_bus_add_object_vtable(bus_.get(), &s, AGENT_PATH, "org.bluez.Agent1", agent_vtable, this) >= 0) slots_.push_back(s);
  Err e;
  if (sd_bus_call_method(bus_.get(), BZ, "/org/bluez", "org.bluez.AgentManager1", "RegisterAgent", &e.e, nullptr, "os", AGENT_PATH, "DisplayYesNo") >= 0) {
    agent_registered_ = true;
    Err e2;
    sd_bus_call_method(bus_.get(), BZ, "/org/bluez", "org.bluez.AgentManager1", "RequestDefaultAgent", &e2.e, nullptr, "o", AGENT_PATH);
  }
}

void NetBt::bt_set_enabled(bool on) {
  if (!bus_ || bt_adapter_.empty()) return;
  sd_bus_set_property(bus_.get(), BZ, bt_adapter_.c_str(), "org.bluez.Adapter1", "Powered", nullptr, "b", int(on));
  bt_on_ = on;
  if (on) bt_scan(true);
  schedule(false);
}

void NetBt::bt_scan(bool on) {
  if (!bus_ || bt_adapter_.empty() || !bt_on_) return;
  Err e;
  if (sd_bus_call_method(bus_.get(), BZ, bt_adapter_.c_str(), "org.bluez.Adapter1", on ? "StartDiscovery" : "StopDiscovery", &e.e, nullptr, "") >= 0) {
    bt_we_scan_ = on;
    bt_scanning_ = on;
  }
  schedule(false);
}

static BtDevice* find_dev(std::vector<BtDevice>& v, const std::string& path) {
  for (auto& d : v)
    if (d.path == path) return &d;
  return nullptr;
}

static void bt_call(NetBt* self, Bus& bus, const char* what, const std::string& path, const char* iface, const char* method, uint64_t timeout_us) {
  auto* a = new Async{self, what, path};
  sd_bus_slot* s = nullptr;
  if (sd_bus_call_method_async(bus.get(), &s, BZ, path.c_str(), iface, method, bt_cb, a, "") < 0) {
    delete a;
    self->bt_async_done(what, path, "could not talk to BlueZ");
  }
  (void)timeout_us;
  bus.update();
}

void NetBt::bt_pair(const std::string& path) {
  if (!bus_) return;
  BtDevice* d = find_dev(bt_devs_, path);
  bt_busy_ = path;
  bt_status_ = "Pairing with " + (d ? d->name : std::string("device")) + "…";
  bt_changed.emit();
  bt_call(this, bus_, "pair", path, "org.bluez.Device1", "Pair", 60000000);
}
void NetBt::bt_connect(const std::string& path) {
  if (!bus_) return;
  BtDevice* d = find_dev(bt_devs_, path);
  bt_busy_ = path;
  bt_status_ = "Connecting to " + (d ? d->name : std::string("device")) + "…";
  bt_changed.emit();
  bt_call(this, bus_, "connect", path, "org.bluez.Device1", "Connect", 30000000);
}
void NetBt::bt_disconnect(const std::string& path) {
  if (!bus_) return;
  bt_busy_ = path;
  bt_status_ = "Disconnecting…";
  bt_changed.emit();
  bt_call(this, bus_, "disconnect", path, "org.bluez.Device1", "Disconnect", 10000000);
}
void NetBt::bt_remove(const std::string& path) {
  if (!bus_ || bt_adapter_.empty()) return;
  Err e;
  if (sd_bus_call_method(bus_.get(), BZ, bt_adapter_.c_str(), "org.bluez.Adapter1", "RemoveDevice", &e.e, nullptr, "o", path.c_str()) < 0) bt_status_ = std::string("Failed: ") + (e.e.message ? e.e.message : "remove");
  else bt_status_.clear();
  schedule(false);
  bt_changed.emit();
}

void NetBt::bt_async_done(const std::string& what, const std::string& path, const char* err_msg) {
  if (what == "passkey") {  // from the agent: `path` carries the text to show
    bt_status_ = path;
    bt_changed.emit();
    return;
  }
  if (err_msg) {
    bt_busy_.clear();
    bt_status_ = std::string("Failed: ") + err_msg;
  } else if (what == "pair") {
    // paired -> trust it so it reconnects by itself, then connect
    sd_bus_set_property(bus_.get(), BZ, path.c_str(), "org.bluez.Device1", "Trusted", nullptr, "b", 1);
    bt_connect(path);
    return;
  } else {
    bt_busy_.clear();
    bt_status_.clear();
  }
  schedule(false);
  bt_changed.emit();
}

}  // namespace ps
