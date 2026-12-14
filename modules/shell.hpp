// SPDX-License-Identifier: MIT
// Shell: owns the services and the UI modules, wires them together, and implements every user-visible action so the
// IPC server, keybind CLI, bar buttons and control-centre buttons all go through the same functions.
#pragma once
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/config.hpp"
#include "ipc/ipc.hpp"
#include "services/apps.hpp"
#include "services/icons.hpp"
#include "ui/anim.hpp"
#include "ui/design.hpp"
#include "services/audio.hpp"
#include "services/mpris.hpp"
#include "services/niricfg.hpp"
#include "services/battery.hpp"
#include "services/compositor.hpp"
#include "services/notifd.hpp"
#include "services/netbt.hpp"
#include "services/sysinfo.hpp"
#include "ui/display.hpp"
#include "ui/sprites.hpp"
#include "ui/surface.hpp"

namespace ps {

class BarManager;
class Launcher;
class ControlCenter;
class Osd;
class Toasts;
class Settings;
class WallpaperManager;
class Backdrop;

// Loads app icons (PNG, and SVG through librsvg when available) on demand, rendered once to a small ARGB surface at
// 2x the logical size. Missing icons are remembered as nulls.
class IconCache {
 public:
  ~IconCache() { clear(); }
  cairo_surface_t* get(const std::string& name, int logical_size);
  void clear();
  void set_theme(const std::string& n) {
    theme.set_theme(n);
    clear();
  }
  IconTheme theme;

 private:
  std::unordered_map<std::string, cairo_surface_t*> map_;
};

class Shell {
 public:
  Shell(EventLoop& loop, Display& dpy, Paths paths);
  ~Shell();
  bool init();

  EventLoop& loop;
  Display& dpy;
  Paths paths;
  Config cfg;
  Theme theme;
  Layout layout;
  SpritePack sprites;
  IconCache icons;
  Tokens ds;
  Animator anim{loop};
  std::unique_ptr<Compositor> comp_;
  Battery battery;
  Audio audio;
  NotifD notifd;
  SysInfo sys;
  NetBt netbt;  // Wi-Fi / Bluetooth selectors; idle (no bus) unless a selector page holds it
  Mpris mpris{loop};
  std::unique_ptr<NiriConfigStore> niricfg;  // only meaningful on niri; created in init()
  Apps apps;
  IpcServer ipc;
  bool dnd = false;
  Signal dnd_changed, style_changed;
  Signal minute_tick;    // once per wall-clock minute, only while someone is subscribed
  Signal sprite_tick;    // sprite animation frame; only runs while sprite widgets exist
  int sprite_frame = 0;
  void need_minute(bool on);
  void need_sprite_anim(bool on);

  // actions
  void toggle_launcher();
  void open_launcher();
  void close_launcher();
  void toggle_panel();
  void close_panel();
  // ---- overlay manager: ONE primary overlay at a time ----
  enum class OverlayKind { None, Launcher, Panel, Settings, Notifications };
  OverlayKind active_overlay() const;
  // Called by an overlay at the start of open(): every OTHER overlay is removed immediately (no fade overlap).
  void dismiss_overlays_except(OverlayKind keep);
  Backdrop& backdrop();
  void backdrop_sync();  // hide the backdrop when no overlay is open
  void close_active_overlay();  // animated, for Escape-like requests from outside
  void toggle_settings();
  void open_settings(int page = -1);
  bool set_theme(const std::string& name);
  void refresh_tokens();
  // fade/slide a floating surface in or out; `done` runs when finished (use it to destroy the surface after fading out)
  void fade(Surface* s, bool in, std::function<void()> done = {});
  Compositor& comp() const { return *comp_; }
  void unfade(Surface* s);  // cancel a running fade (call before destroying a surface that may be fading)
  void settings_changed(const char* gui_key, bool rebuild = true);
  bool set_layout(const std::string& id);
  bool set_wallpaper(const std::string& path);
  void next_wallpaper();
  void set_dnd(bool on);
  // Night light: runs wlsunset (or gammastep) as a child at a constant warm temperature; off = the child is stopped.
  bool night_available() const;
  bool night_on() const { return night_pidfd_ >= 0; }
  void set_night(bool on);
  Signal night_changed;
  void lock_screen();
  void show_osd(const std::string& kind, float value, bool muted = false);
  void power_action(const std::string& what);
  std::vector<std::string> wallpaper_candidates() const;
  void reload();
  void save_state();
  Json status() const;

  BarManager* bars() { return bars_.get(); }
  Launcher* launcher() { return launcher_.get(); }
  ControlCenter* panel() { return panel_.get(); }
  ControlCenter* notif_center() { return notifs_.get(); }
  void toggle_notifications();
  void open_panel_page(int page);  // 1 = Wi-Fi, 2 = Bluetooth
  Osd* osd() { return osd_.get(); }
  Toasts* toasts() { return toasts_.get(); }
  Settings* settings() { return settings_.get(); }
  WallpaperManager* wallpaper() { return wallpaper_.get(); }

 private:
  void rebuild_ui();
  void register_ipc();
  void setup_outputs();
  std::unique_ptr<BarManager> bars_;
  std::unique_ptr<Launcher> launcher_;
  std::unique_ptr<ControlCenter> panel_, notifs_;
  std::unique_ptr<Osd> osd_;
  std::unique_ptr<Toasts> toasts_;
  std::unique_ptr<Settings> settings_;
  std::unique_ptr<WallpaperManager> wallpaper_;
  std::unique_ptr<Backdrop> backdrop_;
  std::unordered_map<Surface*, uint64_t> fades_;
  EventLoop::TimerId minute_timer_ = 0, sprite_timer_ = 0;
  int minute_users_ = 0, sprite_users_ = 0;
  int night_pidfd_ = -1;
  pid_t night_pid_ = 0;
  int lock_pidfd_ = -1;
  bool bars_wanted_ = true;
  std::vector<std::pair<Signal*, int>> conns_;
  int idle_timer_ = 0;
};

// Helper for modules: connect to signals and auto-disconnect on destruction.
class Conns {
 public:
  ~Conns() { clear(); }
  void add(Signal& s, Signal::Fn f) { c_.emplace_back(&s, s.connect(std::move(f))); }
  void clear() {
    for (auto& [s, id] : c_) s->disconnect(id);
    c_.clear();
  }

 private:
  std::vector<std::pair<Signal*, int>> c_;
};

// A square app icon (or a coloured letter avatar when no PNG icon exists).
class AppIconW : public Widget {
 public:
  AppIconW(Shell& sh, std::string icon, std::string fallback_name, float size) : sh_(sh), icon_(std::move(icon)), name_(std::move(fallback_name)), size_(size) {}
  Size measure(Painter&) override { return {size_, size_}; }
  void draw_self(Painter& p) override;

 private:
  Shell& sh_;
  std::string icon_, name_;
  float size_;
};

}  // namespace ps
