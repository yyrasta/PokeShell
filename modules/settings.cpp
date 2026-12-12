// SPDX-License-Identifier: MIT
#include "modules/settings.hpp"

#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <algorithm>
#include <cmath>

#include "wlr-layer-shell-unstable-v1-client-protocol.h"

namespace ps {

namespace {

struct Page {
  const char* name;
  Icon icon;
};
const Page kPages[] = {{"Appearance", Icon::Palette}, {"Surfaces", Icon::Layout}, {"Bar", Icon::Sliders}, {"Modules", Icon::Grid},
                       {"Sizing", Icon::Settings},    {"Behavior", Icon::Check},  {"System", Icon::Power}};
constexpr int kNumPages = int(sizeof(kPages) / sizeof(kPages[0]));

struct Mod {
  const char* id;
  const char* label;
};
const Mod kModules[] = {{"workspaces", "Workspaces"}, {"window_title", "Window title"}, {"clock", "Clock"},       {"battery", "Battery"},
                        {"volume", "Volume"},         {"network", "Network"},           {"notif_bell", "Bell"},   {"sprite", "Mascot"},
                        {"dock", "Dock"},             {"cc_btn", "Control button"},     {"launcher_btn", "Launcher button"}, {"power_btn", "Power button"}};

// Catppuccin Mocha accents (also fine on every other dark theme).
const std::pair<const char*, const char*> kAccents[] = {
    {"#b4befe", "Lavender"}, {"#cba6f7", "Mauve"}, {"#f5c2e7", "Pink"},  {"#f38ba8", "Red"},   {"#fab387", "Peach"},  {"#f9e2af", "Yellow"},
    {"#a6e3a1", "Green"},    {"#94e2d5", "Teal"},  {"#89dceb", "Sky"},   {"#89b4fa", "Blue"}};

bool in_path(const std::string& exe) {
  const char* p = std::getenv("PATH");
  if (!p) return false;
  for (auto& d : split(p, ':'))
    if (!d.empty() && access((d + "/" + exe).c_str(), X_OK) == 0) return true;
  return false;
}

struct Swatch : Widget {
  Color c;
  bool sel = false;
  float d = 24;
  Color ring;
  Swatch() { cursor = Cursor::Pointer; }
  std::function<void()> on_click;
  Size measure(Painter&) override { return {d + 6, d + 6}; }
  void draw_self(Painter& p) override {
    Rect r{rect.x + 3, rect.y + 3, d, d};
    p.fill_rrect(r, d / 2, c);
    if (sel) p.stroke_rrect(Rect{rect.x + 0.5f, rect.y + 0.5f, d + 5, d + 5}, (d + 5) / 2, ring, 2);
    else if (hovered) p.stroke_rrect(Rect{rect.x + 1.5f, rect.y + 1.5f, d + 3, d + 3}, (d + 3) / 2, ring.with_alpha(0.4f), 1.5f);
  }
  bool pointer(const PtrEvent& e) override {
    if (e.type == PtrEvent::Release && rect.contains(e.x, e.y) && on_click) {
      on_click();
      return true;
    }
    return e.type == PtrEvent::Press;
  }
  void hover_changed() override { invalidate(); }
};

// Builders -----------------------------------------------------------------------------------------------------------
struct Ctx {
  Shell& sh;
  const Theme& th;
  const Tokens& ds;
  std::function<void()> refresh_page;
};

std::unique_ptr<Widget> setting_row(Ctx& c, const std::string& label, const std::string& desc, std::unique_ptr<Widget> ctrl) {
  auto row = std::make_unique<Box>(true, c.ds.sp3);
  row->stretch = true;
  row->set_pad(c.ds.sp3, c.ds.sp2 + 1);
  row->bg = c.th.surface.with_alpha(0.5f);
  row->radius = c.ds.r_sm;
  auto col = std::make_unique<Box>(false, 1);
  col->cross_start = true;
  col->flex = 1;
  col->add(std::make_unique<Label>(label, c.ds.body_b, c.th.text));
  if (!desc.empty()) col->add(std::make_unique<Label>(desc, c.ds.caption, c.th.text_dim))->max_w = 300;
  row->adopt(std::move(col));
  row->adopt(std::move(ctrl));
  return row;
}

std::unique_ptr<Widget> chip_row(Ctx& c, const std::vector<std::pair<std::string, std::string>>& items, const std::string& current, int per_row,
                                 std::function<void(const std::string&)> apply) {
  auto col = std::make_unique<Box>(false, c.ds.sp1);
  col->cross_start = true;
  for (size_t i = 0; i < items.size(); i += size_t(per_row)) {
    auto row = std::make_unique<Box>(true, c.ds.sp1);
    for (size_t k = i; k < std::min(items.size(), i + size_t(per_row)); ++k) {
      const bool sel = items[k].first == current;
      auto b = std::make_unique<Button>(true, 0);
      b->set_pad(c.ds.sp3, c.ds.sp1 + 1);
      b->radius = c.ds.r_sm;
      b->bg = sel ? c.th.accent : c.th.surface_hi.with_alpha(0.8f);
      b->hover_bg = (sel ? c.th.accent_fg : c.th.text).with_alpha(0.12f);
      b->add(std::make_unique<Label>(items[k].second, c.ds.label, sel ? c.th.accent_fg : c.th.text));
      std::string id = items[k].first;
      b->on_click = [apply, id] { apply(id); };
      row->adopt(std::move(b));
    }
    col->adopt(std::move(row));
  }
  return col;
}

std::unique_ptr<Widget> stepper(Ctx& c, const std::string& text, std::function<void()> dec, std::function<void()> inc) {
  auto row = std::make_unique<Box>(true, c.ds.sp2);
  auto btn = [&](const char* t, std::function<void()> fn) {
    auto b = std::make_unique<Button>(true, 0);
    b->set_pad(c.ds.sp3, c.ds.sp1);
    b->radius = c.ds.r_sm;
    b->bg = c.th.surface_hi.with_alpha(0.8f);
    b->hover_bg = c.th.text.with_alpha(c.ds.hover_alpha * 1.5f);
    b->add(std::make_unique<Label>(t, c.ds.title, c.th.text));
    b->on_click = std::move(fn);
    return b;
  };
  row->adopt(btn("−", std::move(dec)));
  auto v = std::make_unique<Label>(text, TextStyle{13, 600, true}, c.th.text);
  v->center = true;
  v->max_w = 70;
  auto vb = std::make_unique<Box>(true, 0);
  vb->min_w = 58;
  vb->center_main = true;
  vb->adopt(std::move(v));
  row->adopt(std::move(vb));
  row->adopt(btn("+", std::move(inc)));
  return row;
}

std::unique_ptr<Widget> make_toggle(Ctx& c, bool on, std::function<void(bool)> fn) {
  auto t = std::make_unique<Toggle>();
  t->on = on;
  t->on_c = c.th.accent;
  t->off_c = c.th.text.with_alpha(0.2f);
  t->knob = c.th.dark ? Color{1, 1, 1, 1} : c.th.surface;
  t->on_toggle = std::move(fn);
  return t;
}

std::string pct(float v) { return std::to_string(int(std::lround(v * 100))) + "%"; }

}  // namespace

void Settings::open(int page) {
  if (surf_ && !closing_) {
    if (page >= 0) set_page(page);
    return;
  }
  if (surf_) destroy();
  if (page >= 0) page_ = std::clamp(page, 0, kNumPages - 1);
  sh_.close_launcher();
  sh_.close_panel();
  const Tokens& ds = sh_.ds;
  surf_ = std::make_unique<Surface>(sh_.dpy, &sh_.theme);
  surf_->set_root(build_root());
  SurfaceSpec s;
  s.ns = "pokeshell-settings";
  s.layer = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
  s.anchor = 0;
  s.w = int(ds.launcher_w * 0.92f + ds.shadow_pad * 2);
  s.fit_h = true;
  s.keyboard = ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND;
  s.output = sh_.dpy.outputs.empty() ? nullptr : sh_.dpy.outputs.front().get();
  surf_->on_key = [this](const KeyEvent& e) {
    if (e.sym == XKB_KEY_Escape) {
      sh_.loop.defer([this] { close(); });
      return true;
    }
    if (e.ctrl && e.sym == XKB_KEY_Tab) { set_page((page_ + 1) % kNumPages); return true; }
    return false;
  };
  surf_->on_mapped = [this] {
    if (!surf_) return;
    if (sh_.cfg.blur) {
      const float p = sh_.ds.shadow_pad;
      surf_->set_blur_rounded({p, p, float(surf_->lw()) - 2 * p, float(surf_->lh()) - 2 * p}, sh_.ds.r_lg);
    }
    sh_.fade(surf_.get(), true);
  };
  surf_->set_fx(0, 10);
  surf_->create(s);
}

void Settings::destroy() {
  if (surf_) sh_.unfade(surf_.get());
  surf_.reset();
  closing_ = false;
}

void Settings::close() {
  if (!surf_ || closing_) return;
  closing_ = true;
  sh_.fade(surf_.get(), false, [this] { sh_.loop.defer([this] { destroy(); }); });
}

void Settings::set_page(int p) {
  page_ = std::clamp(p, 0, kNumPages - 1);
  refresh();
}

void Settings::refresh() {
  if (!surf_ || closing_) return;
  surf_->set_root(build_root());
  surf_->request_layout();
  if (sh_.cfg.blur) {
    const float p = sh_.ds.shadow_pad;
    surf_->set_blur_rounded({p, p, float(surf_->lw()) - 2 * p, float(surf_->lh()) - 2 * p}, sh_.ds.r_lg);
  }
}

std::unique_ptr<Box> Settings::build_root() {
  Shell& sh = sh_;
  Config& cfg = sh.cfg;
  Ctx c{sh, sh.theme, sh.ds, [this] { sh_.loop.defer([this] { refresh(); }); }};
  const Theme& th = c.th;
  const Tokens& ds = c.ds;
  auto outer = std::make_unique<Box>(false, 0);
  outer->set_pad(ds.shadow_pad);
  auto glass = std::make_unique<Box>(true, 0);
  glass->glass = true;
  glass->bg = th.bg;
  glass->radius = ds.r_lg;
  glass->border_alpha = ds.border_alpha;
  glass->shadow_spread = ds.shadows ? ds.shadow_spread : 0;
  glass->shadow_alpha = ds.shadow_alpha;
  glass->stretch = true;
  glass->min_w = ds.launcher_w * 0.92f;
  glass->min_h = ds.launcher_h - 24;

  // sidebar
  auto side = std::make_unique<Box>(false, 2);
  side->set_pad(ds.sp3, ds.sp4);
  side->stretch = true;
  side->min_w = 176;
  side->add(std::make_unique<Label>("SETTINGS", ds.caption, th.text_dim));
  side->adopt(std::make_unique<Spacer>(ds.sp1));
  for (int i = 0; i < kNumPages; ++i) {
    auto b = std::make_unique<Button>(true, ds.sp3);
    b->set_pad(ds.sp3, ds.sp2 + 1);
    b->radius = ds.r_sm;
    b->stretch = true;
    b->hover_bg = th.text.with_alpha(ds.hover_alpha);
    b->active_bg = th.accent.with_alpha(0.18f);
    b->active = i == page_;
    b->add(std::make_unique<IconW>(kPages[i].icon, ds.ic_md, b->active ? th.accent : th.text_dim));
    auto l = std::make_unique<Label>(kPages[i].name, ds.body_b, b->active ? th.text : th.text_dim);
    l->flex = 1;
    b->adopt(std::move(l));
    b->on_click = [this, i] { sh_.loop.defer([this, i] { set_page(i); }); };
    side->adopt(std::move(b));
  }
  glass->adopt(std::move(side));
  struct VLine : Widget {
    Color c;
    Size measure(Painter&) override { return {1, 1}; }
    void draw_self(Painter& p) override { p.fill_rrect(rect, 0, c); }
  };
  auto vl = std::make_unique<VLine>();
  vl->c = th.border;
  glass->adopt(std::move(vl));

  // content
  auto content = std::make_unique<Box>(false, ds.sp2);
  content->set_pad(ds.sp4, ds.sp4);
  content->stretch = true;
  content->flex = 1;
  {
    auto head = std::make_unique<Box>(true, ds.sp3);
    auto t = std::make_unique<Label>(kPages[page_].name, ds.head, th.text);
    t->flex = 1;
    head->adopt(std::move(t));
    auto x = std::make_unique<Button>(true, 0);
    x->set_pad(ds.sp2, ds.sp2);
    x->radius = ds.r_sm;
    x->hover_bg = th.text.with_alpha(ds.hover_alpha);
    x->add(std::make_unique<IconW>(Icon::Close, ds.ic_md, th.text_dim));
    x->on_click = [this] { sh_.loop.defer([this] { close(); }); };
    head->adopt(std::move(x));
    content->adopt(std::move(head));
  }
  Box& P = *content;
  auto add = [&](std::unique_ptr<Widget> w) { P.adopt(std::move(w)); };

  switch (page_) {
    case 0: {  // Appearance
      std::vector<std::pair<std::string, std::string>> themes;
      for (auto& n : sh.paths.list_names("themes", ".toml")) themes.emplace_back(n, n);
      add(setting_row(c, "Theme", "Palette, wallpaper and mascot pack", chip_row(c, themes, cfg.theme, 3, [&sh](const std::string& n) { sh.set_theme(n); })));
      auto sw = std::make_unique<Box>(true, 0);
      for (auto& [hex, name] : kAccents) {
        auto s = std::make_unique<Swatch>();
        Color col;
        col.parse(hex);
        s->c = col;
        s->ring = th.text;
        s->sel = lower(cfg.accent) == hex;
        s->on_click = [&sh, h = std::string(hex)] {
          sh.cfg.accent = h;
          sh.settings_changed("accent");
        };
        sw->adopt(std::move(s));
      }
      auto reset = std::make_unique<Button>(true, 0);
      reset->set_pad(c.ds.sp2, c.ds.sp1);
      reset->radius = ds.r_sm;
      reset->hover_bg = th.text.with_alpha(ds.hover_alpha);
      reset->add(std::make_unique<Label>("theme", ds.caption, th.text_dim));
      reset->on_click = [&sh] {
        sh.cfg.accent.clear();
        sh.settings_changed("accent");
      };
      sw->adopt(std::move(reset));
      add(setting_row(c, "Accent colour", "Active workspace, selection, sliders", std::move(sw)));
      std::vector<std::pair<std::string, std::string>> icons = {{"", "Auto"}};
      for (auto& n : sh.icons.theme.installed_themes()) {
        if (icons.size() >= 7) break;
        icons.emplace_back(n, n);
      }
      add(setting_row(c, "Icon theme", cfg.icon_theme.empty() ? "Following the GTK setting" : "Used for app icons", chip_row(c, icons, cfg.icon_theme, 4, [&sh](const std::string& n) {
        sh.cfg.icon_theme = n;
        sh.settings_changed("icon_theme");
      })));
      break;
    }
    case 1: {  // Surfaces
      const int rad = int(std::lround(cfg.radius >= 0 ? cfg.radius : th.radius));
      add(setting_row(c, "Corner radius", "Panels, cards and the bar", stepper(c, std::to_string(rad) + " px", [&sh, rad] {
        sh.cfg.radius = float(std::max(0, rad - 2));
        sh.settings_changed("radius");
      }, [&sh, rad] {
        sh.cfg.radius = float(std::min(32, rad + 2));
        sh.settings_changed("radius");
      })));
      const float op = cfg.opacity >= 0 ? cfg.opacity : th.bg.a;
      add(setting_row(c, "Transparency", "Opacity of bar and panels", stepper(c, pct(op), [&sh, op] {
        sh.cfg.opacity = std::max(0.3f, std::round((op - 0.05f) * 20) / 20);
        sh.settings_changed("opacity");
      }, [&sh, op] {
        sh.cfg.opacity = std::min(1.0f, std::round((op + 0.05f) * 20) / 20);
        sh.settings_changed("opacity");
      })));
      add(setting_row(c, "Background blur", "Needs compositor support (Hyprland: yes)", make_toggle(c, cfg.blur, [&sh](bool v) {
        sh.cfg.blur = v;
        sh.settings_changed("blur");
      })));
      add(setting_row(c, "Soft shadows", "Cheap, but turn off on very weak GPUs", make_toggle(c, cfg.shadows, [&sh](bool v) {
        sh.cfg.shadows = v;
        sh.settings_changed("shadows");
      })));
      add(setting_row(c, "Animation speed", "Fades and slides. Off = instant", chip_row(c, {{"0", "Off"}, {"0.6", "Calm"}, {"1", "Normal"}, {"1.6", "Snappy"}}, [&] {
        const float a = cfg.anim_speed;
        return a <= 0.01f ? std::string("0") : a < 0.8f ? "0.6" : a < 1.3f ? "1" : "1.6";
      }(), 4, [&sh](const std::string& v) {
        sh.cfg.anim_speed = std::stof(v);
        sh.settings_changed("anim_speed", false);
      })));
      break;
    }
    case 2: {  // Bar
      std::vector<std::pair<std::string, std::string>> layouts;
      for (auto& n : sh.paths.list_names("layouts", ".toml")) layouts.emplace_back(n, n);
      add(setting_row(c, "Layout", "Where the bar lives and how it looks", chip_row(c, layouts, cfg.layout, 4, [&sh](const std::string& n) { sh.set_layout(n); })));
      add(setting_row(c, "Workspace style", "Roman numerals, arabic or pixel digits", chip_row(c, {{"roman", "I II III"}, {"pills", "1 2 3"}, {"pixel", "Pixel"}}, cfg.ws_style, 3, [&sh](const std::string& v) {
        sh.cfg.ws_style = v;
        sh.settings_changed("ws_style");
      })));
      add(setting_row(c, "Bar size", "Thickness of every bar", stepper(c, pct(cfg.bar_scale), [&sh] {
        sh.cfg.bar_scale = std::max(0.8f, std::round((sh.cfg.bar_scale - 0.1f) * 10) / 10);
        sh.settings_changed("bar_scale");
      }, [&sh] {
        sh.cfg.bar_scale = std::min(1.6f, std::round((sh.cfg.bar_scale + 0.1f) * 10) / 10);
        sh.settings_changed("bar_scale");
      })));
      add(setting_row(c, "Clock", "", chip_row(c, {{"%H:%M", "24 h"}, {"%I:%M %p", "12 h"}}, cfg.time_format, 2, [&sh](const std::string& v) {
        sh.cfg.time_format = v;
        sh.settings_changed("time_format");
      })));
      add(setting_row(c, "Date", "", chip_row(c, {{"%a %d %b", "Sat 12 Dec"}, {"%b %d", "Dec 12"}, {"%d/%m", "12/12"}}, cfg.date_format, 3, [&sh](const std::string& v) {
        sh.cfg.date_format = v;
        sh.settings_changed("date_format");
      })));
      break;
    }
    case 3: {  // Modules
      auto grid = std::make_unique<Box>(true, ds.sp2);
      grid->stretch = true;
      grid->cross_start = true;
      Box* cols[2];
      for (auto& k : cols) {
        auto col = std::make_unique<Box>(false, ds.sp1);
        col->flex = 1;
        col->stretch = true;
        k = grid->add(std::move(col));
      }
      int i = 0;
      for (auto& m : kModules) {
        std::string id = m.id;
        cols[i++ % 2]->adopt(setting_row(c, m.label, "", make_toggle(c, !cfg.module_hidden(id), [&sh, id](bool on) {
          auto& hm = sh.cfg.hidden_modules;
          hm.erase(std::remove(hm.begin(), hm.end(), id), hm.end());
          if (!on) hm.push_back(id);
          sh.settings_changed("hidden_modules");
        })));
      }
      add(std::move(grid));
      add(std::make_unique<Label>("Hidden modules disappear from every bar layout.", ds.caption, th.text_dim));
      break;
    }
    case 4: {  // Sizing
      add(setting_row(c, "Panel size", "Launcher, control center, notifications", stepper(c, pct(cfg.panel_scale), [&sh] {
        sh.cfg.panel_scale = std::max(0.8f, std::round((sh.cfg.panel_scale - 0.1f) * 10) / 10);
        sh.settings_changed("panel_scale");
      }, [&sh] {
        sh.cfg.panel_scale = std::min(1.4f, std::round((sh.cfg.panel_scale + 0.1f) * 10) / 10);
        sh.settings_changed("panel_scale");
      })));
      add(setting_row(c, "Text size", "Every label in the shell", stepper(c, pct(cfg.font_scale), [&sh] {
        sh.cfg.font_scale = std::max(0.8f, std::round((sh.cfg.font_scale - 0.1f) * 10) / 10);
        sh.settings_changed("font_scale");
      }, [&sh] {
        sh.cfg.font_scale = std::min(1.4f, std::round((sh.cfg.font_scale + 0.1f) * 10) / 10);
        sh.settings_changed("font_scale");
      })));
      add(setting_row(c, "Bar size", "Same as in the Bar page", stepper(c, pct(cfg.bar_scale), [&sh] {
        sh.cfg.bar_scale = std::max(0.8f, std::round((sh.cfg.bar_scale - 0.1f) * 10) / 10);
        sh.settings_changed("bar_scale");
      }, [&sh] {
        sh.cfg.bar_scale = std::min(1.6f, std::round((sh.cfg.bar_scale + 0.1f) * 10) / 10);
        sh.settings_changed("bar_scale");
      })));
      break;
    }
    case 5: {  // Behavior
      std::vector<std::pair<std::string, std::string>> terms;
      for (const char* t : {"kitty", "foot", "alacritty", "wezterm", "ghostty", "konsole", "gnome-terminal"})
        if (in_path(t) || cfg.terminal == t) terms.emplace_back(t, t);
      if (terms.empty()) terms.emplace_back(cfg.terminal, cfg.terminal);
      add(setting_row(c, "Terminal", "Used for terminal apps in the launcher", chip_row(c, terms, cfg.terminal, 4, [&sh](const std::string& v) {
        sh.cfg.terminal = v;
        sh.settings_changed("terminal", false);
      })));
      add(setting_row(c, "Notification time", "How long a toast stays", chip_row(c, {{"3000", "3 s"}, {"6000", "6 s"}, {"10000", "10 s"}}, std::to_string(cfg.toast_timeout_ms), 3, [&sh](const std::string& v) {
        sh.cfg.toast_timeout_ms = std::stoi(v);
        sh.settings_changed("toast_timeout_ms", false);
      })));
      add(setting_row(c, "OSD time", "Volume / brightness pop-up", chip_row(c, {{"1000", "1 s"}, {"1400", "1.4 s"}, {"2500", "2.5 s"}}, std::to_string(cfg.osd_timeout_ms), 3, [&sh](const std::string& v) {
        sh.cfg.osd_timeout_ms = std::stoi(v);
        sh.settings_changed("osd_timeout_ms", false);
      })));
      add(setting_row(c, "Wallpaper layer", "Let the shell draw the wallpaper", make_toggle(c, cfg.wallpaper_enabled, [&sh](bool v) {
        sh.cfg.wallpaper_enabled = v;
        sh.settings_changed("wallpaper_enabled");
      })));
      add(setting_row(c, "Mascot animation", "Idle bobbing of the bar mascot", make_toggle(c, cfg.sprite_animation, [&sh](bool v) {
        sh.cfg.sprite_animation = v;
        sh.settings_changed("sprite_animation", false);
      })));
      auto nw = std::make_unique<Button>(true, ds.sp2);
      nw->set_pad(ds.sp3, ds.sp1 + 1);
      nw->radius = ds.r_sm;
      nw->bg = th.surface_hi.with_alpha(0.8f);
      nw->hover_bg = th.text.with_alpha(ds.hover_alpha * 1.5f);
      nw->add(std::make_unique<Label>("Next", ds.label, th.text));
      nw->on_click = [&sh] { sh.next_wallpaper(); };
      add(setting_row(c, "Wallpaper", "Cycle through bundled and ~/Pictures/Wallpapers", std::move(nw)));
      break;
    }
    default: {  // System
      auto act = [&](const char* label, Icon ic, std::function<void()> fn) {
        auto b = std::make_unique<Button>(true, ds.sp2);
        b->set_pad(ds.sp3, ds.sp1 + 1);
        b->radius = ds.r_sm;
        b->bg = th.surface_hi.with_alpha(0.8f);
        b->hover_bg = th.text.with_alpha(ds.hover_alpha * 1.5f);
        b->add(std::make_unique<IconW>(ic, ds.ic_sm, th.text));
        b->add(std::make_unique<Label>(label, ds.label, th.text));
        b->on_click = std::move(fn);
        return b;
      };
      add(setting_row(c, "Lock screen", "ext-session-lock + PAM", act("Lock now", Icon::Lock, [&sh] { sh.loop.defer([&sh] { sh.lock_screen(); }); })));
      add(setting_row(c, "Reload", "Re-read config.toml, themes and layouts", act("Reload", Icon::Restart, [&sh] { sh.loop.defer([&sh] { sh.reload(); }); })));
      add(setting_row(c, "Reset appearance", "Forget every override made in this app", act("Reset", Icon::Close, [&sh] {
        Config& k = sh.cfg;
        k.accent.clear();
        k.radius = k.opacity = -1;
        k.hidden_modules.clear();
        k.font_scale = k.bar_scale = k.panel_scale = k.anim_speed = 1;
        k.shadows = true;
        k.ws_style = "roman";
        sh.settings_changed("accent");
      })));
      add(std::make_unique<Label>("PokeShell · native C++20 · config: ~/.config/pokeshell · state: ~/.local/state/pokeshell", ds.caption, th.text_dim));
      break;
    }
  }
  glass->adopt(std::move(content));
  outer->adopt(std::move(glass));
  return outer;
}

}  // namespace ps
