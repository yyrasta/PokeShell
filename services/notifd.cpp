// SPDX-License-Identifier: MIT
#include "services/notifd.hpp"

#include <ctime>
#include <cstring>
#include <cerrno>

namespace ps {

static uint64_t wall_ms() {
  timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  return uint64_t(ts.tv_sec) * 1000 + uint64_t(ts.tv_nsec) / 1000000;
}

std::string NotifD::strip_markup(const std::string& s) {
  std::string o;
  bool in_tag = false;
  for (size_t i = 0; i < s.size(); ++i) {
    char c = s[i];
    if (c == '<') {
      // only strip well-formed simple tags (<b>, </i>, <u>, <a href=..>, <img ..>, <br>)
      size_t e = s.find('>', i);
      if (e != std::string::npos && e - i < 200) {
        std::string tag = lower(s.substr(i + 1, e - i - 1));
        if (!tag.empty() && (std::isalpha(uint8_t(tag[0])) || tag[0] == '/')) {
          if (tag == "br" || tag == "br/") o += '\n';
          i = e;
          continue;
        }
      }
    }
    (void)in_tag;
    if (c == '&') {
      static const std::pair<const char*, char> ent[] = {{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''}};
      bool done = false;
      for (auto& [k, v] : ent)
        if (s.compare(i, std::strlen(k), k) == 0) {
          o += v;
          i += std::strlen(k) - 1;
          done = true;
          break;
        }
      if (done) continue;
    }
    o += c;
  }
  return o;
}

uint32_t NotifD::add(Notification n) {
  n.time_ms = wall_ms();
  if (n.id == 0) n.id = next_id_++;
  for (auto& h : history_)
    if (h.id == n.id) {  // replaces
      h = n;
      last_ = n;
      added.emit();
      return n.id;
    }
  history_.push_front(n);
  if (history_.size() > 50) history_.pop_back();
  ++unread_;
  last_ = n;
  added.emit();
  return n.id;
}

void NotifD::close(uint32_t id, uint32_t reason) {
  closed_id_ = id;
  closed.emit();
  if (bus_) sd_bus_emit_signal(bus_.get(), "/org/freedesktop/Notifications", "org.freedesktop.Notifications", "NotificationClosed", "uu", id, reason);
  bus_.update();
}
void NotifD::invoke(uint32_t id, const std::string& key) {
  if (bus_) sd_bus_emit_signal(bus_.get(), "/org/freedesktop/Notifications", "org.freedesktop.Notifications", "ActionInvoked", "us", id, key.c_str());
  bus_.update();
  close(id, 2);
}
void NotifD::remove_history(uint32_t id) {
  std::erase_if(history_, [id](const Notification& n) { return n.id == id; });
}
void NotifD::remove_app_history(const std::string& app) {
  std::erase_if(history_, [&](const Notification& n) { return n.app == app; });
}
void NotifD::clear_history() {
  history_.clear();
  unread_ = 0;
}

int NotifD::m_caps(sd_bus_message* m, void*, sd_bus_error*) {
  sd_bus_message* r = nullptr;
  sd_bus_message_new_method_return(m, &r);
  static char* caps[] = {const_cast<char*>("body"), const_cast<char*>("body-markup"), const_cast<char*>("actions"), const_cast<char*>("icon-static"), const_cast<char*>("persistence"), nullptr};
  sd_bus_message_append_strv(r, caps);
  int rc = sd_bus_send(nullptr, r, nullptr);
  sd_bus_message_unref(r);
  return rc;
}
int NotifD::m_info(sd_bus_message* m, void*, sd_bus_error*) {
  return sd_bus_reply_method_return(m, "ssss", "PokeShell", "pokeshell", "0.1", "1.2");
}
int NotifD::m_close(sd_bus_message* m, void* u, sd_bus_error*) {
  uint32_t id;
  if (sd_bus_message_read(m, "u", &id) < 0) return -EINVAL;
  static_cast<NotifD*>(u)->close(id, 3);
  return sd_bus_reply_method_return(m, "");
}
int NotifD::m_notify(sd_bus_message* m, void* u, sd_bus_error*) {
  auto* self = static_cast<NotifD*>(u);
  Notification n;
  const char *app, *icon, *summary, *body;
  uint32_t replaces;
  int32_t timeout;
  if (sd_bus_message_read(m, "susss", &app, &replaces, &icon, &summary, &body) < 0) return -EINVAL;
  n.app = app;
  n.icon = icon;
  n.summary = strip_markup(summary);
  n.body = strip_markup(body);
  n.id = replaces;
  if (sd_bus_message_enter_container(m, 'a', "s") < 0) return -EINVAL;
  for (;;) {
    const char *k, *l;
    int r = sd_bus_message_read(m, "s", &k);
    if (r <= 0) break;
    if (sd_bus_message_read(m, "s", &l) <= 0) break;
    n.actions.emplace_back(k, l);
  }
  sd_bus_message_exit_container(m);
  if (sd_bus_message_enter_container(m, 'a', "{sv}") < 0) return -EINVAL;
  for (;;) {
    int r = sd_bus_message_enter_container(m, 'e', "sv");
    if (r <= 0) break;
    const char* key;
    sd_bus_message_read(m, "s", &key);
    std::string k = key;
    const char* sig = nullptr;
    char type = 0;
    sd_bus_message_peek_type(m, &type, &sig);
    if (type == 'v' && sig) {
      if (k == "urgency" && !std::strcmp(sig, "y")) {
        sd_bus_message_enter_container(m, 'v', "y");
        uint8_t u8 = 1;
        sd_bus_message_read(m, "y", &u8);
        n.urgency = u8;
        sd_bus_message_exit_container(m);
      } else if ((k == "desktop-entry") && !std::strcmp(sig, "s")) {
        sd_bus_message_enter_container(m, 'v', "s");
        const char* s;
        sd_bus_message_read(m, "s", &s);
        n.desktop_entry = s;
        sd_bus_message_exit_container(m);
      } else if (k == "transient" && !std::strcmp(sig, "b")) {
        sd_bus_message_enter_container(m, 'v', "b");
        int b = 0;
        sd_bus_message_read(m, "b", &b);
        n.transient = b;
        sd_bus_message_exit_container(m);
      } else {
        sd_bus_message_skip(m, "v");
      }
    } else {
      sd_bus_message_skip(m, "v");
    }
    sd_bus_message_exit_container(m);
  }
  sd_bus_message_exit_container(m);
  if (sd_bus_message_read(m, "i", &timeout) < 0) return -EINVAL;
  n.expire_ms = timeout;
  uint32_t id = self->add(std::move(n));
  return sd_bus_reply_method_return(m, "u", id);
}

bool NotifD::start() {
  if (!bus_.open(loop_, false)) return false;
  static const sd_bus_vtable vt[] = {
      SD_BUS_VTABLE_START(0),
      SD_BUS_METHOD("Notify", "susssasa{sv}i", "u", m_notify, SD_BUS_VTABLE_UNPRIVILEGED),
      SD_BUS_METHOD("CloseNotification", "u", "", m_close, SD_BUS_VTABLE_UNPRIVILEGED),
      SD_BUS_METHOD("GetCapabilities", "", "as", m_caps, SD_BUS_VTABLE_UNPRIVILEGED),
      SD_BUS_METHOD("GetServerInformation", "", "ssss", m_info, SD_BUS_VTABLE_UNPRIVILEGED),
      SD_BUS_SIGNAL("NotificationClosed", "uu", 0),
      SD_BUS_SIGNAL("ActionInvoked", "us", 0),
      SD_BUS_VTABLE_END};
  int r = sd_bus_add_object_vtable(bus_.get(), nullptr, "/org/freedesktop/Notifications", "org.freedesktop.Notifications", vt, this);
  if (r < 0) {
    LOGW("notifd", "vtable: %s", strerror(-r));
    return false;
  }
  r = sd_bus_request_name(bus_.get(), "org.freedesktop.Notifications", 0);
  if (r < 0) {
    LOGW("notifd", "another notification daemon owns org.freedesktop.Notifications (%s); notifications disabled", strerror(-r));
    bus_.close();
    return false;
  }
  bus_.update();
  return true;
}

}  // namespace ps
