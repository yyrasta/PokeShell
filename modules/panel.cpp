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

// A translucent card inside the panel.
Box* card(Box& parent, const Shell& sh, bool horizontal, float spacing) {
  const Theme& th = sh.theme;
  auto b = std::make_unique<Box>(horizontal, spacing);
  b->set_pad(sh.ds.sp3, sh.ds.sp3);
  b->bg = th.surface.with_alpha(0.62f);
  b->border = th.border;
  b->radius = sh.ds.r_md;
  b->stretch = true;
  return parent.add(std::move(b));
}

std::string battery_state(const Battery& b) {
  if (b.charging()) return "charging";
  if (b.plugged()) return "on AC";
  if (b.minutes_left() > 0) return std::to_string(b.minutes_left() / 60) + "h " + std::to_string(b.minutes_left() % 60) + "m left";
  return "on battery";
}

}  // namespace

void ControlCenter::open() {
  if (surf_ && !closing_) return;
  if (surf_) destroy();
  page_ = Page::Main;
  sh_.dismiss_overlays_except(kind_ == Kind::Control ? Shell::OverlayKind::Panel : Shell::OverlayKind::Notifications);
  build();
}

void ControlCenter::open_page(Page p) {
  if (kind_ != Kind::Control) return;
  if (!surf_ || closing_) {
    if (surf_) destroy();
    sh_.dismiss_overlays_except(Shell::OverlayKind::Panel);
    page_ = p;
    pw_ssid_.clear();
    pw_text_.clear();
    build();
  } else {
    page_ = p;
    pw_ssid_.clear();
    pw_text_.clear();
    rebuild();
  }
}

// Esc backs out of the innermost state first: password prompt -> selector page -> (then the overlay itself closes).
bool ControlCenter::escape() {
  if (!pw_ssid_.empty()) {
    pw_ssid_.clear();
    pw_text_.clear();
    sh_.loop.defer([this] { rebuild(); });
    return true;
  }
  if (page_ != Page::Main) {
    page_ = Page::Main;
    sh_.loop.defer([this] { rebuild(); });
    return true;
  }
  return false;
}

// Wi-Fi / Bluetooth backend (D-Bus connection, scans, pairing agent) exists only while a selector page is on screen.
void ControlCenter::hold_net(bool on) {
  if (on == net_held_) return;
  net_held_ = on;
  if (on) sh_.netbt.acquire();
  else sh_.netbt.release();
}

void ControlCenter::queue_rebuild() {
  if (rebuild_queued_) return;
  rebuild_queued_ = true;
  sh_.loop.defer([this] {
    rebuild_queued_ = false;
    rebuild();
  });
}

void ControlCenter::destroy() {
  if (surf_) sh_.unfade(surf_.get());
  conns_.clear();
  hold_net(false);
  page_ = Page::Main;
  pw_ssid_.clear();
  pw_text_.clear();
  if (mpris_held_) sh_.mpris.need(false), mpris_held_ = false;
  surf_.reset();
  catcher_.reset();
  closing_ = false;
  sh_.backdrop_sync();
}

void ControlCenter::close() {
  if (!surf_ || closing_) return;
  closing_ = true;
  catcher_.reset();
  sh_.backdrop_sync();
  sh_.fade(surf_.get(), false, [this] { sh_.loop.defer([this] { destroy(); }); });
}

std::unique_ptr<Box> ControlCenter::build_root() {
  const Theme& th = sh_.theme;
  Shell& sh = sh_;
  const Tokens& ds = sh.ds;
  sh.sys.read_bluetooth();  // cheap, no bluetoothd activation; keeps the card honest if BlueZ started after us

  auto outer = std::make_unique<Box>(false, 0);
  outer->set_pad(ds.shadow_pad);
  auto root = std::make_unique<Box>(false, ds.sp3);
  root->set_pad(ds.sp4, ds.sp4);
  root->glass = true;
  root->bg = th.bg;
  root->radius = ds.r_lg;
  root->border_alpha = ds.border_alpha;
  root->shadow_spread = ds.shadows ? ds.shadow_spread : 0;
  root->shadow_alpha = ds.shadow_alpha;
  root->stretch = true;
  root->min_w = ds.panel_w;
  Box& R = *root;

  if (kind_ == Kind::Notifications) {
    build_notif_page(R);
    outer->adopt(std::move(root));
    return outer;
  }
  if (page_ != Page::Main) {
    hold_net(true);
    if (page_ == Page::Wifi) build_wifi_page(R);
    else build_bt_page(R);
    outer->adopt(std::move(root));
    return outer;
  }
  hold_net(false);

  // ---- header ----------------------------------------------------------------------------------------------------
  {
    auto h = std::make_unique<Box>(true, ds.sp3);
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
    col->add(std::make_unique<Label>(greet, ds.title, th.text));
    char ld[16];
    std::snprintf(ld, sizeof ld, "%.1f", SysInfo::load1());
    col->add(std::make_unique<Label>("up " + SysInfo::uptime_text() + "  ·  RAM " + std::to_string(SysInfo::mem_percent()) + "%  ·  load " + ld, ds.caption, th.text_dim));
    h->adopt(std::move(col));
    auto gear = std::make_unique<Button>(true, 0);
    gear->set_pad(ds.sp2, ds.sp2);
    gear->radius = ds.r_sm;
    gear->hover_bg = th.text.with_alpha(ds.hover_alpha);
    gear->add(std::make_unique<IconW>(Icon::Sliders, ds.ic_lg, th.text_dim));
    gear->on_click = [this, &sh] {
      sh.loop.defer([this, &sh] {
        close();
        sh.toggle_settings();
      });
    };
    h->adopt(std::move(gear));
    R.adopt(std::move(h));
  }

  // ---- connectivity cards: Wi-Fi + Bluetooth -----------------------------------------------------------------------
  {
    auto row = std::make_unique<Box>(true, ds.sp2);
    row->stretch = true;
    auto conn_card = [&](Icon ic, const std::string& title, const std::string& sub, bool on, bool avail, std::function<void()> fn) {
      auto b = std::make_unique<Button>(true, ds.sp3);
      b->set_pad(ds.sp3, ds.sp3);
      b->radius = ds.r_md;
      b->flex = 1;
      b->min_h = ds.card_h;
      b->bg = th.surface.with_alpha(0.62f);
      b->border = th.border;
      b->hover_bg = th.text.with_alpha(ds.hover_alpha);
      struct Disc : Widget {
        Icon ic;
        Color bg, fg;
        float d = 36;
        Size measure(Painter&) override { return {d, d}; }
        void draw_self(Painter& p) override {
          p.fill_rrect(rect, d / 2, bg);
          p.icon(ic, Rect{rect.x + d * 0.25f, rect.y + d * 0.25f, d * 0.5f, d * 0.5f}, fg);
        }
      };
      auto d = std::make_unique<Disc>();
      d->ic = ic;
      d->bg = on && avail ? th.accent : th.surface_hi;
      d->fg = on && avail ? th.accent_fg : (avail ? th.text : th.text_dim.with_alpha(0.6f));
      b->adopt(std::move(d));
      auto col = std::make_unique<Box>(false, 1);
      col->cross_start = true;
      col->flex = 1;
      col->add(std::make_unique<Label>(title, ds.body_b, avail ? th.text : th.text_dim))->max_w = ds.panel_w / 2 - 90;
      col->add(std::make_unique<Label>(sub, ds.caption, th.text_dim))->max_w = ds.panel_w / 2 - 90;
      b->adopt(std::move(col));
      if (avail) b->on_click = std::move(fn);
      row->adopt(std::move(b));
    };
    std::string wsub = !sh.sys.has_network_manager() ? "unavailable"
                       : !sh.sys.wifi_enabled()      ? "off"
                       : (sh.sys.net_kind() == NetKind::Wifi && !sh.sys.net_name().empty()) ? sh.sys.net_name()
                       : sh.sys.net_kind() == NetKind::Wired ? "wired" : "not connected";
    bool wifi_on = sh.sys.wifi_enabled();
    conn_card(sh.sys.net_kind() == NetKind::Wired ? Icon::Ethernet : wifi_on ? Icon::WifiOn : Icon::WifiOff, "Wi-Fi", wsub, wifi_on,
              sh.sys.has_network_manager(), [&sh, this] {
                sh.loop.defer([this] { open_page(Page::Wifi); });
              });
    std::string bsub = !sh.sys.has_bluetooth() ? "unavailable" : !sh.sys.bluetooth_enabled() ? "off"
                       : sh.sys.bluetooth_connected() > 0 ? sh.sys.bluetooth_device() : "on";
    conn_card(sh.sys.bluetooth_enabled() ? Icon::Bluetooth : Icon::BluetoothOff, "Bluetooth", bsub, sh.sys.bluetooth_enabled(), sh.sys.has_bluetooth(),
              [&sh, this] {
                sh.loop.defer([this] { open_page(Page::Bluetooth); });
              });
    R.adopt(std::move(row));
  }

  // ---- quick toggles + battery -------------------------------------------------------------------------------------
  {
    auto row = std::make_unique<Box>(true, ds.sp2);
    row->stretch = true;
    auto tile = [&](Icon ic, const std::string& name, const std::string& state, bool on, bool avail, std::function<void()> fn) {
      auto t = std::make_unique<Button>(false, 2);
      t->set_pad(ds.sp3, ds.sp3 - 2);
      t->radius = ds.r_md;
      t->bg = on ? th.accent : th.surface.with_alpha(0.62f);
      if (!on) t->border = th.border;
      t->hover_bg = (on ? th.accent_fg : th.text).with_alpha(0.10f);
      t->flex = 1;
      t->cross_start = true;
      Color fg = on ? th.accent_fg : th.text, dim = on ? th.accent_fg.with_alpha(0.75f) : th.text_dim;
      if (!avail) fg = dim = th.text_dim.with_alpha(0.5f);
      t->add(std::make_unique<IconW>(ic, ds.ic_lg, fg));
      t->add(std::make_unique<Label>(name, ds.label, fg))->max_w = 100;
      t->add(std::make_unique<Label>(state, ds.caption, dim))->max_w = 100;
      if (avail) t->on_click = std::move(fn);
      row->adopt(std::move(t));
    };
    tile(sh.dnd ? Icon::BellOff : Icon::Bell, "Do not disturb", sh.dnd ? "on" : "off", sh.dnd, true, [&sh, this] {
      sh.set_dnd(!sh.dnd);
      sh.loop.defer([this] { rebuild(); });
    });
    tile(Icon::Power, "Power mode", sh.sys.has_profiles() ? sh.sys.profile() : "unavailable", sh.sys.has_profiles() && sh.sys.profile() != "balanced",
         sh.sys.has_profiles(), [&sh, this] {
           sh.sys.cycle_profile();
           sh.loop.defer([this] { rebuild(); });
         });
    if (sh.battery.present())
      tile(sh.battery.charging() ? Icon::BatteryCharging : Icon::Battery, std::to_string(sh.battery.percent()) + "%", battery_state(sh.battery),
           sh.battery.charging(), true, [] {});
    R.adopt(std::move(row));
  }

  // ---- now playing (only while an MPRIS player exists) --------------------------------------------------------------
  if (sh.mpris.active()) {
    Box* c = card(R, sh, true, ds.sp3);
    c->stretch = false;
    auto col = std::make_unique<Box>(false, 1);
    col->cross_start = true;
    col->flex = 1;
    col->add(std::make_unique<Label>("NOW PLAYING", ds.caption, th.text_dim));
    col->add(std::make_unique<Label>(sh.mpris.title().empty() ? sh.mpris.player_name() : sh.mpris.title(), ds.body_b, th.text))->max_w = ds.panel_w - 190;
    col->add(std::make_unique<Label>(sh.mpris.artist(), ds.caption, th.text_dim))->max_w = ds.panel_w - 190;
    c->adopt(std::move(col));
    auto btn = [&](Icon ic, void (Mpris::*fn)(), bool accent) {
      auto b = std::make_unique<Button>(true, 0);
      b->set_pad(7, 7);
      b->radius = 100;
      b->hover_bg = th.text.with_alpha(0.12f);
      if (accent) b->bg = th.accent;
      b->add(std::make_unique<IconW>(ic, ds.ic_md, accent ? th.accent_fg : th.text));
      b->on_click = [&sh, fn] { (sh.mpris.*fn)(); };
      c->adopt(std::move(b));
    };
    btn(Icon::Prev, &Mpris::previous, false);
    btn(sh.mpris.playing() ? Icon::Pause : Icon::Play, &Mpris::play_pause, true);
    btn(Icon::Next, &Mpris::next, false);
    conns_.add(sh.mpris.changed, [this] { sh_.loop.defer([this] { rebuild(); }); });
  }

  // ---- sliders ---------------------------------------------------------------------------------------------------
  {
    Box* c = card(R, sh, false, ds.sp3);
    auto slider_row = [&](Icon ic, float value, bool avail, std::function<void(float, bool)> fn, std::function<void()> icon_click) {
      auto row = std::make_unique<Box>(true, ds.sp3);
      auto ib = std::make_unique<Button>(true, 0);
      ib->set_pad(4, 4);
      ib->radius = ds.r_xs;
      ib->hover_bg = th.text.with_alpha(ds.hover_alpha);
      ib->add(std::make_unique<IconW>(ic, ds.ic_lg, avail ? th.text : th.text_dim));
      ib->on_click = std::move(icon_click);
      row->adopt(std::move(ib));
      auto sl = std::make_unique<Slider>();
      sl->track = th.text.with_alpha(0.14f);
      sl->fill = avail ? th.accent : th.text_dim.with_alpha(0.4f);
      sl->knob = th.dark ? Color{1, 1, 1, 1} : th.surface;
      sl->height = ds.slider_h;
      sl->knob_r = ds.knob_r;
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
      c->adopt(std::move(row));
      return std::make_pair(slp, pl);
    };
    auto [vs, vl] = slider_row(sh.audio.muted() ? Icon::VolumeMute : Icon::VolumeHigh, sh.audio.volume(), sh.audio.available(),
                               [&sh](float v, bool) { sh.audio.set_volume(v); }, [&sh] { sh.audio.toggle_mute(); });
    auto [bs, bl] = slider_row(Icon::Brightness, sh.sys.brightness(), sh.sys.has_brightness(), [&sh](float v, bool) { sh.sys.set_brightness(v); }, [] {});
    conns_.add(sh.audio.changed, [vs, vl, &sh] {
      vs->set_value(sh.audio.volume());
      vl->set_text(std::to_string(int(sh.audio.volume() * 100 + 0.5f)) + "%");
    });
    conns_.add(sh.sys.brightness_changed, [bs, bl, &sh] {
      bs->set_value(sh.sys.brightness());
      bl->set_text(std::to_string(int(sh.sys.brightness() * 100 + 0.5f)) + "%");
    });
  }

  // ---- notifications ---------------------------------------------------------------------------------------------
  {
    Box* c = card(R, sh, false, ds.sp1 + 2);
    auto head = std::make_unique<Box>(true, ds.sp2);
    head->add(std::make_unique<IconW>(Icon::Bell, ds.ic_sm, th.text_dim));
    auto t = std::make_unique<Label>("NOTIFICATIONS", ds.caption, th.text_dim);
    t->flex = 1;
    head->adopt(std::move(t));
    if (!sh.notifd.history().empty()) {
      auto clr = std::make_unique<Button>(true, 0);
      clr->set_pad(8, 2);
      clr->radius = ds.r_xs;
      clr->hover_bg = th.text.with_alpha(ds.hover_alpha);
      clr->add(std::make_unique<Label>("Clear", ds.caption, th.accent));
      clr->on_click = [&sh, this] {
        sh.notifd.clear_history();
        sh.notifd.closed.emit();
        sh.loop.defer([this] { rebuild(); });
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
      auto top = std::make_unique<Box>(true, ds.sp2);
      top->add(std::make_unique<Label>(n.summary, ds.label, n.urgency == 2 ? th.danger : th.text))->max_w = ds.panel_w - 150;
      top->add(std::make_unique<Label>(n.app, ds.caption, th.text_dim))->max_w = 80;
      r->adopt(std::move(top));
      if (!n.body.empty()) r->add(std::make_unique<Label>(n.body, ds.caption, th.text_dim))->max_w = ds.panel_w - 70;
      c->adopt(std::move(r));
    }
    if (shown == 0) c->add(std::make_unique<Label>("All quiet.", ds.body, th.text_dim));
  }

  // ---- wallpaper / settings ----------------------------------------------------------------------------------------
  {
    auto row = std::make_unique<Box>(true, ds.sp2);
    row->stretch = true;
    auto btn = [&](Icon ic, const char* text, std::function<void()> fn) {
      auto b = std::make_unique<Button>(true, ds.sp2);
      b->flex = 1;
      b->center_main = true;
      b->set_pad(ds.sp3, ds.sp2 + 1);
      b->radius = ds.r_md;
      b->bg = th.surface.with_alpha(0.62f);
      b->border = th.border;
      b->hover_bg = th.text.with_alpha(ds.hover_alpha);
      b->add(std::make_unique<IconW>(ic, ds.ic_md, th.text));
      b->add(std::make_unique<Label>(text, ds.label, th.text));
      b->on_click = std::move(fn);
      row->adopt(std::move(b));
    };
    btn(Icon::Image, "Next wallpaper", [&sh] { sh.next_wallpaper(); });
    btn(Icon::Sliders, "Settings", [this, &sh] {
      sh.loop.defer([this, &sh] {
        close();
        sh.toggle_settings();
      });
    });
    R.adopt(std::move(row));
  }

  // ---- power row -------------------------------------------------------------------------------------------------
  {
    auto row = std::make_unique<Box>(true, ds.sp2);
    row->stretch = true;
    struct P { Icon ic; const char* act; };
    for (P p : {P{Icon::Lock, "lock"}, P{Icon::Suspend, "suspend"}, P{Icon::Logout, "logout"}, P{Icon::Restart, "reboot"}, P{Icon::Power, "poweroff"}}) {
      auto b = std::make_unique<Button>(true, 0);
      b->flex = 1;
      b->center_main = true;
      b->set_pad(ds.sp2, ds.sp3 - 2);
      b->radius = ds.r_md;
      b->bg = th.surface.with_alpha(0.62f);
      b->border = th.border;
      bool danger = std::string(p.act) == "poweroff";
      b->hover_bg = (danger ? th.danger : th.text).with_alpha(0.18f);
      b->add(std::make_unique<IconW>(p.ic, ds.ic_lg - 2, danger ? th.danger : th.text));
      std::string act = p.act;
      b->on_click = [&sh, act, this] {
        sh.loop.defer([this] { close(); });
        sh.power_action(act);
      };
      row->adopt(std::move(b));
    }
    R.adopt(std::move(row));
  }

  outer->adopt(std::move(root));
  return outer;
}

void ControlCenter::build() {
  Shell& sh = sh_;
  if (kind_ == Kind::Control && !mpris_held_) sh.mpris.need(true), mpris_held_ = true;
  const Tokens& ds = sh.ds;
  Output* out = sh.dpy.outputs.empty() ? nullptr : sh.dpy.outputs.front().get();
  catcher_ = std::make_unique<Surface>(sh.dpy, &sh.theme);
  SurfaceSpec cs;
  cs.ns = kind_ == Kind::Control ? "pokeshell-panel-catcher" : "pokeshell-notif-catcher";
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

  surf_ = std::make_unique<Surface>(sh.dpy, &sh.theme);
  surf_->set_root(build_root());
  PopupPlacement pp = popup_placement(sh.layout);
  SurfaceSpec s;
  s.ns = kind_ == Kind::Control ? "pokeshell-panel" : "pokeshell-notifcenter";
  s.layer = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
  s.anchor = pp.anchor;
  const int pad = int(ds.shadow_pad);
  for (int i = 0; i < 4; ++i) s.margin[i] = std::max(0, pp.margin[i] - pad);
  s.w = int(ds.panel_w + 2 * ds.shadow_pad);
  s.fit_h = true;
  s.keyboard = ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND;
  s.output = out;
  surf_->on_key = [this](const KeyEvent& e) {
    if (e.sym == XKB_KEY_Escape) {
      if (!escape()) sh_.loop.defer([this] { close(); });
      return true;
    }
    return false;
  };
  surf_->on_mapped = [this] {
    if (!surf_) return;
    update_blur();
    sh_.fade(surf_.get(), true);
  };
  surf_->set_fx(0, 10);
  surf_->create(s);
}

void ControlCenter::update_blur() {
  if (!surf_ || !sh_.cfg.blur) return;
  const float p = sh_.ds.shadow_pad;
  surf_->set_blur_rounded({p, p, float(surf_->lw()) - 2 * p, float(surf_->lh()) - 2 * p}, sh_.ds.r_lg);
}

// Rebuild the widget tree in place after a toggle (state labels / colours changed); the surface stays mapped.
void ControlCenter::rebuild() {
  if (!surf_ || closing_) return;
  conns_.clear();
  surf_->set_root(build_root());
  surf_->request_layout();
  update_blur();
}

}  // namespace ps
