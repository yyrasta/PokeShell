// Fake MPRIS player for headless tests. Build: g++ -o /tmp/fake_mpris tools/fake_mpris.cpp $(pkg-config --cflags --libs libsystemd)
#include <systemd/sd-bus.h>

#include <cstdio>
#include <cstring>
#include <string>

static bool playing = true;
static int track = 0;
static const char* titles[] = {"Midnight Lake", "Sakura Dawn"};

static int get_status(sd_bus*, const char*, const char*, const char*, sd_bus_message* r, void*, sd_bus_error*) {
  return sd_bus_message_append(r, "s", playing ? "Playing" : "Paused");
}
static int get_meta(sd_bus*, const char*, const char*, const char*, sd_bus_message* r, void*, sd_bus_error*) {
  sd_bus_message_open_container(r, 'a', "{sv}");
  sd_bus_message_append(r, "{sv}", "xesam:title", "s", titles[track % 2]);
  sd_bus_message_open_container(r, 'e', "sv");
  sd_bus_message_append(r, "s", "xesam:artist");
  sd_bus_message_open_container(r, 'v', "as");
  sd_bus_message_append(r, "as", 1, "Lo-fi Orchard");
  sd_bus_message_close_container(r);
  sd_bus_message_close_container(r);
  sd_bus_message_append(r, "{sv}", "mpris:length", "x", (long long)200000000);
  return sd_bus_message_close_container(r);
}
static void changed(sd_bus* b) { sd_bus_emit_properties_changed(b, "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2.Player", "PlaybackStatus", "Metadata", nullptr); }
static int pp(sd_bus_message* m, void*, sd_bus_error*) {
  playing = !playing;
  changed(sd_bus_message_get_bus(m));
  std::puts("PlayPause");
  std::fflush(stdout);
  return sd_bus_reply_method_return(m, "");
}
static int nx(sd_bus_message* m, void*, sd_bus_error*) {
  ++track;
  changed(sd_bus_message_get_bus(m));
  std::puts("Next");
  std::fflush(stdout);
  return sd_bus_reply_method_return(m, "");
}
static int pv(sd_bus_message* m, void*, sd_bus_error*) {
  --track;
  changed(sd_bus_message_get_bus(m));
  std::puts("Previous");
  std::fflush(stdout);
  return sd_bus_reply_method_return(m, "");
}
static const sd_bus_vtable vt[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("PlaybackStatus", "s", get_status, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("Metadata", "a{sv}", get_meta, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_METHOD("PlayPause", "", "", pp, 0),
    SD_BUS_METHOD("Next", "", "", nx, 0),
    SD_BUS_METHOD("Previous", "", "", pv, 0),
    SD_BUS_VTABLE_END};

int main() {
  sd_bus* b = nullptr;
  if (sd_bus_open_user(&b) < 0) return 1;
  sd_bus_add_object_vtable(b, nullptr, "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2.Player", vt, nullptr);
  if (sd_bus_request_name(b, "org.mpris.MediaPlayer2.fake", 0) < 0) return 2;
  std::puts("READY");
  std::fflush(stdout);
  for (;;) {
    int r = sd_bus_process(b, nullptr);
    if (r < 0) return 3;
    if (r == 0) sd_bus_wait(b, UINT64_MAX);
  }
}
