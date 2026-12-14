// SPDX-License-Identifier: MIT
#include "modules/shell.hpp"

#include <csignal>
#include "core/scale.hpp"
#include "services/niri.hpp"

#include <dirent.h>
#include <sys/stat.h>
#include <functional>
#include <sys/syscall.h>
#include <sys/wait.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include <set>

#include "modules/backdrop.hpp"
#include "modules/bar.hpp"
#include "modules/launcher.hpp"
#include "modules/overlays.hpp"
#include "modules/panel.hpp"
#include "modules/settings.hpp"
#include "modules/wallpaper.hpp"
#ifdef PS_HAVE_RSVG
#include <librsvg/rsvg.h>
#endif

namespace ps {

// bar_scale: every bar edge gets thicker/thinner; applied right after each layout load so struts, bars and popups agree.
static Layout scaled_layout(Layout l, float k) {
  if (std::fabs(k - 1.f) > 0.01f)
    for (auto& b : l.bars) b.thickness = std::max(20, int(std::lround(double(b.thickness) * double(k))));
  return l;
}

// ---- icons --------------------------------------------------------------------------------------------------------
static cairo_surface_t* render_svg(const std::string& path, int px) {
#ifdef PS_HAVE_RSVG
  GError* err = nullptr;
  RsvgHandle* h = rsvg_handle_new_from_file(path.c_str(), &err);
  if (!h) {
    if (err) g_error_free(err);
    return nullptr;
  }
  cairo_surface_t* out = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, px, px);
  cairo_t* cr = cairo_create(out);
  double iw = 0, ih = 0;
  rsvg_handle_get_intrinsic_size_in_pixels(h, &iw, &ih);
  if (iw <= 0 || ih <= 0) iw = ih = px;
  double k = std::min(px / iw, px / ih);  // keep the aspect ratio, centre inside the square
  RsvgRectangle vp = {(px - iw * k) / 2, (px - ih * k) / 2, iw * k, ih * k};
  if (!rsvg_handle_render_document(h, cr, &vp, &err)) {
    if (err) g_error_free(err);
    cairo_destroy(cr);
    cairo_surface_destroy(out);
    g_object_unref(h);
    return nullptr;
  }
  cairo_destroy(cr);
  g_object_unref(h);
  return out;
#else
  (void)path;
  (void)px;
  return nullptr;
#endif
}

cairo_surface_t* IconCache::get(const std::string& name, int logical) {
  const int px = std::clamp(logical * 2, 32, 128);
  const std::string key = name + "@" + std::to_string(px);
  auto it = map_.find(key);
  if (it != map_.end()) return it->second;
  cairo_surface_t* out = nullptr;
  std::string path = theme.find(name, logical);
  if (!path.empty()) {
    if (path.size() > 4 && path.compare(path.size() - 4, 4, ".svg") == 0) {
      out = render_svg(path, px);
    } else {
      cairo_surface_t* s = cairo_image_surface_create_from_png(path.c_str());
      if (cairo_surface_status(s) == CAIRO_STATUS_SUCCESS) {
        int w = cairo_image_surface_get_width(s), h = cairo_image_surface_get_height(s);
        if (w > px * 1.25 || h > px * 1.25) {  // bound memory and keep the aspect ratio
          double k = std::min(double(px) / w, double(px) / h);
          out = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, px, px);
          cairo_t* cr = cairo_create(out);
          cairo_translate(cr, (px - w * k) / 2, (px - h * k) / 2);
          cairo_scale(cr, k, k);
          cairo_set_source_surface(cr, s, 0, 0);
          cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
          cairo_paint(cr);
          cairo_destroy(cr);
          cairo_surface_destroy(s);
        } else out = s;
      } else cairo_surface_destroy(s);
    }
  }
  map_[key] = out;
  return out;
}
void IconCache::clear() {
  for (auto& [k, s] : map_)
    if (s) cairo_surface_destroy(s);
  map_.clear();
}

void AppIconW::draw_self(Painter& p) {
  cairo_surface_t* s = icon_.empty() ? nullptr : sh_.icons.get(icon_, int(size_));
  Rect r{rect.x + (rect.w - size_) / 2, rect.y + (rect.h - size_) / 2, size_, size_};
  if (s) {
    cairo_save(p.cr);
    cairo_translate(p.cr, r.x, r.y);
    const double iw = cairo_image_surface_get_width(s), ih = cairo_image_surface_get_height(s);
    const double k = std::min(size_ / iw, size_ / ih);
    cairo_translate(p.cr, (size_ - iw * k) / 2, (size_ - ih * k) / 2);
    cairo_scale(p.cr, k, k);
    cairo_set_source_surface(p.cr, s, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(p.cr), CAIRO_FILTER_GOOD);
    cairo_paint(p.cr);
    cairo_restore(p.cr);
    return;
  }
  // letter avatar: deterministic colour from the name
  const Theme& th = sh_.theme;
  uint32_t h = 2166136261u;
  for (unsigned char c : name_) h = (h ^ c) * 16777619u;
  const Color pal[] = {th.accent, th.ok, th.warn, th.danger, th.accent.mix(th.text, 0.35f), th.ok.mix(th.accent, 0.5f)};
  Color c = pal[h % 6];
  p.fill_rrect(r, size_ * 0.28f, c.with_alpha(0.9f));
  std::string letter = name_.empty() ? "?" : name_.substr(0, 1);
  if (!name_.empty() && (uint8_t(name_[0]) & 0x80)) {  // keep a whole UTF-8 sequence
    size_t n = 1;
    while (n < name_.size() && (uint8_t(name_[n]) & 0xC0) == 0x80) ++n;
    letter = name_.substr(0, n);
  }
  for (auto& ch : letter) ch = char(std::toupper(uint8_t(ch)));
  p.text_centered(letter, TextStyle{size_ * 0.5f, 700}, r, th.dark ? Color{0.08f, 0.08f, 0.1f, 1} : Color{1, 1, 1, 1});
}

// ---- shell --------------------------------------------------------------------------------------------------------
Shell::Shell(EventLoop& l, Display& d, Paths p)
    : loop(l), dpy(d), paths(std::move(p)), battery(l), audio(l), notifd(l), sys(l), netbt(l), ipc(l) {}
Shell::~Shell() {
  bars_.reset();
  launcher_.reset();
  panel_.reset();
  notifs_.reset();
  osd_.reset();
  toasts_.reset();
  wallpaper_.reset();
  if (night_pidfd_ >= 0) {  // do not leave a colour filter running after the shell exits
    loop.remove_fd(night_pidfd_);
    ::close(night_pidfd_);
    if (night_pid_ > 0) ::kill(night_pid_, SIGTERM), waitpid(night_pid_, nullptr, 0);
  }
  if (lock_pidfd_ >= 0) {
    loop.remove_fd(lock_pidfd_);
    ::close(lock_pidfd_);
  }
}

static std::vector<std::string> font_files(const Paths& p) {
  std::vector<std::string> v;
  for (const char* f : {"Inter-Regular.otf", "Inter-Medium.otf", "Inter-SemiBold.otf"})
    if (std::string path = p.find(std::string("assets/fonts/") + f); !path.empty()) v.push_back(path);
  return v;
}

bool Shell::init() {
  cfg = load_config(paths);
  {  // dnd persists across restarts
    std::string txt, err;
    Config tmp;
    if (read_file(paths.state_file, txt)) parse_state(txt, tmp, dnd, err);
  }
  theme = load_theme(paths, cfg.theme);
  apply_theme_overrides(theme, cfg);
  refresh_tokens();
  if (backdrop_) backdrop_->invalidate();
  icons.set_theme(cfg.icon_theme);
  layout = scaled_layout(load_layout(paths, cfg.layout), cfg.bar_scale);
  text_init(theme.font_ui, font_files(paths));
  sprites.load(paths, theme.sprite_pack);
  notifd.dnd = dnd;

  comp_ = make_compositor(loop, cfg.compositor);
  if (!comp_->connect()) LOGW("shell", "no %s IPC found: workspaces/window title/dock are disabled", comp_->name());
  battery.start();
  audio.start();
  notifd.start();
  sys.start();
  apps.load_usage(paths.user_data + "/usage.txt");

  // OSD on volume / brightness changes (skipped while the control centre is open: its sliders already show them)
  static float last_vol = -1;
  static bool last_mute = false;
  audio.changed.connect([this] {
    if (!audio.available()) return;
    bool diff = last_vol >= 0 && (std::fabs(audio.volume() - last_vol) > 0.004f || audio.muted() != last_mute);
    last_vol = audio.volume();
    last_mute = audio.muted();
    if (diff && !(panel_ && panel_->is_open())) show_osd("volume", audio.volume(), audio.muted());
  });
  static float last_br = -1;
  sys.brightness_changed.connect([this] {
    bool diff = last_br >= 0 && std::fabs(sys.brightness() - last_br) > 0.004f;
    last_br = sys.brightness();
    if (diff && !(panel_ && panel_->is_open())) show_osd("brightness", sys.brightness());
  });
  last_br = sys.brightness();

  dpy.on_output_added = [this](Output& o) {
    if (wallpaper_) wallpaper_->add_output(o);
    if (bars_) bars_->add_output(o);
  };
  dpy.on_output_removed = [this](Output& o) {
    if (bars_) bars_->remove_output(o);
    if (wallpaper_) wallpaper_->remove_output(o);
  };

  register_ipc();
  if (!ipc.start(ipc_socket_path())) return false;
  rebuild_ui();
  comp().reloaded.connect([this] { reload(); });
  {
    std::string dir;
    if (const char* c = getenv("NIRI_CONFIG"); c && *c) dir = std::string(c).substr(0, std::string(c).rfind('/'));
    else if (const char* x = getenv("XDG_CONFIG_HOME"); x && *x) dir = std::string(x) + "/niri";
    else if (const char* h = getenv("HOME")) dir = std::string(h) + "/.config/niri";
    const char* bin = getenv("PS_NIRI_BIN");
    std::string state_dir = paths.state_file.substr(0, paths.state_file.rfind('/'));
    niricfg = std::make_unique<NiriConfigStore>(dir, state_dir + "/backups", bin && *bin ? bin : "niri");
    if (auto* n = dynamic_cast<Niri*>(comp_.get()))
      n->config_loaded.connect([this, n] {
        if (!niricfg->pending()) return;
        if (!n->config_failed()) {
          niricfg->confirm();
          LOGI("niri", "config reload accepted");
          return;
        }
        std::string err;
        if (niricfg->rollback(&err)) LOGW("niri", "niri rejected the new config, previous pokeshell.kdl restored");
        else LOGE("niri", "niri rejected the new config and rollback failed: %s", err.c_str());
      });
  }
  return true;
}

void Shell::rebuild_ui() {
  close_launcher();
  close_panel();
  bars_.reset();
  toasts_.reset();
  osd_.reset();
  wallpaper_.reset();
  launcher_ = std::make_unique<Launcher>(*this);
  panel_ = std::make_unique<ControlCenter>(*this);
  notifs_ = std::make_unique<ControlCenter>(*this, ControlCenter::Kind::Notifications);
  osd_ = std::make_unique<Osd>(*this);
  wallpaper_ = std::make_unique<WallpaperManager>(*this);
  wallpaper_->build();
  bars_ = std::make_unique<BarManager>(*this);
  bars_->build();
  toasts_ = std::make_unique<Toasts>(*this);
  if (!settings_) settings_ = std::make_unique<Settings>(*this);
  else settings_->refresh();
  style_changed.emit();
}

void Shell::refresh_tokens() {
  ds = make_tokens(theme, cfg);
  text_set_scale(cfg.font_scale);
  // Responsive limits: whatever the size settings say, shell windows must fit the smallest connected output.
  int w = 0, h = 0;
  for (auto& o : dpy.outputs) {
    if (o->logical_w() <= 0 || o->px_h <= 0) continue;
    const int lh = o->scale > 0 ? o->px_h / o->scale : o->px_h;
    w = w ? std::min(w, o->logical_w()) : o->logical_w();
    h = h ? std::min(h, lh) : lh;
  }
  if (w > 0 && h > 0) {
    const float room_w = float(w) - 2 * ds.shadow_pad - 24, room_h = float(h) - 2 * ds.shadow_pad - 90;  // 90: bars + margin
    ds.launcher_w = std::max(420.f, std::min(ds.launcher_w, room_w));
    ds.launcher_h = std::max(300.f, std::min(ds.launcher_h, room_h));
    ds.panel_w = std::max(300.f, std::min(ds.panel_w, room_w));
    ds.osd_w = std::min(ds.osd_w, room_w);
    ds.toast_w = std::min(ds.toast_w, room_w);
  }
}

// Open/close animation for a floating surface: fade + a few px of slide. With animations off it just snaps.
void Shell::fade(Surface* s, bool in, std::function<void()> done) {
  if (!s) {
    if (done) done();
    return;
  }
  if (auto it = fades_.find(s); it != fades_.end()) anim.cancel(it->second);
  auto step = [s](bool in_, float t) {
    float k = in_ ? t : 1.f - t;
    s->set_fx(k, (1.f - k) * (in_ ? 10.f : 6.f));
  };
  fades_[s] = anim.run(ds.dur(in ? ds.dur_base : ds.dur_fast), in ? ease_out_cubic : ease_in_cubic, [step, in](float t) { step(in, t); },
                       [this, s, done] {
                         fades_.erase(s);
                         if (done) done();
                       });
}

void Shell::unfade(Surface* s) {
  if (auto it = fades_.find(s); it != fades_.end()) {
    anim.cancel(it->second);
    fades_.erase(it);
  }
}

void Shell::reload() {
  Config old = cfg;
  cfg = load_config(paths);
  theme = load_theme(paths, cfg.theme);
  apply_theme_overrides(theme, cfg);
  refresh_tokens();
  icons.set_theme(cfg.icon_theme);
  layout = scaled_layout(load_layout(paths, cfg.layout), cfg.bar_scale);
  text_set_family(theme.font_ui);
  sprites.load(paths, theme.sprite_pack);
  icons.clear();
  rebuild_ui();
  LOGI("shell", "reloaded (theme=%s layout=%s)", cfg.theme.c_str(), cfg.layout.c_str());
}

static void mkdir_p(const std::string& dir) {
  for (size_t i = 1; i <= dir.size(); ++i)
    if (i == dir.size() || dir[i] == '/') ::mkdir(dir.substr(0, i).c_str(), 0755);
}

void Shell::save_state() {
  mkdir_p(paths.user_data);
  mkdir_p(paths.state_file.substr(0, paths.state_file.rfind('/')));
  if (!write_file_atomic(paths.state_file, serialize_state(cfg, dnd))) LOGW("shell", "cannot write %s", paths.state_file.c_str());
}

// ---- actions ------------------------------------------------------------------------------------------------------
void Shell::toggle_launcher() { launcher_ ? launcher_->toggle() : void(); }
void Shell::open_launcher() { if (launcher_) launcher_->open(); }
void Shell::close_launcher() { if (launcher_) launcher_->close(); }
void Shell::toggle_panel() { if (panel_) panel_->toggle(); }
void Shell::toggle_notifications() { if (notifs_) notifs_->toggle(); }
void Shell::open_panel_page(int page) { if (panel_) panel_->open_page(page == 2 ? ControlCenter::Page::Bluetooth : ControlCenter::Page::Wifi); }
void Shell::close_panel() { if (panel_) panel_->close(); }
Shell::OverlayKind Shell::active_overlay() const {
  if (launcher_ && launcher_->is_open()) return OverlayKind::Launcher;
  if (panel_ && panel_->is_open()) return OverlayKind::Panel;
  if (settings_ && settings_->is_open()) return OverlayKind::Settings;
  if (notifs_ && notifs_->is_open()) return OverlayKind::Notifications;
  return OverlayKind::None;
}

Backdrop& Shell::backdrop() {
  if (!backdrop_) backdrop_ = std::make_unique<Backdrop>(*this);
  return *backdrop_;
}
void Shell::backdrop_sync() {
  if (active_overlay() == OverlayKind::None) {
    if (backdrop_) backdrop_->hide();
  } else {
    backdrop().show();
  }
}

void Shell::dismiss_overlays_except(OverlayKind keep) {
  backdrop().show();  // before the new overlay's own surfaces exist, so they stack above it
  // Deferred one loop turn: the caller is often a click handler inside the overlay being dismissed, and destroying a
  // widget tree from its own callback is a use-after-free. The new overlay is not touched, so ordering is safe.
  loop.defer([this, keep] {
    if (keep != OverlayKind::Launcher && launcher_) launcher_->dismiss();
    if (keep != OverlayKind::Panel && panel_) panel_->destroy();
    if (keep != OverlayKind::Settings && settings_) settings_->dismiss();
    if (keep != OverlayKind::Notifications && notifs_) notifs_->destroy();
  });
}

void Shell::close_active_overlay() {
  switch (active_overlay()) {
    case OverlayKind::Launcher: launcher_->close(); break;
    case OverlayKind::Panel: panel_->close(); break;
    case OverlayKind::Settings: settings_->close(); break;
    case OverlayKind::Notifications: notifs_->close(); break;
    case OverlayKind::None: break;
  }
}

void Shell::toggle_settings() { if (settings_) settings_->toggle(); }
void Shell::open_settings(int page) { if (settings_) settings_->open(page); }

bool Shell::set_theme(const std::string& name) {
  if (paths.find("themes/" + name + ".toml").empty()) return false;
  cfg.theme = name;
  theme = load_theme(paths, name);
  apply_theme_overrides(theme, cfg);
  refresh_tokens();
  text_set_family(theme.font_ui);
  sprites.load(paths, theme.sprite_pack);
  cfg.wallpaper.clear();  // a theme brings its own wallpaper
  if (backdrop_) backdrop_->invalidate();
  save_state();
  loop.defer([this] { rebuild_ui(); });
  return true;
}
// Called by the settings app after it changed cfg: persist, re-theme, rebuild. `gui_key` marks the value as GUI-managed.
void Shell::settings_changed(const char* gui_key, bool rebuild) {
  if (gui_key) cfg.gui_keys.insert(gui_key);
  theme = load_theme(paths, cfg.theme);
  apply_theme_overrides(theme, cfg);
  refresh_tokens();
  icons.set_theme(cfg.icon_theme);
  layout = scaled_layout(load_layout(paths, cfg.layout), cfg.bar_scale);
  save_state();
  if (rebuild) loop.defer([this] { rebuild_ui(); });
}
bool Shell::set_layout(const std::string& id) {
  if (paths.find("layouts/" + id + ".toml").empty()) return false;
  cfg.layout = id;
  layout = scaled_layout(load_layout(paths, id), cfg.bar_scale);
  save_state();
  loop.defer([this] { rebuild_ui(); });
  return true;
}
bool Shell::set_wallpaper(const std::string& path) {
  std::string p = expand_home(path);
  if (!path.empty() && access(p.c_str(), R_OK) != 0) return false;
  cfg.wallpaper = path;
  save_state();
  if (wallpaper_) wallpaper_->build();
  if (backdrop_) backdrop_->invalidate();
  return true;
}

std::vector<std::string> Shell::wallpaper_candidates() const {
  std::set<std::string> found;
  std::vector<std::string> dirs = {paths.user_cfg + "/wallpapers", expand_home("~/Pictures/Wallpapers"), expand_home("~/Pictures/wallpapers")};
  for (auto& d : paths.data_dirs) dirs.push_back(d + "/assets/wallpapers");
  for (auto& d : dirs) {
    DIR* dir = opendir(d.c_str());
    if (!dir) continue;
    while (auto* e = readdir(dir)) {
      std::string n = lower(e->d_name);
      for (const char* ext : {".png", ".jpg", ".jpeg"})
        if (n.size() > std::strlen(ext) && n.compare(n.size() - std::strlen(ext), std::strlen(ext), ext) == 0) found.insert(d + "/" + e->d_name);
    }
    closedir(dir);
  }
  return {found.begin(), found.end()};
}
void Shell::next_wallpaper() {
  auto c = wallpaper_candidates();
  if (c.empty()) return;
  std::string cur = cfg.wallpaper.empty() ? theme.wallpaper : cfg.wallpaper;
  size_t i = 0;
  for (; i < c.size(); ++i)
    if (c[i] == cur) break;
  set_wallpaper(c[(i + 1) % c.size()]);
}

void Shell::set_dnd(bool on) {
  dnd = on;
  notifd.dnd = on;
  save_state();
  dnd_changed.emit();
}

static std::string find_in_path(const char* prog) {
  const char* p = ::getenv("PATH");
  std::string path = p ? p : "/usr/bin:/bin", item;
  for (size_t i = 0; i <= path.size(); ++i) {
    if (i == path.size() || path[i] == ':') {
      if (!item.empty()) {
        std::string f = item + "/" + prog;
        if (::access(f.c_str(), X_OK) == 0) return f;
      }
      item.clear();
    } else item += path[i];
  }
  return {};
}

bool Shell::night_available() const { return !find_in_path("wlsunset").empty() || !find_in_path("gammastep").empty(); }

void Shell::set_night(bool on) {
  if (!on) {
    if (night_pid_ > 0) ::kill(night_pid_, SIGTERM);  // the pidfd handler below cleans up and emits
    return;
  }
  if (night_pidfd_ >= 0) return;
  const std::string ws = find_in_path("wlsunset"), gs = find_in_path("gammastep");
  if (ws.empty() && gs.empty()) return;
  pid_t pid = fork();
  if (pid < 0) return;
  if (pid == 0) {
    if (!ws.empty()) execl(ws.c_str(), "wlsunset", "-t", "3800", "-T", "3800", nullptr);  // equal temps = constant
    else execl(gs.c_str(), "gammastep", "-P", "-O", "3800", nullptr);
    _exit(127);
  }
  int fd = int(syscall(SYS_pidfd_open, pid, 0));
  if (fd < 0) {
    ::kill(pid, SIGTERM);
    waitpid(pid, nullptr, 0);
    return;
  }
  night_pidfd_ = fd;
  night_pid_ = pid;
  loop.add_fd(fd, EPOLLIN, [this, pid](uint32_t) {
    waitpid(pid, nullptr, 0);
    loop.remove_fd(night_pidfd_);
    ::close(night_pidfd_);
    night_pidfd_ = -1;
    night_pid_ = 0;
    night_changed.emit();
  });
  night_changed.emit();
}

void Shell::show_osd(const std::string& kind, float value, bool muted) {
  if (osd_) osd_->show(kind, value, muted);
}

void Shell::power_action(const std::string& w) {
  if (w == "lock") lock_screen();
  else if (w == "suspend") Apps::spawn_shell("systemctl suspend");
  else if (w == "logout") {
    if (!comp().quit()) Apps::spawn_shell("loginctl terminate-session \"$XDG_SESSION_ID\"");
  } else if (w == "reboot") Apps::spawn_shell("systemctl reboot");
  else if (w == "poweroff") Apps::spawn_shell("systemctl poweroff");
}

void Shell::lock_screen() {
  if (lock_pidfd_ >= 0) return;
  pid_t pid = fork();
  if (pid < 0) return;
  if (pid == 0) {
    execl("/proc/self/exe", "pokeshell", "lock", nullptr);
    _exit(127);
  }
  int fd = int(syscall(SYS_pidfd_open, pid, 0));
  if (fd < 0) {
    waitpid(pid, nullptr, 0);
    return;
  }
  lock_pidfd_ = fd;
  loop.add_fd(fd, EPOLLIN, [this, pid](uint32_t) {
    int st = 0;
    waitpid(pid, &st, 0);
    loop.remove_fd(lock_pidfd_);
    ::close(lock_pidfd_);
    lock_pidfd_ = -1;
    if (!(WIFEXITED(st) && WEXITSTATUS(st) == 0)) LOGW("lock", "lock process exited abnormally (status %d)", st);
  });
}

// ---- timers that exist only while somebody needs them -------------------------------------------------------------
void Shell::need_minute(bool on) {
  minute_users_ += on ? 1 : -1;
  if (minute_users_ > 0 && !minute_timer_) {
    std::function<void()> arm;
    static std::function<void()> tick;
    tick = [this] {
      minute_timer_ = 0;
      minute_tick.emit();
      if (minute_users_ > 0) {
        time_t t = ::time(nullptr);
        minute_timer_ = loop.add_timer(uint64_t(60 - t % 60) * 1000 + 50, 0, [this] { tick(); }, 1000);
      }
    };
    time_t t = ::time(nullptr);
    minute_timer_ = loop.add_timer(uint64_t(60 - t % 60) * 1000 + 50, 0, [this] { tick(); }, 1000);
  } else if (minute_users_ <= 0 && minute_timer_) {
    loop.cancel_timer(minute_timer_);
    minute_timer_ = 0;
    minute_users_ = 0;
  }
}
void Shell::need_sprite_anim(bool on) {
  sprite_users_ += on ? 1 : -1;
  if (sprite_users_ > 0 && !sprite_timer_ && cfg.sprite_animation) {
    sprite_timer_ = loop.add_timer(uint64_t(cfg.sprite_period_ms), uint64_t(cfg.sprite_period_ms), [this] {
      sprite_frame ^= 1;
      sprite_tick.emit();
    }, 100);
  } else if (sprite_users_ <= 0 && sprite_timer_) {
    loop.cancel_timer(sprite_timer_);
    sprite_timer_ = 0;
    sprite_users_ = 0;
  }
}

// ---- status + IPC -------------------------------------------------------------------------------------------------
static long proc_kb(const char* file, const char* key) {
  std::string t;
  if (!read_file(file, t)) return -1;
  for (auto& l : split(t, '\n'))
    if (l.rfind(key, 0) == 0) return std::atol(l.c_str() + std::strlen(key));
  return -1;
}

Json Shell::status() const {
  Json j;
  j.set("version", "0.1.0");
  j.set("theme", cfg.theme);
  j.set("layout", cfg.layout);
  Json outs;
  outs.arr_mut();
  for (auto& o : dpy.outputs) {
    Json oj;
    oj.set("name", o->name);
    oj.set("width", o->px_w);
    oj.set("height", o->px_h);
    oj.set("scale", o->scale);
    outs.push(oj);
  }
  j.set("outputs", outs);
  j.set("bars", bars_ ? int(bars_->surface_count()) : 0);
  j.set("compositor", comp().name());
  j.set("hyprland", std::string(comp().name()) == "hyprland" && comp().available());
  j.set("niri", std::string(comp().name()) == "niri" && comp().available());
  j.set("compositor_connected", comp().available());
  j.set("audio", audio.available());
  j.set("battery", battery.present());
  j.set("notifications_daemon", true);
  j.set("dnd", dnd);
  j.set("unread", int(notifd.unread()));
  j.set("launcher_open", launcher_ && launcher_->is_open());
  j.set("panel_open", panel_ && panel_->is_open());
  Json m;
  m.set("rss_kb", double(proc_kb("/proc/self/status", "VmRSS:")));
  m.set("pss_kb", double(proc_kb("/proc/self/smaps_rollup", "Pss:")));
  m.set("private_kb", double(proc_kb("/proc/self/smaps_rollup", "Private_Dirty:")));
  j.set("memory", m);
  j.set("loop_wakeups", double(loop.wakeups()));
  j.set("timers", int(const_cast<EventLoop&>(loop).timer_count()));
  return j;
}

static Json str_list(const std::vector<std::string>& v) {
  Json a;
  a.arr_mut();
  for (auto& s : v) a.push(s);
  return a;
}

void Shell::register_ipc() {
  ipc.on("ping", [](const Json&) { return Json("pong"); });
  ipc.on("status", [this](const Json&) { return status(); });
  ipc.on("commands", [this](const Json&) { return str_list(ipc.commands()); });
  ipc.on("launcher.toggle", [this](const Json&) { toggle_launcher(); return Json(true); });
  ipc.on("launcher.open", [this](const Json&) { open_launcher(); return Json(true); });
  ipc.on("launcher.close", [this](const Json&) { close_launcher(); return Json(true); });
  ipc.on("launcher.query", [this](const Json& a) {
    open_launcher();
    launcher_->set_query(a["text"].as_str());
    return Json(int(launcher_->result_count()));
  });
  // media keys: bind XF86AudioPlay etc. to `pokeshell ctl media playpause|next|previous`; works without any media widget
  for (const char* cmd : {"playpause", "next", "previous"}) {
    ipc.on(std::string("media.") + cmd, [this, cmd](const Json&) {
      mpris.need(true);
      if (std::strcmp(cmd, "playpause") == 0) mpris.play_pause();
      else if (std::strcmp(cmd, "next") == 0) mpris.next();
      else mpris.previous();
      mpris.need(false);
      return Json(true);
    });
  }
  // ---- niri managed config (see services/niricfg.hpp) ----
  ipc.on("niri.get", [this](const Json&) {
    Json out;
    auto v = niricfg->load();
    Json vals, schema;
    for (auto& [k, val] : v) vals.set(k, val);
    for (auto& f : niri_schema()) {
      Json j;
      j.set("key", f.key);
      j.set("group", f.group);
      j.set("label", f.label);
      j.set("default", f.def);
      j.set("note", f.note);
      static const char* kinds[] = {"bool", "int", "float", "enum", "color"};
      j.set("kind", kinds[f.kind]);
      if (f.kind == NiriField::Int || f.kind == NiriField::Float) {
        j.set("min", f.min);
        j.set("max", f.max);
      }
      if (f.kind == NiriField::Enum) j.set("choices", f.choices);
      schema.push(j);
    }
    out.set("values", vals);
    out.set("schema", schema);
    out.set("path", niricfg->managed_path());
    auto inc = niricfg->include_state();
    out.set("include", inc == NiriConfigStore::Include::Present ? "present" : inc == NiriConfigStore::Include::Missing ? "missing" : "no-config");
    return out;
  });
  ipc.on("niri.set", [this](const Json& a) {
    NiriValues in;
    for (auto& [k, val] : a.obj()) {
      if (val.is_bool()) in[k] = val.as_bool() ? "true" : "false";
      else if (val.is_num()) {
        char b[32];
        std::snprintf(b, sizeof b, "%g", val.as_num());
        in[k] = b;
      } else in[k] = val.as_str();
    }
    auto r = niricfg->apply(in);
    if (!r.ok) throw std::runtime_error(r.error);
    Json out;
    out.set("applied", true);
    out.set("validated", r.validated);
    out.set("backup", r.backup);
    out.set("include", niricfg->include_state() == NiriConfigStore::Include::Present ? "present" : "missing");
    return out;
  });
  ipc.on("niri.reset", [this](const Json&) {
    auto r = niricfg->reset_all();
    if (!r.ok) throw std::runtime_error(r.error);
    return Json(true);
  });
  ipc.on("niri.backups", [this](const Json&) { return str_list(niricfg->backups()); });
  ipc.on("niri.restore", [this](const Json& a) {
    std::string err;
    if (!niricfg->restore(a["name"].as_str(), &err)) throw std::runtime_error(err);
    return Json(true);
  });
  ipc.on("niri.include", [this](const Json&) {
    std::string err;
    if (!niricfg->enable_include(&err)) throw std::runtime_error(err);
    return Json(true);
  });
  // `pokeshell ctl ui.scale key=bar_scale pct=0..100` (50 = normal), same mapping as the Settings sliders
  ipc.on("ui.scale", [this](const Json& a) {
    const std::string k = a["key"].as_str();
    const float pct = float(a["pct"].as_num(50));
    if (k == "bar_scale") cfg.bar_scale = scale_from_pct(pct, kBarScaleRange);
    else if (k == "panel_scale") cfg.panel_scale = scale_from_pct(pct, kPanelScaleRange);
    else if (k == "font_scale") cfg.font_scale = scale_from_pct(pct, kFontScaleRange);
    else throw std::runtime_error("key must be bar_scale, panel_scale or font_scale");
    settings_changed(k == "bar_scale" ? "bar_scale" : k == "panel_scale" ? "panel_scale" : "font_scale");
    return Json(true);
  });
  // ---- selectors' backend, scriptable for tests (`net.acquire` / `net.release` mirror opening / closing a selector page)
  ipc.on("net.acquire", [this](const Json&) { netbt.acquire(); return Json(true); });
  ipc.on("net.release", [this](const Json&) { netbt.release(); return Json(true); });
  ipc.on("net.state", [this](const Json&) {
    Json o;
    o.set("wifi_available", Json(netbt.wifi_available()));
    o.set("wifi_enabled", Json(netbt.wifi_enabled()));
    o.set("wifi_status", Json(netbt.wifi_status()));
    Json aps; aps.arr_mut();
    for (auto& a : netbt.aps()) {
      Json j;
      j.set("ssid", Json(a.ssid));
      j.set("strength", Json(a.strength));
      j.set("security", Json(a.security));
      j.set("active", Json(a.active));
      j.set("known", Json(a.known));
      aps.push(j);
    }
    o.set("aps", aps);
    o.set("bt_available", Json(netbt.bt_available()));
    o.set("bt_enabled", Json(netbt.bt_enabled()));
    o.set("bt_scanning", Json(netbt.bt_scanning()));
    o.set("bt_status", Json(netbt.bt_status()));
    Json ds; ds.arr_mut();
    for (auto& d : netbt.bt_devices()) {
      Json j;
      j.set("path", Json(d.path));
      j.set("name", Json(d.name));
      j.set("kind", Json(d.kind));
      j.set("paired", Json(d.paired));
      j.set("connected", Json(d.connected));
      j.set("battery", Json(d.battery));
      ds.push(j);
    }
    o.set("bt_devices", ds);
    return o;
  });
  ipc.on("net.wifi", [this](const Json& a) {
    const std::string op = a["op"].as_str();
    if (op == "refresh") netbt.wifi_refresh();
    else if (op == "scan") netbt.wifi_scan();
    else if (op == "connect") netbt.wifi_connect(a["ssid"].as_str(), a["password"].as_str());
    else if (op == "disconnect") netbt.wifi_disconnect();
    else if (op == "forget") netbt.wifi_forget(a["ssid"].as_str());
    else if (op == "on" || op == "off") netbt.wifi_set_enabled(op == "on");
    else throw std::runtime_error("op: refresh|scan|connect|disconnect|forget|on|off");
    return Json(true);
  });
  ipc.on("net.bt", [this](const Json& a) {
    const std::string op = a["op"].as_str(), p = a["path"].as_str();
    if (op == "refresh") netbt.bt_refresh();
    else if (op == "scan") netbt.bt_scan(true);
    else if (op == "pair") netbt.bt_pair(p);
    else if (op == "connect") netbt.bt_connect(p);
    else if (op == "disconnect") netbt.bt_disconnect(p);
    else if (op == "remove") netbt.bt_remove(p);
    else if (op == "on" || op == "off") netbt.bt_set_enabled(op == "on");
    else throw std::runtime_error("op: refresh|scan|pair|connect|disconnect|remove|on|off");
    return Json(true);
  });
  // `pokeshell ctl ui.backdrop blur=0..100 dim=0..100 tint=0..100` (any subset)
  ipc.on("ui.backdrop", [this](const Json& a) {
    if (a["blur"].is_num()) cfg.backdrop_blur = std::clamp(int(a["blur"].as_num()), 0, 100), cfg.gui_keys.insert("backdrop_blur");
    if (a["dim"].is_num()) cfg.backdrop_dim = std::clamp(int(a["dim"].as_num()), 0, 100), cfg.gui_keys.insert("backdrop_dim");
    if (a["tint"].is_num()) cfg.backdrop_tint = std::clamp(int(a["tint"].as_num()), 0, 100), cfg.gui_keys.insert("backdrop_tint");
    settings_changed(nullptr, false);
    return Json(true);
  });
  ipc.on("overlay.status", [this](const Json&) {
    static const char* names[] = {"none", "launcher", "panel", "settings", "notifications"};
    return Json(names[int(active_overlay())]);
  });
  ipc.on("overlay.close", [this](const Json&) {
    close_active_overlay();
    return Json(true);
  });
  ipc.on("notifications.toggle", [this](const Json&) { toggle_notifications(); return Json(true); });
  ipc.on("panel.page", [this](const Json& a) { open_panel_page(a["page"].as_str() == "bluetooth" ? 2 : 1); return Json(true); });
  ipc.on("panel.toggle", [this](const Json&) { toggle_panel(); return Json(true); });
  ipc.on("panel.close", [this](const Json&) { close_panel(); return Json(true); });
  ipc.on("settings.toggle", [this](const Json&) { toggle_settings(); return Json(true); });
  ipc.on("settings.open", [this](const Json& a) { open_settings(int(a["page"].as_int(-1))); return Json(true); });
  ipc.on("settings.search", [this](const Json& a) { if (settings_) settings_->set_query(a["q"].as_str()); return Json(true); });
  ipc.on("settings.close", [this](const Json&) { if (settings_) settings_->close(); return Json(true); });
  ipc.on("theme.list", [this](const Json&) { return str_list(paths.list_names("themes", ".toml")); });
  ipc.on("theme.set", [this](const Json& a) {
    if (!set_theme(a["name"].as_str())) throw std::runtime_error("unknown theme '" + a["name"].as_str() + "'");
    return Json(true);
  });
  ipc.on("layout.list", [this](const Json&) { return str_list(paths.list_names("layouts", ".toml")); });
  ipc.on("layout.set", [this](const Json& a) {
    if (!set_layout(a["name"].as_str())) throw std::runtime_error("unknown layout '" + a["name"].as_str() + "'");
    return Json(true);
  });
  ipc.on("wallpaper.list", [this](const Json&) { return str_list(wallpaper_candidates()); });
  ipc.on("wallpaper.next", [this](const Json&) { next_wallpaper(); return Json(true); });
  ipc.on("wallpaper.set", [this](const Json& a) {
    if (!set_wallpaper(a["path"].as_str())) throw std::runtime_error("cannot read " + a["path"].as_str());
    return Json(true);
  });
  auto vol = [this](float v) {
    if (!audio.available()) throw std::runtime_error("no audio server");
    audio.set_volume(v);
    show_osd("volume", audio.volume(), audio.muted());
  };
  ipc.on("volume.get", [this](const Json&) { return Json(double(audio.volume())); });
  ipc.on("volume.set", [this, vol](const Json& a) { vol(float(a["value"].as_num()) / (a["value"].as_num() > 1.5 ? 100.f : 1.f)); return Json(true); });
  ipc.on("volume.up", [this, vol](const Json& a) { vol(audio.volume() + float(a["step"].as_num(5)) / 100.f); return Json(true); });
  ipc.on("volume.down", [this, vol](const Json& a) { vol(audio.volume() - float(a["step"].as_num(5)) / 100.f); return Json(true); });
  ipc.on("volume.mute", [this](const Json&) {
    if (!audio.available()) throw std::runtime_error("no audio server");
    audio.toggle_mute();
    show_osd("volume", audio.volume(), audio.muted());
    return Json(true);
  });
  auto bri = [this](float v) {
    if (!sys.has_brightness()) throw std::runtime_error("no backlight");
    sys.set_brightness(v);
    show_osd("brightness", sys.brightness());
  };
  ipc.on("brightness.set", [this, bri](const Json& a) { bri(float(a["value"].as_num()) / (a["value"].as_num() > 1.0 ? 100.f : 1.f)); return Json(true); });
  ipc.on("brightness.up", [this, bri](const Json& a) { bri(sys.brightness() + float(a["step"].as_num(5)) / 100.f); return Json(true); });
  ipc.on("brightness.down", [this, bri](const Json& a) { bri(sys.brightness() - float(a["step"].as_num(5)) / 100.f); return Json(true); });
  ipc.on("dnd.toggle", [this](const Json&) { set_dnd(!dnd); return Json(dnd); });
  ipc.on("dnd.set", [this](const Json& a) { set_dnd(a["on"].as_bool(true)); return Json(dnd); });
  ipc.on("osd.show", [this](const Json& a) {
    show_osd(a["kind"].as_str().empty() ? "volume" : a["kind"].as_str(), float(a["value"].as_num(0.5)), a["muted"].as_bool());
    return Json(true);
  });
  ipc.on("notify", [this](const Json& a) {
    Notification n;
    n.app = a["app"].as_str().empty() ? "pokeshell" : a["app"].as_str();
    n.summary = a["summary"].as_str();
    n.body = a["body"].as_str();
    n.icon = a["icon"].as_str();
    n.urgency = a["urgency"].as_int(1);
    n.expire_ms = a["timeout"].as_int(-1);
    for (auto& act : a["actions"].arr()) n.actions.emplace_back(act.as_str(), act.as_str());
    return Json(double(notifd.add(std::move(n))));
  });
  ipc.on("notify.close", [this](const Json& a) { notifd.close(uint32_t(a["id"].as_int()), 3); return Json(true); });
  ipc.on("lock", [this](const Json&) { lock_screen(); return Json(true); });
  ipc.on("reload", [this](const Json&) { loop.defer([this] { reload(); }); return Json(true); });
  ipc.on("quit", [this](const Json&) { loop.defer([this] { loop.quit(0); }); return Json(true); });
#ifdef PS_TESTHOOKS
  // Synthetic input for CI: drives the real widget tree through the same Surface::handle_* entry points as Wayland.
  auto find = [this](const std::string& name) -> Surface* {
    if (name == "launcher") return launcher_ ? launcher_->card_surface() : nullptr;
    if (name == "panel") return panel_ ? panel_->surface() : nullptr;
    if (name == "notifications") return notifs_ ? notifs_->surface() : nullptr;
    if (name == "settings") return settings_ ? settings_->surface() : nullptr;
    if (name == "osd") return osd_ ? osd_->surface() : nullptr;
    if (name == "toast") return toasts_ ? toasts_->surface() : nullptr;
    if (name.rfind("bar:", 0) == 0 && bars_) return bars_->find(name.substr(4));
    return nullptr;
  };
  ipc.on("test.surfaces", [this, find](const Json&) {
    Json o;
    // full-screen input catchers must exist only while their overlay is open (stale ones would block the desktop)
    if (launcher_ && launcher_->has_catcher()) o.set("catcher:launcher", Json("fullscreen"));
    if (panel_ && panel_->has_catcher()) o.set("catcher:panel", Json("fullscreen"));
    if (notifs_ && notifs_->has_catcher()) o.set("catcher:notifications", Json("fullscreen"));
    if (backdrop_ && backdrop_->has_surface()) o.set("backdrop", Json(backdrop_->visible() ? "visible" : "fading"));
    for (const char* n : {"launcher", "panel", "settings", "notifications", "osd", "toast"})
      if (Surface* s = find(n)) o.set(n, Json(std::to_string(s->lw()) + "x" + std::to_string(s->lh())));
    if (bars_)
      for (Surface* s : bars_->surfaces()) o.set("bar:" + s->spec().ns, Json(std::to_string(s->lw()) + "x" + std::to_string(s->lh())));
    return o;
  });
  ipc.on("test.click", [find](const Json& a) {
    Surface* s = find(a["surface"].as_str());
    if (!s) throw std::runtime_error("no such surface");
    float x = float(a["x"].as_num()), y = float(a["y"].as_num());
    uint32_t b = a["button"].as_int(0) == 1 ? BTN_RIGHT : BTN_LEFT;
    s->handle_pointer({PtrEvent::Motion, x, y, 0, 0});
    s->handle_pointer({PtrEvent::Press, x, y, b, 0});
    s->handle_pointer({PtrEvent::Release, x, y, b, 0});
    return Json(true);
  });
  ipc.on("test.key", [find](const Json& a) {
    Surface* s = find(a["surface"].as_str());
    if (!s) throw std::runtime_error("no such surface");
    KeyEvent e;
    e.sym = uint32_t(a["sym"].as_int());
    e.utf8 = a["text"].as_str();
    e.ctrl = a["ctrl"].as_bool();
    s->handle_key(e);
    return Json(true);
  });
  ipc.on("test.tree", [find, this](const Json& a) {
    Surface* s = find(a["surface"].as_str());
    if (!s || !s->root()) throw std::runtime_error("no such surface");
    Json out;
    std::function<void(Widget*, int)> walk = [&](Widget* w, int d) {
      if (!w->visible) return;
      Json n;
      n.set("d", d);
      n.set("x", w->rect.x), n.set("y", w->rect.y), n.set("w", w->rect.w), n.set("h", w->rect.h);
      if (dynamic_cast<Button*>(w)) n.set("button", true);
      if (auto* l = dynamic_cast<Label*>(w)) n.set("text", l->text());
      out.push(n);
      for (auto& k : w->kids) walk(k.get(), d + 1);
    };
    out = Json(Json::Array{});
    walk(s->root(), 0);
    return out;
  });
#endif
}

}  // namespace ps
