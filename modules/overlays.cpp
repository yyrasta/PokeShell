// SPDX-License-Identifier: MIT
#include "modules/overlays.hpp"

#include <algorithm>

#include "modules/panel.hpp"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

namespace ps {

// ---- OSD ----------------------------------------------------------------------------------------------------------
struct Osd::Bar : Widget {
  float value = 0;
  Color track, fill;
  Size measure(Painter&) override { return {150, 8}; }
  void draw_self(Painter& p) override {
    float cy = rect.y + rect.h / 2;
    p.fill_rrect({rect.x, cy - 4, rect.w, 8}, 4, track);
    p.fill_rrect({rect.x, cy - 4, std::max(8.f, rect.w * std::clamp(value, 0.f, 1.f)), 8}, 4, fill);
  }
};

void Osd::show(const std::string& kind, float value, bool muted) {
  const Theme& th = sh_.theme;
  Icon ic = kind == "brightness" ? Icon::Brightness : muted ? Icon::VolumeMute : value < 0.4f ? Icon::VolumeLow : Icon::VolumeHigh;
  if (!surf_) {
    auto root = std::make_unique<Box>(true, 12);
    root->set_pad(16, 12);
    root->bg = th.bg.with_alpha(std::max(th.bg.a, 0.95f));
    root->border = th.border;
    root->radius = 22;
    icon_ = root->add(std::make_unique<IconW>(ic, 22, th.text));
    auto bar = std::make_unique<Bar>();
    bar->track = th.text.with_alpha(0.16f);
    bar->fill = th.accent;
    bar_ = root->add(std::move(bar));
    pct_ = root->add(std::make_unique<Label>("", TextStyle{13, 600, true}, th.text));
    pct_->max_w = 40;
    surf_ = std::make_unique<Surface>(sh_.dpy, &sh_.theme);
    surf_->set_root(std::move(root));
    SurfaceSpec s;
    s.exclusive = -1;  // margins are measured from the output edge; bars reserve space via struts, not zones
    s.ns = "pokeshell-osd";
    s.layer = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
    s.anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
    s.margin[2] = 72;
    s.fit_w = s.fit_h = true;
    s.output = sh_.dpy.outputs.empty() ? nullptr : sh_.dpy.outputs.front().get();
    surf_->on_mapped = [this] {
      surf_->set_input_none();
      if (sh_.cfg.blur) surf_->set_blur_rounded({0, 0, float(surf_->lw()), float(surf_->lh())}, 22);
    };
    surf_->create(s);
  }
  icon_->set(ic);
  icon_->set_color(muted ? th.text_dim : th.text);
  bar_->value = muted ? 0 : value;
  bar_->invalidate();
  pct_->set_text(muted ? "mute" : std::to_string(int(value * 100 + 0.5f)) + "%");
  if (timer_) sh_.loop.cancel_timer(timer_);
  timer_ = sh_.loop.add_timer(uint64_t(sh_.cfg.osd_timeout_ms), 0, [this] {
    timer_ = 0;
    hide();
  }, 50);
}

void Osd::hide() {
  if (timer_) sh_.loop.cancel_timer(timer_);
  timer_ = 0;
  icon_ = nullptr;
  pct_ = nullptr;
  bar_ = nullptr;
  surf_.reset();
}

// ---- toasts -------------------------------------------------------------------------------------------------------
Toasts::Toasts(Shell& sh) : sh_(sh) {
  conns_.add(sh.notifd.added, [this] { on_added(); });
  conns_.add(sh.notifd.closed, [this] { remove(sh_.notifd.last_closed_id()); });
}
Toasts::~Toasts() {
  for (auto& it : items_)
    if (it.timer) sh_.loop.cancel_timer(it.timer);
}

void Toasts::on_added() {
  const Notification& n = sh_.notifd.last_added();
  if (sh_.dnd && n.urgency < 2) return;
  if ((sh_.panel() && sh_.panel()->is_open()) || (sh_.notif_center() && sh_.notif_center()->is_open())) return;  // the history list is on screen already
  auto it = std::find_if(items_.begin(), items_.end(), [&](auto& i) { return i.id == n.id; });
  if (it != items_.end()) {
    if (it->timer) sh_.loop.cancel_timer(it->timer);
    items_.erase(it);
  }
  Item item{n.id, 0};
  int ms = n.expire_ms < 0 ? sh_.cfg.toast_timeout_ms : n.expire_ms;
  if (n.urgency == 2 && n.expire_ms < 0) ms = 0;  // critical stays until dismissed
  if (ms > 0) {
    uint32_t id = n.id;
    item.timer = sh_.loop.add_timer(uint64_t(ms), 0, [this, id] {
      for (auto& i : items_)
        if (i.id == id) i.timer = 0;
      sh_.notifd.close(id, 1);  // 1 = expired
    }, 100);
  }
  items_.insert(items_.begin(), item);
  if (items_.size() > 4) {
    if (items_.back().timer) sh_.loop.cancel_timer(items_.back().timer);
    items_.pop_back();
  }
  rebuild();
}

void Toasts::remove(uint32_t id) {
  auto it = std::find_if(items_.begin(), items_.end(), [&](auto& i) { return i.id == id; });
  if (it == items_.end()) return;
  if (it->timer) sh_.loop.cancel_timer(it->timer);
  items_.erase(it);
  rebuild();
}

void Toasts::rebuild() {
  if (items_.empty()) {
    sh_.loop.defer([this] {
      if (items_.empty()) surf_.reset();
    });
    return;
  }
  const Theme& th = sh_.theme;
  auto root = std::make_unique<Box>(false, 8);
  root->stretch = true;
  for (auto& item : items_) {
    const Notification* np = nullptr;
    for (auto& h : sh_.notifd.history())
      if (h.id == item.id) np = &h;
    if (!np) continue;
    const Notification n = *np;
    auto c = std::make_unique<Button>(true, 12);
    c->set_pad(14, 12);
    c->radius = th.radius;
    c->bg = th.bg.with_alpha(std::max(th.bg.a, 0.96f));
    c->border = n.urgency == 2 ? th.danger.with_alpha(0.8f) : th.border.with_alpha(std::min(1.f, th.border.a * 1.6f));
    c->hover_bg = th.text.with_alpha(0.04f);
    c->stretch = false;
    const AppEntry* app = sh_.apps.list().empty() ? nullptr : sh_.apps.find(n.desktop_entry.empty() ? n.app : n.desktop_entry);
    c->add(std::make_unique<AppIconW>(sh_, n.icon.empty() && app ? app->icon : n.icon, n.app.empty() ? n.summary : n.app, 34));
    auto col = std::make_unique<Box>(false, 2);
    col->flex = 1;
    col->cross_start = true;
    if (!n.app.empty()) col->add(std::make_unique<Label>(n.app, TextStyle{11, 600}, th.text_dim))->max_w = 250;
    col->add(std::make_unique<Label>(n.summary, TextStyle{13, 600}, th.text))->max_w = 270;
    if (!n.body.empty()) col->add(std::make_unique<Label>(n.body, TextStyle{12, 500}, th.text_dim))->max_w = 270;
    bool has_default = false;
    auto acts = std::make_unique<Box>(true, 6);
    acts->cross_start = true;
    for (auto& [key, label] : n.actions) {
      if (key == "default") {
        has_default = true;
        continue;
      }
      auto b = std::make_unique<Button>(true, 0);
      b->set_pad(10, 4);
      b->radius = th.radius_small;
      b->bg = th.accent.with_alpha(0.18f);
      b->hover_bg = th.accent.with_alpha(0.2f);
      b->add(std::make_unique<Label>(label, TextStyle{11, 600}, th.accent));
      uint32_t id = n.id;
      std::string k = key;
      b->on_click = [this, id, k] { sh_.loop.defer([this, id, k] { sh_.notifd.invoke(id, k); }); };
      acts->adopt(std::move(b));
    }
    if (!acts->kids.empty()) {
      auto sp = std::make_unique<Spacer>(2);
      col->adopt(std::move(sp));
      col->adopt(std::move(acts));
    }
    c->adopt(std::move(col));
    auto x = std::make_unique<Button>(true, 0);
    x->set_pad(3, 3);
    x->radius = 8;
    x->hover_bg = th.text.with_alpha(0.12f);
    x->add(std::make_unique<IconW>(Icon::Close, 13, th.text_dim));
    uint32_t id = n.id;
    x->on_click = [this, id] { sh_.loop.defer([this, id] { sh_.notifd.close(id, 2); }); };
    c->adopt(std::move(x));
    std::string dkey = "default";
    c->on_click = [this, id, has_default] {
      sh_.loop.defer([this, id, has_default] {
        if (has_default) sh_.notifd.invoke(id, "default");
        else sh_.notifd.close(id, 2);
      });
    };
    root->adopt(std::move(c));
  }
  if (!surf_) surf_ = std::make_unique<Surface>(sh_.dpy, &sh_.theme);
  bool existing = surf_->alive();
  surf_->set_root(std::move(root));
  if (!existing) {
    PopupPlacement pp = popup_placement(sh_.layout);
    SurfaceSpec s;
    s.exclusive = -1;  // margins are measured from the output edge; bars reserve space via struts, not zones
    s.ns = "pokeshell-toast";
    s.layer = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
    s.anchor = pp.anchor;
    for (int i = 0; i < 4; ++i) s.margin[i] = pp.margin[i];
    s.w = 380;
    s.fit_h = true;
    s.output = sh_.dpy.outputs.empty() ? nullptr : sh_.dpy.outputs.front().get();
    surf_->on_mapped = [this] {
      // only the cards take input: the gaps between them stay click-through
      std::vector<Rect> rs;
      if (surf_->root())
        for (auto& k : surf_->root()->kids) rs.push_back(k->rect);
      surf_->set_input_regions(rs);
    };
    surf_->create(s);
  } else {
    surf_->request_layout();
    surf_->damage_all();
  }
}

}  // namespace ps
