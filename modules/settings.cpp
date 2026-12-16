// SPDX-License-Identifier: MIT
#include "modules/settings.hpp"
#include "ui/vscroll.hpp"

#include <cairo.h>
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
                       {"Sizing", Icon::Settings},    {"Behavior", Icon::Check},  {"System", Icon::Power},
                       // niri pages: generated from services/niricfg.cpp's schema
                       {"Layout", Icon::Layout},      {"Input", Icon::Gamepad},   {"Windows", Icon::Doc},   {"Backups", Icon::Folder}, {"Displays", Icon::Image}};
// niri page index -> schema groups shown on it
const std::vector<const char*> kNiriGroups[] = {{"Layout", "Focus ring", "Border"}, {"Keyboard", "Touchpad", "Mouse"}, {"Windows", "Animations", "Misc"}};
constexpr int kNumPages = int(sizeof(kPages) / sizeof(kPages[0]));

struct Mod {
  const char* id;
  const char* label;
};
const Mod kModules[] = {{"workspaces", "Workspaces"}, {"window_title", "Window title"}, {"clock", "Clock"},       {"battery", "Battery"},
                        {"volume", "Volume"},         {"network", "Network"},           {"notif_bell", "Bell"}, {"datetime", "Date · time"}, {"ring_cpu", "CPU ring"}, {"ring_ram", "RAM ring"},   {"sprite", "Mascot"},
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
  float avail = 400;  // width a setting row's contents may use (pane width minus paddings); set once the sidebar is measured
};

// Greedy line packing: every child keeps its natural width and a new line starts when the next one would overflow
// `avail`. This is what keeps chip rows and colour swatches inside the pane at any text/panel scale.
std::unique_ptr<Widget> pack_rows(std::vector<std::unique_ptr<Widget>> items, float avail, float gap_x, float gap_y) {
  auto col = std::make_unique<Box>(false, gap_y);
  col->cross_start = true;
  std::unique_ptr<Box> row;
  float w = 0;
  size_t n = 0;
  for (auto& it : items) {
    const float iw = it->measure(null_painter()).w;
    if (!row || (n > 0 && w + gap_x + iw > avail)) {
      if (row) col->adopt(std::move(row));
      row = std::make_unique<Box>(true, gap_x);
      w = 0;
      n = 0;
    }
    w += (n ? gap_x : 0) + iw;
    ++n;
    row->adopt(std::move(it));
  }
  if (row) col->adopt(std::move(row));
  return col;
}

std::unique_ptr<Widget> setting_row(Ctx& c, const std::string& label, const std::string& desc, std::unique_ptr<Widget> ctrl) {
  const float gap = c.ds.sp3;
  const float cw = ctrl->measure(null_painter()).w;
  // The label column needs ~150 px to stay readable. If the control leaves less, stack: label on top, control below.
  const float room = c.avail - cw - gap;
  const bool stack = room < 150;
  auto row = std::make_unique<Box>(!stack, stack ? c.ds.sp2 : gap);
  if (stack) row->cross_start = true;
  else row->stretch = true;
  row->set_pad(c.ds.sp3, c.ds.sp2 + 1);
  row->bg = c.th.surface.with_alpha(0.5f);
  row->radius = c.ds.r_sm;
  auto col = std::make_unique<Box>(false, 1);
  col->cross_start = true;
  col->flex = stack ? 0 : 1;
  col->add(std::make_unique<Label>(label, c.ds.body_b, c.th.text));
  if (!desc.empty()) col->add(std::make_unique<Label>(desc, c.ds.caption, c.th.text_dim))->max_w = stack ? c.avail : std::min(300.f, room);
  row->adopt(std::move(col));
  row->adopt(std::move(ctrl));
  return row;
}

std::unique_ptr<Widget> chip_row(Ctx& c, const std::vector<std::pair<std::string, std::string>>& items, const std::string& current, int /*per_row*/,
                                 std::function<void(const std::string&)> apply) {
  std::vector<std::unique_ptr<Widget>> chips;
  for (auto& it : items) {
    const bool sel = it.first == current;
    auto b = std::make_unique<Button>(true, 0);
    b->set_pad(c.ds.sp3, c.ds.sp1 + 1);
    b->radius = c.ds.r_sm;
    b->bg = sel ? c.th.accent : c.th.surface_hi.with_alpha(0.8f);
    b->hover_bg = (sel ? c.th.accent_fg : c.th.text).with_alpha(0.12f);
    b->add(std::make_unique<Label>(it.second, c.ds.label, sel ? c.th.accent_fg : c.th.text));
    std::string id = it.first;
    b->on_click = [apply, id] { apply(id); };
    chips.push_back(std::move(b));
  }
  return pack_rows(std::move(chips), c.avail, c.ds.sp1, c.ds.sp1);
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
  auto wrap = std::make_unique<Box>(true, 0);  // keeps the switch its natural size when the row grows taller
  wrap->adopt(std::move(t));
  return wrap;
}

std::string fmt_num(double v) {
  char b[32];
  std::snprintf(b, sizeof b, "%g", std::round(v * 1000) / 1000);
  return b;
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
  sh_.dismiss_overlays_except(Shell::OverlayKind::Settings);
  const Tokens& ds = sh_.ds;
  surf_ = std::make_unique<Surface>(sh_.dpy, &sh_.theme);
  search_ = nullptr;
  surf_->set_root(build_root());
  SurfaceSpec s;
  s.exclusive = -1;  // margins are measured from the output edge; bars reserve space via struts, not zones
  s.ns = "pokeshell-settings";
  s.layer = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
  s.anchor = 0;
  s.w = int(ds.launcher_w * 0.92f + ds.shadow_pad * 2);
  s.fit_h = true;
  s.keyboard = ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND;
  s.output = sh_.dpy.outputs.empty() ? nullptr : sh_.dpy.outputs.front().get();
  surf_->on_key = [this](const KeyEvent& e) {
    if (e.sym == XKB_KEY_Escape) {
      if (!query_.empty()) {
        query_.clear();
        sh_.loop.defer([this] { refresh(); });
        return true;
      }
      sh_.loop.defer([this] { close(); });
      return true;
    }
    if (search_ && !e.ctrl && search_->key(e)) return true;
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

void Settings::change_output(const std::string& out, const std::string& field, const std::string& old_v, const std::string& new_v) {
  if (pend_.active) {
    niri_err_ = true;
    niri_msg_ = "Keep or revert the pending display change first";
    sh_.loop.defer([this] { refresh(); });
    return;
  }
  std::string err;
  if (!sh_.comp().set_output(out, field, new_v, err)) {
    niri_err_ = true;
    niri_msg_ = err;
    sh_.loop.defer([this] { refresh(); });
    return;
  }
  niri_msg_.clear();
  pend_ = {true, out, field, old_v, new_v, 15, 0};
  pend_.timer = sh_.loop.add_timer(1000, 1000, [this] {
    if (!pend_.active) return;
    if (--pend_.left <= 0) {
      sh_.loop.defer([this] { end_pending(false); });
      return;
    }
    refresh();
  });
  sh_.loop.defer([this] { refresh(); });
}

// keep: persist to pokeshell.kdl. Otherwise put the previous value back on the compositor.
void Settings::end_pending(bool keep) {
  if (!pend_.active) return;
  PendingOutput p = pend_;
  pend_ = {};
  if (p.timer) sh_.loop.cancel_timer(p.timer);
  if (keep) {
    std::string v = p.new_v;
    if (p.field == "transform") v = lower(v);
    std::string key = "out." + p.output + "." + p.field;
    auto r = sh_.niricfg ? sh_.niricfg->apply({{key, v}}) : NiriApplyResult{};
    niri_err_ = !r.ok;
    niri_msg_ = r.ok ? "Saved " + p.output + " " + p.field + " = " + p.new_v +
                           (sh_.niricfg->include_state() != NiriConfigStore::Include::Present ? "  (enable the include on the Backups page for it to survive a niri restart)" : "")
                     : "Not saved: " + r.error;
  } else {
    std::string err;
    sh_.comp().set_output(p.output, p.field, p.old_v, err);
    niri_err_ = !err.empty();
    niri_msg_ = err.empty() ? "Reverted " + p.output + " " + p.field + " to " + p.old_v : "Revert failed: " + err;
  }
  refresh();
}

void Settings::destroy() {
  if (pend_.active) end_pending(false);  // never leave an unconfirmed display change behind
  if (surf_) sh_.unfade(surf_.get());
  surf_.reset();
  closing_ = false;
  sh_.backdrop_sync();
}

void Settings::close() {
  if (!surf_ || closing_) return;
  closing_ = true;
  sh_.backdrop_sync();
  sh_.fade(surf_.get(), false, [this] { sh_.loop.defer([this] { destroy(); }); });
}

void Settings::set_page(int p) {
  page_ = std::clamp(p, 0, kNumPages - 1);
  refresh();
}

void Settings::refresh() {
  if (!surf_ || closing_) return;
  search_ = nullptr;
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
  {
    auto sb = std::make_unique<Box>(true, ds.sp2);
    sb->set_pad(ds.sp2, ds.sp2);
    sb->radius = ds.r_sm;
    sb->bg = th.surface.with_alpha(0.55f);
    sb->border = th.border;
    sb->stretch = true;
    sb->add(std::make_unique<IconW>(Icon::Search, ds.ic_sm, th.text_dim));
    auto f = std::make_unique<TextField>();
    f->placeholder = "Search settings";
    f->style = TextStyle{12, 500};
    f->color = th.text;
    f->dim = th.text_dim;
    f->caret = th.accent;
    f->width = 100;
    f->flex = 1;
    f->set_text(query_);
    search_ = sb->add(std::move(f));
    search_->on_change = [this](const std::string& t) {
      query_ = t;
      sh_.loop.defer([this] { refresh(); });
    };
    side->adopt(std::move(sb));
  }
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
  {
    const float side_w = std::max(side->min_w, side->measure(null_painter()).w);
    // pane = window - sidebar - divider; then content padding and the row's own padding come off
    c.avail = std::max(180.f, ds.launcher_w * 0.92f - side_w - 1 - ds.sp4 * 2 - ds.sp3 * 2 - 2);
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
    auto t = std::make_unique<Label>(query_.empty() ? std::string(kPages[page_].name) : "Search: " + query_, ds.head, th.text);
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
  Box* target = content.get();
  auto add = [&](std::unique_ptr<Widget> w) { target->adopt(std::move(w)); };
  const bool niri_page = !query_.empty() || (page_ >= 7 && page_ <= 11);
  if (niri_page) {  // these pages are long: scroll inside a fixed-height area instead of growing the window
    auto sc = std::make_unique<VScroll>(false, ds.sp2);
    sc->stretch = true;
    sc->cross_start = true;
    sc->view_h = ds.launcher_h - 100;
    target = static_cast<Box*>(content->add(std::move(sc)));
  }


  // 0..100 % slider with -/+ buttons and a live value, all driven by one mapping (core/scale.hpp; 50 % = normal size).
  auto scale_row = [&](const char* label, const char* desc, float cur, ScaleRange rng, const char* key, float Config::*field) {
    const float p0 = std::round(pct_from_scale(cur, rng));
    auto box = std::make_unique<Box>(true, ds.sp2);
    auto mkbtn = [&](const char* txt, int delta) {
      auto b = std::make_unique<Button>(true, 0);
      b->set_pad(ds.sp3, ds.sp1);
      b->radius = ds.r_sm;
      b->bg = th.surface_hi.with_alpha(0.8f);
      b->hover_bg = th.text.with_alpha(ds.hover_alpha * 1.5f);
      b->add(std::make_unique<Label>(txt, ds.title, th.text));
      const char* k = key;
      b->on_click = [&sh, rng, p0, delta, k, field] {
        sh.cfg.*field = scale_from_pct(std::clamp(p0 + float(delta), 0.f, 100.f), rng);
        sh.settings_changed(k);
      };
      return b;
    };
    auto val = std::make_unique<Label>(std::to_string(int(p0)) + "%", TextStyle{12, 600, true}, th.text);
    val->max_w = 60;
    val->center = true;
    Label* vl = val.get();
    auto sl = std::make_unique<Slider>();
    sl->track = th.text.with_alpha(0.14f);
    sl->fill = th.accent;
    sl->knob = th.dark ? Color{1, 1, 1, 1} : th.surface;
    sl->height = ds.slider_h;
    sl->knob_r = ds.knob_r;
    sl->min_w = 130;
    sl->value = p0 / 100.f;
    const char* k = key;
    sl->on_change = [&sh, vl, rng, k, field](float v, bool final) {
      const float p = std::round(v * 100.f);
      vl->set_text(std::to_string(int(p)) + "%");
      if (final) {  // applying rebuilds the UI, so only commit when the drag ends
        sh.cfg.*field = scale_from_pct(p, rng);
        sh.settings_changed(k);
      }
    };
    box->adopt(mkbtn("−", -5));
    box->adopt(std::move(sl));
    box->adopt(mkbtn("+", +5));
    box->adopt(std::move(val));
    return setting_row(c, label, desc, std::move(box));
  };

  // 0..100 integer percentage (backdrop blur / dim / tint). Applies without rebuilding the shell UI.
  auto int_pct_row = [&](const char* label, const char* desc, int cur, const char* key, int Config::*field) {
    const int p0 = std::clamp(cur, 0, 100);
    auto box = std::make_unique<Box>(true, ds.sp2);
    auto val = std::make_unique<Label>(std::to_string(p0) + "%", TextStyle{12, 600, true}, th.text);
    val->max_w = 60;
    val->center = true;
    Label* vl = val.get();
    auto sl = std::make_unique<Slider>();
    sl->track = th.text.with_alpha(0.14f);
    sl->fill = th.accent;
    sl->knob = th.dark ? Color{1, 1, 1, 1} : th.surface;
    sl->height = ds.slider_h;
    sl->knob_r = ds.knob_r;
    sl->min_w = 130;
    sl->value = p0 / 100.f;
    Slider* slp = sl.get();
    const char* k = key;
    auto apply = [&sh, k, field](int v) {
      sh.cfg.*field = std::clamp(v, 0, 100);
      sh.settings_changed(k, false);
    };
    sl->on_change = [vl, apply](float v, bool final) {
      const int p = int(std::round(v * 100.f));
      vl->set_text(std::to_string(p) + "%");
      if (final) apply(p);
    };
    auto mkbtn = [&](const char* txt, int delta) {
      auto b = std::make_unique<Button>(true, 0);
      b->set_pad(ds.sp3, ds.sp1);
      b->radius = ds.r_sm;
      b->bg = th.surface_hi.with_alpha(0.8f);
      b->hover_bg = th.text.with_alpha(ds.hover_alpha * 1.5f);
      b->add(std::make_unique<Label>(txt, ds.title, th.text));
      b->on_click = [&sh, vl, slp, apply, delta, field] {
        const int v = std::clamp(sh.cfg.*field + delta, 0, 100);
        vl->set_text(std::to_string(v) + "%");
        slp->value = v / 100.f;
        slp->invalidate();
        apply(v);
      };
      return b;
    };
    box->adopt(mkbtn("−", -5));
    box->adopt(std::move(sl));
    box->adopt(mkbtn("+", +5));
    box->adopt(std::move(val));
    return setting_row(c, label, desc, std::move(box));
  };

  // ---- niri pages + search -------------------------------------------------------------------------------------------
  const bool on_niri = std::string(sh.comp().name()) == "niri" && sh.niricfg;
  auto niri_apply = [this, &sh](const std::string& k, const std::string& v) {
    auto r = sh.niricfg->apply({{k, v}});
    niri_err_ = !r.ok;
    if (r.ok) {
      niri_msg_ = "Applied " + k + " = " + v;
      if (sh.niricfg->include_state() != NiriConfigStore::Include::Present) niri_msg_ += "  (niri will not load it until you enable the include on the Backups page)";
    } else niri_msg_ = r.error;
    sh_.loop.defer([this] { refresh(); });
  };
  auto niri_ctrl = [&](const NiriField& f, const std::string& cur) -> std::unique_ptr<Widget> {
    const std::string key = f.key;
    switch (f.kind) {
      case NiriField::Bool:
        return make_toggle(c, cur == "true", [niri_apply, key](bool on) { niri_apply(key, on ? "true" : "false"); });
      case NiriField::Int:
      case NiriField::Float: {
        const double range = f.max - f.min;
        const double step = f.kind == NiriField::Int ? (range > 100 ? 8 : 1) : (range < 1 ? 0.05 : range <= 2.2 ? 0.1 : 0.25);
        const double v = std::atof(cur.c_str()), lo = f.min, hi = f.max;
        return stepper(c, fmt_num(v), [niri_apply, key, v, step, lo] { niri_apply(key, fmt_num(std::max(lo, v - step))); },
                       [niri_apply, key, v, step, hi] { niri_apply(key, fmt_num(std::min(hi, v + step))); });
      }
      case NiriField::Enum: {
        std::vector<std::pair<std::string, std::string>> items;
        for (auto& ch : split(f.choices, ',')) items.emplace_back(ch, ch);
        return chip_row(c, items, cur, 3, [niri_apply, key](const std::string& v) { niri_apply(key, v); });
      }
      case NiriField::Color: {
        std::vector<std::pair<std::string, std::string>> items;
        for (auto& [hex, name] : kAccents) items.emplace_back(hex, name);
        if (std::none_of(items.begin(), items.end(), [&](auto& p) { return lower(p.first) == lower(cur); })) items.insert(items.begin(), {cur, cur});
        return chip_row(c, items, cur, 6, [niri_apply, key](const std::string& v) { niri_apply(key, v); });
      }
    }
    return nullptr;
  };
  auto niri_grid = [&](const std::vector<const NiriField*>& fields, const NiriValues& vals) {
    auto col = std::make_unique<Box>(false, ds.sp1);
    col->stretch = true;
    col->cross_start = true;
    for (auto* f : fields) {
      auto it = vals.find(f->key);
      col->adopt(setting_row(c, f->label, f->note, niri_ctrl(*f, it == vals.end() ? f->def : it->second)));
    }
    return col;
  };
  auto niri_status = [&] {
    if (niri_msg_.empty()) return;
    auto l = std::make_unique<Label>(niri_msg_, ds.caption, niri_err_ ? th.danger : th.ok);
    l->max_w = 640;
    add(std::move(l));
  };
  auto unavailable = [&](const char* why) {
    add(setting_row(c, "Not available here", why, std::make_unique<Spacer>(0)));
  };

  if (!query_.empty()) {
    const std::string q = lower(query_);
    auto hit = [&](const std::string& s) { return lower(s).find(q) != std::string::npos; };
    int found = 0;
    // app pages / modules -> jump buttons
    for (int i = 0; i < kNumPages; ++i)
      if (hit(kPages[i].name)) {
        ++found;
        auto b = std::make_unique<Button>(true, ds.sp2);
        b->set_pad(ds.sp3, ds.sp1 + 1);
        b->radius = ds.r_sm;
        b->bg = th.surface_hi.with_alpha(0.8f);
        b->add(std::make_unique<Label>("Open", ds.label, th.text));
        b->on_click = [this, i] { query_.clear(); sh_.loop.defer([this, i] { set_page(i); }); };
        add(setting_row(c, std::string("Page: ") + kPages[i].name, "", std::move(b)));
      }
    for (auto& m : kModules)
      if (hit(m.label) || hit(m.id)) {
        ++found;
        auto b = std::make_unique<Button>(true, ds.sp2);
        b->set_pad(ds.sp3, ds.sp1 + 1);
        b->radius = ds.r_sm;
        b->bg = th.surface_hi.with_alpha(0.8f);
        b->add(std::make_unique<Label>("Open", ds.label, th.text));
        b->on_click = [this] { query_.clear(); sh_.loop.defer([this] { set_page(3); }); };
        add(setting_row(c, std::string("Module: ") + m.label, "Modules page", std::move(b)));
      }
    if (on_niri) {
      auto vals = sh.niricfg->load();
      std::vector<const NiriField*> fs;
      for (auto& f : niri_schema())
        if (hit(f.label) || hit(f.key) || hit(f.group)) fs.push_back(&f);
      found += int(fs.size());
      if (!fs.empty()) {
        niri_status();
        add(niri_grid(fs, vals));
      }
    }
    if (!found) add(std::make_unique<Label>("Nothing matches \"" + query_ + "\".", ds.body, th.text_dim));
  } else if (page_ >= 7 && page_ <= 9) {
    if (!on_niri) unavailable("These options configure niri, and the running compositor is not niri.");
    else {
      auto vals = sh.niricfg->load();
      niri_status();
      for (const char* g : kNiriGroups[page_ - 7]) {
        std::vector<const NiriField*> fs;
        for (auto& f : niri_schema())
          if (std::string(f.group) == g) fs.push_back(&f);
        add(std::make_unique<Label>(lower(g), ds.caption, th.text_dim));
        add(niri_grid(fs, vals));
      }
      auto note = std::make_unique<Label>("Values shown are PokeShell defaults. Only what you change is written to pokeshell.kdl, everything else stays as in your config.kdl. Checked with `niri validate`; a rejected reload is rolled back.", ds.caption, th.text_dim);
      note->max_w = 640;
      add(std::move(note));
    }
  } else if (page_ == 11) {
    if (std::string(sh.comp().name()) != "niri") unavailable("Display changes use niri's output IPC, and the running compositor is not niri.");
    else {
      niri_status();
      if (pend_.active) {
        auto ban = std::make_unique<Box>(true, ds.sp3);
        ban->set_pad(ds.sp3, ds.sp2 + 2);
        ban->radius = ds.r_sm;
        ban->bg = th.warn.with_alpha(0.22f);
        ban->stretch = true;
        auto msg = std::make_unique<Label>("Keep " + pend_.output + " " + pend_.field + " = " + pend_.new_v + "?  Reverting in " + std::to_string(pend_.left) + " s", ds.body_b, th.text);
        msg->flex = 1;
        ban->adopt(std::move(msg));
        auto bt = [&](const char* label, bool keep, bool accent) {
          auto b = std::make_unique<Button>(true, 0);
          b->set_pad(ds.sp3, ds.sp1 + 1);
          b->radius = ds.r_sm;
          b->bg = accent ? th.accent : th.surface_hi.with_alpha(0.9f);
          b->add(std::make_unique<Label>(label, ds.label, accent ? th.accent_fg : th.text));
          b->on_click = [this, keep] { sh_.loop.defer([this, keep] { end_pending(keep); }); };
          ban->adopt(std::move(b));
        };
        bt("Revert", false, false);
        bt("Keep", true, true);
        add(std::move(ban));
      }
      auto outs = sh.comp().outputs();
      if (outs.empty()) unavailable("niri reported no outputs.");
      for (auto& o : outs) {
        add(std::make_unique<Label>(o.name + "  " + o.make + " " + o.model, ds.caption, th.text_dim));
        const std::string name = o.name;
        auto fmt_mode = [](const CompMode& m) {
          char b[48];
          std::snprintf(b, sizeof b, "%dx%d@%.3f", m.w, m.h, m.hz);
          return std::string(b);
        };
        std::string cur_mode = o.current >= 0 && o.current < int(o.modes.size()) ? fmt_mode(o.modes[size_t(o.current)]) : "";
        std::vector<CompMode> ms = o.modes;
        std::stable_sort(ms.begin(), ms.end(), [](const CompMode& a, const CompMode& b) { return a.w * a.h != b.w * b.h ? a.w * a.h > b.w * b.h : a.hz > b.hz; });
        std::vector<std::pair<std::string, std::string>> chips;
        for (auto& m : ms) {
          if (chips.size() >= 8) break;
          char lab[48];
          std::snprintf(lab, sizeof lab, "%dx%d @%.0f", m.w, m.h, m.hz);
          chips.emplace_back(fmt_mode(m), lab);
        }
        if (!cur_mode.empty() && std::none_of(chips.begin(), chips.end(), [&](auto& p) { return p.first == cur_mode; })) chips.emplace_back(cur_mode, cur_mode);
        add(setting_row(c, "Resolution", "Applied live; you get 15 s to keep it", chip_row(c, chips, cur_mode, 3, [this, name, cur_mode](const std::string& v) {
          if (v != cur_mode) change_output(name, "mode", cur_mode, v);
        })));
        const double sc = o.scale;
        add(setting_row(c, "Scale", "Fractional scaling, steps of 0.25", stepper(c, fmt_num(sc), [this, name, sc] {
          change_output(name, "scale", fmt_num(sc), fmt_num(std::max(0.5, sc - 0.25)));
        }, [this, name, sc] { change_output(name, "scale", fmt_num(sc), fmt_num(std::min(3.0, sc + 0.25))); })));
        const std::string tr = o.transform;
        add(setting_row(c, "Rotation", "", chip_row(c, {{"Normal", "0"}, {"90", "90"}, {"180", "180"}, {"270", "270"}}, tr, 4, [this, name, tr](const std::string& v) {
          if (v != tr) change_output(name, "transform", tr, v);
        })));
      }
      auto note = std::make_unique<Label>("Position and multi-monitor arrangement are not editable yet. Changes are temporary until you press Keep.", ds.caption, th.text_dim);
      note->max_w = 640;
      add(std::move(note));
    }
  } else if (page_ == 10) {
    if (!on_niri) unavailable("Backups cover the managed niri file, and the running compositor is not niri.");
    else {
      niri_status();
      auto inc = sh.niricfg->include_state();
      auto mkbtn = [&](const char* label, std::function<void()> fn) {
        auto b = std::make_unique<Button>(true, ds.sp2);
        b->set_pad(ds.sp3, ds.sp1 + 1);
        b->radius = ds.r_sm;
        b->bg = th.surface_hi.with_alpha(0.8f);
        b->hover_bg = th.text.with_alpha(ds.hover_alpha * 1.5f);
        b->add(std::make_unique<Label>(label, ds.label, th.text));
        b->on_click = std::move(fn);
        return b;
      };
      if (inc == NiriConfigStore::Include::Present)
        add(setting_row(c, "Include line", "config.kdl loads pokeshell.kdl", std::make_unique<Label>("enabled", ds.label, th.ok)));
      else if (inc == NiriConfigStore::Include::NoConfig)
        add(setting_row(c, "Include line", "No config.kdl found. Create one first, PokeShell will not invent it.", std::make_unique<Label>("no config", ds.label, th.warn)));
      else
        add(setting_row(c, "Include line", "Adds include to config.kdl, backed up first", mkbtn("Enable", [this, &sh] {
          std::string err;
          niri_err_ = !sh.niricfg->enable_include(&err);
          niri_msg_ = niri_err_ ? err : "Include line added (config.kdl backed up first)";
          sh_.loop.defer([this] { refresh(); });
        })));
      add(setting_row(c, "Reset overrides", "Forget everything changed here; your config.kdl decides again", mkbtn("Reset all", [this, &sh] {
        auto r = sh.niricfg->reset_all();
        niri_err_ = !r.ok;
        niri_msg_ = r.ok ? "All PokeShell overrides removed" : r.error;
        sh_.loop.defer([this] { refresh(); });
      })));
      auto names = sh.niricfg->backups();
      int shown = 0;
      for (auto& n : names) {
        if (n.rfind("pokeshell-", 0) != 0) continue;
        if (++shown > 8) break;
        add(setting_row(c, n, "", mkbtn("Restore", [this, &sh, n] {
          std::string err;
          niri_err_ = !sh.niricfg->restore(n, &err);
          niri_msg_ = niri_err_ ? err : "Restored " + n;
          sh_.loop.defer([this] { refresh(); });
        })));
      }
      if (!shown) add(std::make_unique<Label>("No backups yet. One is made before every change after the first.", ds.caption, th.text_dim));
    }
  } else
  switch (page_) {
    case 0: {  // Appearance
      std::vector<std::pair<std::string, std::string>> themes;
      for (auto& n : sh.paths.list_names("themes", ".toml")) themes.emplace_back(n, n);
      add(setting_row(c, "Theme", "Palette, wallpaper and mascot pack", chip_row(c, themes, cfg.theme, 3, [&sh](const std::string& n) { sh.set_theme(n); })));
      std::vector<std::unique_ptr<Widget>> sw;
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
        sw.push_back(std::move(s));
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
      sw.push_back(std::move(reset));
      add(setting_row(c, "Accent colour", "Active workspace, selection, sliders", pack_rows(std::move(sw), c.avail, 0, 0)));
      std::vector<std::pair<std::string, std::string>> icons = {{"", "Auto"}};
      for (auto& n : sh.icons.theme.installed_themes()) {
        if (icons.size() >= 7) break;
        icons.emplace_back(n, n);
      }
      add(setting_row(c, "Icon theme", cfg.icon_theme.empty() ? "Following the GTK setting" : "Used for app icons", chip_row(c, icons, cfg.icon_theme, 4, [&sh](const std::string& n) {
        sh.cfg.icon_theme = n;
        sh.settings_changed("icon_theme");
      })));
      add(int_pct_row("Backdrop blur", "Wallpaper blur behind the launcher, panel and settings", cfg.backdrop_blur, "backdrop_blur", &Config::backdrop_blur));
      add(int_pct_row("Backdrop dim", "How dark the backdrop gets", cfg.backdrop_dim, "backdrop_dim", &Config::backdrop_dim));
      add(int_pct_row("Backdrop tint", "Accent colour wash over the backdrop", cfg.backdrop_tint, "backdrop_tint", &Config::backdrop_tint));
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
      add(scale_row("Bar size", "Thickness of every bar", cfg.bar_scale, kBarScaleRange, "bar_scale", &Config::bar_scale));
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
      add(scale_row("Panel size", "Launcher, control center, notifications", cfg.panel_scale, kPanelScaleRange, "panel_scale", &Config::panel_scale));
      add(scale_row("Text size", "Every label in the shell", cfg.font_scale, kFontScaleRange, "font_scale", &Config::font_scale));
      add(scale_row("Bar size", "Same as in the Bar page", cfg.bar_scale, kBarScaleRange, "bar_scale", &Config::bar_scale));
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
    case 7: case 8: case 9: case 10: case 11: break;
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
