// SPDX-License-Identifier: MIT
#include "modules/panel.hpp"

#include <xkbcommon/xkbcommon-keysyms.h>

#include <ctime>

#include "wlr-layer-shell-unstable-v1-client-protocol.h"

namespace ps {

PopupPlacement popup_placement(const Layout& l) {
  using A = zwlr_layer_surface_v1_anchor;
  int top = 8, right = 10, left = 10;
  bool has_top = false, has_left = false;
  for (auto& b : l.bars) {
    if (b.edge == "top") {
      has_top = true;
      top = std::max(top, b.margin[0] + b.thickness + 8);
    } else if (b.edge == "left") {
      has_left = true;
      left = std::max(left, b.thickness + 8);
    } else if (b.edge == "right") right = std::max(right, b.thickness + 8);
  }
  PopupPlacement p{};
  if (has_left && !has_top) {
    p.anchor = A::ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | A::ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
    p.margin[0] = 10, p.margin[3] = left;
  } else {
    p.anchor = A::ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | A::ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    p.margin[0] = top, p.margin[1] = right;
  }
  return p;
}

namespace {

Box* card(Box& parent, const Theme& th, bool horizontal, float spacing, float pad_h = 12, float pad_v = 12) {
  auto b = std::make_unique<Box>(horizontal, spacing);
  b->set_pad(pad_h, pad_v);
  b->bg = th.surface;
  b->radius = th.radius - 2;
  b->stretch = true;
  return parent.add(std::move(b));
}

struct Tile : Button {
  Color on_bg, off_bg;
  Tile() : Button(false, 3) {}
};

}  // namespace

void ControlCenter::open() {
  if (is_open()) return;
  sh_.close_launcher();
  build();
}

void ControlCenter::close() {
  conns_.clear();
  surf_.reset();
  catcher_.reset();
}

void ControlCenter::build() {
  const Theme& th = sh_.theme;
  Shell& sh = sh_;
  Output* out = sh.dpy.outputs.empty() ? nullptr : sh.dpy.outputs.front().get();

  catcher_ = std::make_unique<Surface>(sh.dpy, &sh.theme);
  SurfaceSpec cs;
  cs.ns = "pokeshell-panel-catcher";
  cs.layer = ZWLR_LAYER_SHELL_V1_LAYER_TOP;
  cs.anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
              ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
  cs.exclusive = -1;
  cs.pixel_catcher = true;
  cs.output = out;
  catcher_->on_raw_pointer = [this](const PtrEvent& e) {
    if (e.type == PtrEvent::Press) sh_.loop.defer([this] { close(); });
  };
  catcher_->create(cs);

  auto root = std::make_unique<Box>(false, 10);
  root->set_pad(14, 14);
  root->bg = th.bg.with_alpha(std::max(th.bg.a, 0.97f));
  root->border = th.border.with_alpha(std::min(1.f, th.border.a * 1.6f));
  root->radius = th.radius + 4;
  root->stretch = true;
  Box& R = *root;

  // ---- header ----------------------------------------------------------------------------------------------------
  {
    auto h = std::make_unique<Box>(true, 12);
    if (const Sprite* sp = sh.sprites.get(0)) {
      auto s = std::make_unique<SpriteW>();
      s->size = 32;
      s->set(sp, sh.sprite_frame);
      h->adopt(std::move(s));
    }
    auto col = std::make_unique<Box>(false, 1);
    col->flex = 1;
    col->cross_start = true;
    time_t t = ::time(nullptr);
    tm lt;
    localtime_r(&t, &lt);
    const char* greet = lt.tm_hour < 5 ? "Still up?" : lt.tm_hour < 12 ? "Good morning" : lt.tm_hour < 18 ? "Good afternoon" : "Good evening";
    col->add(std::make_unique<Label>(greet, TextStyle{16, 600}, th.text));
    std::string sub = "up " + SysInfo::uptime_text() + "  ·  RAM " + std::to_string(SysInfo::mem_percent()) + "%  ·  load " + [] {
      char b[16];
      std::snprintf(b, sizeof b, "%.1f", SysInfo::load1());
      return std::string(b);
    }();
    col->add(std::make_unique<Label>(sub, TextStyle{11, 500}, th.text_dim));
    h->adopt(std::move(col));
    R.adopt(std::move(h));
  }

  // ---- quick tiles -----------------------------------------------------------------------------------------------
  {
    auto row = std::make_unique<Box>(true, 8);
    row->stretch = true;
    auto make_tile = [&](Icon ic, const std::string& name, const std::string& state, bool on, bool avail, std::function<void()> fn) {
      auto t = std::make_unique<Button>(false, 3);
      t->set_pad(12, 10);
      t->radius = th.radius - 2;
      t->bg = on ? th.accent : th.surface;
      t->hover_bg = (on ? th.accent_fg : th.text).with_alpha(0.10f);
      t->flex = 1;
      Color fg = on ? th.accent_fg : th.text, dim = on ? th.accent_fg.with_alpha(0.75f) : th.text_dim;
      if (!avail) fg = dim = th.text_dim.with_alpha(0.5f);
      t->add(std::make_unique<IconW>(ic, 20, fg));
      t->add(std::make_unique<Label>(name, TextStyle{12, 600}, fg));
      t->add(std::make_unique<Label>(state, TextStyle{11, 500}, dim));
      if (avail) t->on_click = std::move(fn);
      row->adopt(std::move(t));
    };
    make_tile(sh.sys.net_kind() == NetKind::Wired ? Icon::Ethernet : sh.sys.wifi_enabled() ? Icon::WifiOn : Icon::WifiOff, "Network",
              !sh.sys.has_network_manager() ? "unavailable" : sh.sys.net_kind() == NetKind::None || sh.sys.net_kind() == NetKind::Unknown
                    ? (sh.sys.wifi_enabled() ? "disconnected" : "Wi-Fi off")
                    : (sh.sys.net_name().empty() ? "connected" : sh.sys.net_name().substr(0, 14)),
              sh.sys.net_kind() == NetKind::Wifi || sh.sys.net_kind() == NetKind::Wired, sh.sys.has_network_manager(),
              [&sh] { sh.sys.set_wifi_enabled(!sh.sys.wifi_enabled()); });
    make_tile(sh.dnd ? Icon::BellOff : Icon::Bell, "Do not disturb", sh.dnd ? "on" : "off", sh.dnd, true, [&sh] { sh.set_dnd(!sh.dnd); });
    make_tile(Icon::Power, "Power", sh.sys.has_profiles() ? sh.sys.profile() : "unavailable", sh.sys.has_profiles() && sh.sys.profile() != "balanced",
              sh.sys.has_profiles(), [&sh] { sh.sys.cycle_profile(); });
    R.adopt(std::move(row));
  }

  // ---- sliders ---------------------------------------------------------------------------------------------------
  {
    Box* c = card(R, th, false, 10);
    auto slider_row = [&](Icon ic, float value, bool avail, std::function<void(float, bool)> fn, std::function<void()> icon_click, const char* tag) {
      auto row = std::make_unique<Box>(true, 10);
      auto ib = std::make_unique<Button>(true, 0);
      ib->set_pad(4, 4);
      ib->radius = 8;
      ib->hover_bg = th.text.with_alpha(0.10f);
      ib->add(std::make_unique<IconW>(ic, 19, avail ? th.text : th.text_dim));
      ib->on_click = std::move(icon_click);
      row->adopt(std::move(ib));
      auto sl = std::make_unique<Slider>();
      sl->track = th.text.with_alpha(0.14f);
      sl->fill = avail ? th.accent : th.text_dim.with_alpha(0.4f);
      sl->knob = th.dark ? Color{1, 1, 1, 1} : th.surface;
      sl->value = std::clamp(value, 0.f, 1.f);
      sl->flex = 1;
      sl->on_change = avail ? std::move(fn) : std::function<void(float, bool)>{};
      Slider* slp = sl.get();
      row->adopt(std::move(sl));
      auto pct = std::make_unique<Label>(avail ? std::to_string(int(value * 100 + 0.5f)) + "%" : "n/a", TextStyle{12, 600, true}, th.text_dim);
      pct->max_w = 40;
      Label* pl = pct.get();
      pl->center = true;
      row->adopt(std::move(pct));
      (void)tag;
      c->adopt(std::move(row));
      return std::make_pair(slp, pl);
    };
    auto [vs, vl] = slider_row(sh.audio.muted() ? Icon::VolumeMute : Icon::VolumeHigh, sh.audio.volume(), sh.audio.available(),
                               [&sh](float v, bool) { sh.audio.set_volume(v); }, [&sh] { sh.audio.toggle_mute(); }, "vol");
    auto [bs, bl] = slider_row(Icon::Brightness, sh.sys.brightness(), sh.sys.has_brightness(),
                               [&sh](float v, bool) { sh.sys.set_brightness(v); }, [] {}, "bri");
    conns_.add(sh.audio.changed, [vs, vl, &sh] {
      vs->set_value(sh.audio.volume());
      vl->set_text(std::to_string(int(sh.audio.volume() * 100 + 0.5f)) + "%");
    });
    conns_.add(sh.sys.brightness_changed, [bs, bl, &sh] {
      bs->set_value(sh.sys.brightness());
      bl->set_text(std::to_string(int(sh.sys.brightness() * 100 + 0.5f)) + "%");
    });
  }

  // ---- appearance ------------------------------------------------------------------------------------------------
  {
    Box* c = card(R, th, false, 8);
    auto chips = [&](const char* title, Icon ic, const std::vector<std::pair<std::string, std::string>>& items, const std::string& current,
                     std::function<void(const std::string&)> apply) {
      auto head = std::make_unique<Box>(true, 6);
      head->add(std::make_unique<IconW>(ic, 14, th.text_dim));
      head->add(std::make_unique<Label>(title, TextStyle{11, 600}, th.text_dim));
      c->adopt(std::move(head));
      auto row = std::make_unique<Box>(true, 6);
      for (auto& [id, label] : items) {
        auto b = std::make_unique<Button>(true, 0);
        b->set_pad(10, 5);
        b->radius = th.radius_small;
        b->bg = id == current ? th.accent : th.surface_hi;
        b->hover_bg = (id == current ? th.accent_fg : th.text).with_alpha(0.10f);
        b->add(std::make_unique<Label>(label, TextStyle{12, 600}, id == current ? th.accent_fg : th.text));
        std::string idc = id;
        b->on_click = [apply, idc] { apply(idc); };
        row->adopt(std::move(b));
      }
      c->adopt(std::move(row));
    };
    std::vector<std::pair<std::string, std::string>> themes, layouts;
    for (auto& n : sh.paths.list_names("themes", ".toml")) themes.emplace_back(n, n);
    for (auto& n : sh.paths.list_names("layouts", ".toml")) layouts.emplace_back(n, n);
    if (!themes.empty()) chips("THEME", Icon::Palette, themes, sh.cfg.theme, [&sh](const std::string& n) { sh.set_theme(n); });
    if (!layouts.empty()) chips("LAYOUT", Icon::Layout, layouts, sh.cfg.layout, [&sh](const std::string& n) { sh.set_layout(n); });
    auto wp = std::make_unique<Button>(true, 8);
    wp->set_pad(10, 6);
    wp->radius = th.radius_small;
    wp->bg = th.surface_hi;
    wp->hover_bg = th.text.with_alpha(0.08f);
    wp->add(std::make_unique<IconW>(Icon::Image, 15, th.text));
    wp->add(std::make_unique<Label>("Next wallpaper", TextStyle{12, 600}, th.text));
    wp->on_click = [&sh] { sh.next_wallpaper(); };
    c->adopt(std::move(wp));
  }

  // ---- notifications ---------------------------------------------------------------------------------------------
  {
    Box* c = card(R, th, false, 6);
    auto head = std::make_unique<Box>(true, 6);
    head->add(std::make_unique<IconW>(Icon::Bell, 14, th.text_dim));
    auto t = std::make_unique<Label>("NOTIFICATIONS", TextStyle{11, 600}, th.text_dim);
    t->flex = 1;
    head->adopt(std::move(t));
    if (!sh.notifd.history().empty()) {
      auto clr = std::make_unique<Button>(true, 0);
      clr->set_pad(8, 2);
      clr->radius = 6;
      clr->hover_bg = th.text.with_alpha(0.10f);
      clr->add(std::make_unique<Label>("Clear", TextStyle{11, 600}, th.accent));
      clr->on_click = [&sh, this] {
        sh.notifd.clear_history();
        sh.notifd.closed.emit();
        sh.loop.defer([this] { close(); });
      };
      head->adopt(std::move(clr));
    }
    c->adopt(std::move(head));
    sh.notifd.mark_read();
    sh.notifd.closed.emit();  // refreshes the bell's unread dot
    int shown = 0;
    for (auto& n : sh.notifd.history()) {
      if (shown++ >= 3) break;
      auto r = std::make_unique<Box>(false, 1);
      r->cross_start = true;
      r->set_pad(2, 3);
      auto top = std::make_unique<Box>(true, 8);
      top->add(std::make_unique<Label>(n.summary, TextStyle{12, 600}, n.urgency == 2 ? th.danger : th.text))->max_w = 250;
      top->add(std::make_unique<Label>(n.app, TextStyle{11, 500}, th.text_dim))->max_w = 80;
      r->adopt(std::move(top));
      if (!n.body.empty()) r->add(std::make_unique<Label>(n.body, TextStyle{11, 500}, th.text_dim))->max_w = 320;
      c->adopt(std::move(r));
    }
    if (shown == 0) c->add(std::make_unique<Label>("All quiet.", TextStyle{12, 500}, th.text_dim));
  }

  // ---- power row -------------------------------------------------------------------------------------------------
  {
    auto row = std::make_unique<Box>(true, 8);
    row->stretch = true;
    struct P { Icon ic; const char* act; };
    for (P p : {P{Icon::Lock, "lock"}, P{Icon::Suspend, "suspend"}, P{Icon::Logout, "logout"}, P{Icon::Restart, "reboot"}, P{Icon::Power, "poweroff"}}) {
      auto b = std::make_unique<Button>(true, 0);
      b->flex = 1;
      b->center_main = true;
      b->set_pad(8, 9);
      b->radius = th.radius - 2;
      b->bg = th.surface;
      bool danger = std::string(p.act) == "poweroff";
      b->hover_bg = (danger ? th.danger : th.text).with_alpha(0.18f);
      auto ic = std::make_unique<IconW>(p.ic, 18, danger ? th.danger : th.text);
      b->add(std::move(ic));
      std::string act = p.act;
      b->on_click = [&sh, act, this] {
        sh.loop.defer([this] { close(); });
        sh.power_action(act);
      };
      row->adopt(std::move(b));
    }
    R.adopt(std::move(row));
  }

  surf_ = std::make_unique<Surface>(sh.dpy, &sh.theme);
  surf_->set_root(std::move(root));
  PopupPlacement pp = popup_placement(sh.layout);
  SurfaceSpec s;
  s.ns = "pokeshell-panel";
  s.layer = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
  s.anchor = pp.anchor;
  for (int i = 0; i < 4; ++i) s.margin[i] = pp.margin[i];
  s.w = 380;
  s.fit_h = true;
  s.keyboard = ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND;
  s.output = out;
  surf_->on_key = [this](const KeyEvent& e) {
    if (e.sym == XKB_KEY_Escape) {
      sh_.loop.defer([this] { close(); });
      return true;
    }
    return false;
  };
  surf_->on_mapped = [this] {
    if (sh_.cfg.blur) surf_->set_blur_rounded({0, 0, float(surf_->lw()), float(surf_->lh())}, sh_.theme.radius + 4);
  };
  surf_->create(s);
}

}  // namespace ps
