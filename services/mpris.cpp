// SPDX-License-Identifier: MIT
#include "services/mpris.hpp"

#include <cstring>

#include "core/util.hpp"

namespace ps {
namespace {

struct Info {
  bool playing = false;
  std::string title, artist;
};

// Reads org.mpris.MediaPlayer2.Player properties we care about. Unknown properties are skipped.
bool read_player(sd_bus* bus, const std::string& name, Info& out) {
  sd_bus_message* reply = nullptr;
  sd_bus_error err = SD_BUS_ERROR_NULL;
  int r = sd_bus_call_method(bus, name.c_str(), "/org/mpris/MediaPlayer2", "org.freedesktop.DBus.Properties", "GetAll", &err, &reply, "s",
                             "org.mpris.MediaPlayer2.Player");
  sd_bus_error_free(&err);
  if (r < 0 || !reply) return false;
  if (sd_bus_message_enter_container(reply, 'a', "{sv}") < 0) {
    sd_bus_message_unref(reply);
    return false;
  }
  while (sd_bus_message_enter_container(reply, 'e', "sv") > 0) {
    const char* key = nullptr;
    sd_bus_message_read(reply, "s", &key);
    char type = 0;
    const char* contents = nullptr;
    sd_bus_message_peek_type(reply, &type, &contents);
    bool handled = false;
    if (key && !std::strcmp(key, "PlaybackStatus") && contents && contents[0] == 's') {
      const char* s = nullptr;
      sd_bus_message_enter_container(reply, 'v', "s");
      sd_bus_message_read(reply, "s", &s);
      sd_bus_message_exit_container(reply);
      out.playing = s && !std::strcmp(s, "Playing");
      handled = true;
    } else if (key && !std::strcmp(key, "Metadata") && contents && !std::strcmp(contents, "a{sv}")) {
      sd_bus_message_enter_container(reply, 'v', "a{sv}");
      sd_bus_message_enter_container(reply, 'a', "{sv}");
      while (sd_bus_message_enter_container(reply, 'e', "sv") > 0) {
        const char* mk = nullptr;
        sd_bus_message_read(reply, "s", &mk);
        const char* mc = nullptr;
        char mt = 0;
        sd_bus_message_peek_type(reply, &mt, &mc);
        bool mh = false;
        if (mk && mc && !std::strcmp(mk, "xesam:title") && mc[0] == 's') {
          const char* s = nullptr;
          sd_bus_message_enter_container(reply, 'v', "s");
          sd_bus_message_read(reply, "s", &s);
          sd_bus_message_exit_container(reply);
          if (s) out.title = s;
          mh = true;
        } else if (mk && mc && !std::strcmp(mk, "xesam:artist") && !std::strcmp(mc, "as")) {
          sd_bus_message_enter_container(reply, 'v', "as");
          sd_bus_message_enter_container(reply, 'a', "s");
          const char* s = nullptr;
          while (sd_bus_message_read(reply, "s", &s) > 0)
            if (s && out.artist.empty()) out.artist = s;
          sd_bus_message_exit_container(reply);
          sd_bus_message_exit_container(reply);
          mh = true;
        }
        if (!mh) sd_bus_message_skip(reply, "v");
        sd_bus_message_exit_container(reply);
      }
      sd_bus_message_exit_container(reply);
      sd_bus_message_exit_container(reply);
      handled = true;
    }
    if (!handled) sd_bus_message_skip(reply, "v");
    sd_bus_message_exit_container(reply);
  }
  sd_bus_message_unref(reply);
  return true;
}

int on_signal(sd_bus_message*, void* ud, sd_bus_error*) {
  (*static_cast<std::function<void()>*>(ud))();
  return 0;
}

}  // namespace

Mpris::~Mpris() { stop(); }

void Mpris::need(bool on) {
  users_ += on ? 1 : -1;
  if (users_ > 0 && !bus_) start();
  if (users_ <= 0) {
    users_ = 0;
    stop();
  }
}

void Mpris::start() {
  if (!bus_.open(loop_, false)) return;
  static std::function<void()> cb;  // single Mpris instance per process
  cb = [this] { refresh(); };
  sd_bus_slot* s = nullptr;
  if (sd_bus_add_match(bus_.get(), &s, "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',arg0namespace='org.mpris.MediaPlayer2'",
                       on_signal, &cb) >= 0)
    slots_.push_back(s);
  s = nullptr;
  if (sd_bus_add_match(bus_.get(), &s, "type='signal',path='/org/mpris/MediaPlayer2',interface='org.freedesktop.DBus.Properties',member='PropertiesChanged'",
                       on_signal, &cb) >= 0)
    slots_.push_back(s);
  refresh();
}

void Mpris::stop() {
  for (auto* s : slots_) sd_bus_slot_unref(s);
  slots_.clear();
  bus_.close();
  player_.clear();
  title_.clear();
  artist_.clear();
  playing_ = false;
}

void Mpris::refresh() {
  if (!bus_) return;
  std::vector<std::string> names;
  char** list = nullptr;
  if (sd_bus_list_names(bus_.get(), &list, nullptr) >= 0 && list) {
    for (char** p = list; *p; ++p) {
      if (std::strncmp(*p, "org.mpris.MediaPlayer2.", 23) == 0) names.push_back(*p);
      free(*p);
    }
    free(list);
  }
  std::string best;
  Info best_info;
  for (auto& n : names) {
    Info i;
    if (!read_player(bus_.get(), n, i)) continue;
    if (best.empty() || (i.playing && !best_info.playing)) {
      best = n;
      best_info = i;
    }
  }
  const bool diff = best != player_ || best_info.playing != playing_ || best_info.title != title_ || best_info.artist != artist_;
  player_ = best;
  playing_ = best_info.playing;
  title_ = best_info.title;
  artist_ = best_info.artist;
  identity_ = best.size() > 23 ? best.substr(23) : "";
  if (diff) changed.emit();
}

void Mpris::call(const char* member) {
  if (!bus_ || player_.empty()) return;
  sd_bus_call_method_async(bus_.get(), nullptr, player_.c_str(), "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2.Player", member, nullptr, nullptr, "");
  bus_.update();
}
void Mpris::play_pause() { call("PlayPause"); }
void Mpris::next() { call("Next"); }
void Mpris::previous() { call("Previous"); }

}  // namespace ps
