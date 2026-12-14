// SPDX-License-Identifier: MIT
#include "modules/bar.hpp"

#include <algorithm>
#include <ctime>

#include "modules/launcher.hpp"
#include "modules/panel.hpp"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

namespace ps {

// ---- BarRoot ------------------------------------------------------------------------------------------------------
Size BarRoot::measure(Painter& p) {
  float main = 0, cross = 0;
  int n = 0;
  for (Widget* w : {start, center, end}) {
    if (!w || w->kids.empty()) continue;
    Size m = w->measure(p);
    main += vertical ? m.h : m.w;
    cross = std::max(cross, vertical ? m.w : m.h);
    ++n;
  }
  if (n > 1) main += gap * float(n - 1);
  main += 2 * pad;
  return vertical ? Size{cross + 2 * cross_pad, main} : Size{main, cross + 2 * cross_pad};
}

void BarRoot::layout(Rect r) {
  rect = r;
  Painter& p = null_painter();
  auto place = [&](Widget* w, float main_pos) {
    Size m = w->measure(p);
    float len = vertical ? m.h : m.w;
    Rect wr = vertical ? Rect{r.x + cross_pad, main_pos, r.w - 2 * cross_pad, len} : Rect{main_pos, r.y + cross_pad, len, r.h - 2 * cross_pad};
    w->layout(wr);
  };
  const float total = vertical ? r.h : r.w, origin = vertical ? r.y : r.x;
  float s_len = 0, c_len = 0, e_len = 0;
  auto len_of = [&](Widget* w) {
    if (!w || w->kids.empty()) return 0.f;
    Size m = w->measure(p);
    return vertical ? m.h : m.w;
  };
  s_len = len_of(start), c_len = len_of(center), e_len = len_of(end);
  if (start) place(start, origin + pad);
  if (end) place(end, origin + total - pad - e_len);
  if (center) {
    float cpos = origin + (total - c_len) / 2;
    float min_pos = origin + pad + s_len + (s_len > 0 ? gap : 0);
    float max_pos = origin + total - pad - e_len - (e_len > 0 ? gap : 0) - c_len;
    if (max_pos >= min_pos) cpos = std::clamp(cpos, min_pos, max_pos);
    place(center, cpos);
  }
}

void BarRoot::draw_self(Painter& pt) {
  pt.fill_rrect(rect, radius, bg);
  pt.stroke_rrect(rect, radius, border, 1);
}

// ---- modules ------------------------------------------------------------------------------------------------------
namespace {

const TextStyle kText{13, 500};
const TextStyle kSmall{11, 500};

static std::string to_roman(int n) {
  static const std::pair<int, const char*> t[] = {{10, "X"}, {9, "IX"}, {5, "V"}, {4, "IV"}, {1, "I"}};
  std::string s;
  for (auto& [v, r] : t)
    while (n >= v) s += r, n -= v;
  return s.empty() ? std::to_string(n) : s;
}

// --- workspaces: roman-numeral pills (or arabic / pixel digits via workspace_style)
std::unique_ptr<Widget> mod_workspaces(ModuleCtx& c) {
  auto box = std::make_unique<Box>(!c.vertical, 4);
  Box* raw = box.get();
  Shell& sh = c.sh;
  std::string out = c.output;
  bool vertical = c.vertical;
  auto rebuild = [&sh, raw, out, vertical] {
    const Theme& th = sh.theme;
    int active = sh.comp().available() ? sh.comp().active_workspace(out) : 1;
    std::vector<int> ids;
    std::vector<int> win;
    for (int i = 1; i <= 5; ++i) {
      ids.push_back(i);
      win.push_back(0);
    }
    const bool per_out = sh.comp().per_output_workspaces();
    for (auto& w : sh.comp().workspaces()) {
      if (w.id <= 0) continue;
      if (per_out && !out.empty() && w.monitor != out) continue;
      auto it = std::find(ids.begin(), ids.end(), w.id);
      if (it == ids.end()) {
        ids.push_back(w.id);
        win.push_back(w.windows);
      } else win[size_t(it - ids.begin())] = w.windows;
    }
    raw->clear_kids();
    const bool pills = sh.cfg.ws_style != "pixel";
    const bool roman = sh.cfg.ws_style == "roman";
    for (size_t i = 0; i < ids.size(); ++i) {
      int id = ids[i];
      auto b = std::make_unique<Button>(true, 0);
      bool is_active = id == active, occupied = win[i] > 0;
      b->on_click = [&sh, id, out] {
        for (auto& w : sh.comp().workspaces())
          if (w.id == id && (!sh.comp().per_output_workspaces() || w.monitor == out)) {
            sh.comp().focus_workspace(w);
            return;
          }
        sh.comp().focus_workspace_number(id, out);
      };
      if (pills) {
        // Noctalia-style indicator: the active workspace is a stretched accent pill, occupied ones a tonal disc with
        // the number, empty ones a small dot. Same click target size for all, so the bar never jitters.
        struct Pill : Widget {
          int n = 1;
          std::string label;
          bool active = false, occupied = false, vert = false;
          Color accent, accent_fg, text, dim;
          Size measure(Painter&) override {
            float l = active ? std::max(32.f, measure_text(label, TextStyle{11, 700}).w + 18) : 22.f, t = 22.f;
            return vert ? Size{t, l} : Size{l, t};
          }
          void draw_self(Painter& p) override {
            const float d = 20.f;
            Rect r = active ? Rect{rect.x + (rect.w - (vert ? d : rect.w - 2)) / 2, rect.y + (rect.h - (vert ? rect.h - 2 : d)) / 2,
                                   vert ? d : rect.w - 2, vert ? rect.h - 2 : d}
                            : Rect{rect.x + (rect.w - d) / 2, rect.y + (rect.h - d) / 2, d, d};
            if (active) p.fill_rrect(r, d / 2, accent);
            else if (occupied) p.fill_rrect(r, d / 2, text.with_alpha(0.12f));
            if (active || occupied) p.text_centered(label, TextStyle{11, 700}, r, active ? accent_fg : text);
            else p.fill_rrect(Rect{rect.x + rect.w / 2 - 3, rect.y + rect.h / 2 - 3, 6, 6}, 3, dim.with_alpha(0.55f));
          }
        };
        auto pill = std::make_unique<Pill>();
        pill->n = id;
        pill->label = roman ? to_roman(id) : std::to_string(id);
        pill->active = is_active;
        pill->occupied = occupied;
        pill->vert = vertical;
        pill->accent = th.accent;
        pill->accent_fg = th.accent_fg;
        pill->text = th.text;
        pill->dim = th.text_dim;
        b->adopt(std::move(pill));
        b->radius = 11;
        b->hover_bg = th.text.with_alpha(0.07f);
        raw->adopt(std::move(b));
        continue;
      }
      b->radius = th.radius_small - 1;
      b->hover_bg = th.text.with_alpha(0.10f);
      b->active = is_active;
      b->active_bg = th.accent;
      b->bg = occupied && !is_active ? th.text.with_alpha(0.08f) : Color{0, 0, 0, 0};
      struct Num : Widget {
        int n;
        Color col;
        Size measure(Painter&) override { return {16, 10}; }
        void draw_self(Painter& p) override { p.pixel_number(n, rect.x + rect.w / 2, rect.y + rect.h / 2, 2, col); }
      };
      auto num = std::make_unique<Num>();
      num->n = id;
      num->col = is_active ? th.accent_fg : (occupied ? th.text : th.text_dim.with_alpha(0.75f));
      b->adopt(std::move(num));
      b->set_pad(4, 5);
      raw->adopt(std::move(b));
    }
    raw->relayout();
    raw->invalidate();
  };
  rebuild();
  c.conns.add(sh.comp().changed, rebuild);
  return box;
}

std::unique_ptr<Widget> mod_clock(ModuleCtx& c) {
  Shell& sh = c.sh;
  const Theme& th = sh.theme;
  struct ClockBox : Box {
    Label *time = nullptr, *date = nullptr, *time2 = nullptr;
    Shell* sh = nullptr;
    bool vert = false;
    void refresh() {
      time_t t = ::time(nullptr);
      tm lt;
      localtime_r(&t, &lt);
      char b[64];
      if (vert) {
        std::strftime(b, sizeof b, "%H", &lt);
        time->set_text(b);
        std::strftime(b, sizeof b, "%M", &lt);
        time2->set_text(b);
      } else {
        std::strftime(b, sizeof b, sh->cfg.time_format.c_str(), &lt);
        time->set_text(b);
        std::strftime(b, sizeof b, sh->cfg.date_format.c_str(), &lt);
        date->set_text(b);
      }
    }
  };
  auto cb = std::make_unique<ClockBox>();
  cb->horizontal = !c.vertical;
  cb->vert = c.vertical;
  cb->sh = &sh;
  cb->spacing = c.vertical ? 0 : 8;
  if (c.vertical) {
    cb->time = cb->add(std::make_unique<Label>("00", TextStyle{15, 600, true}, th.text));
    cb->time2 = cb->add(std::make_unique<Label>("00", TextStyle{15, 600, true}, th.text_dim));
    cb->time->center = cb->time2->center = true;
  } else {
    cb->time = cb->add(std::make_unique<Label>("00:00", TextStyle{13, 600, true}, th.text));
    cb->date = cb->add(std::make_unique<Label>("", kText, th.text_dim));
  }
  cb->refresh();
  ClockBox* raw = cb.get();
  c.conns.add(sh.minute_tick, [raw] { raw->refresh(); });
  sh.need_minute(true);
  struct Guard {  // balances need_minute when the bar is destroyed
    Shell& s;
    ~Guard() { s.need_minute(false); }
  };
  struct G : Widget {
    std::unique_ptr<Guard> g;
  };
  auto g = std::make_unique<G>();
  g->g = std::make_unique<Guard>(Guard{sh});
  cb->adopt(std::move(g));
  return cb;
}

std::unique_ptr<Widget> mod_title(ModuleCtx& c) {
  Shell& sh = c.sh;
  auto lbl = std::make_unique<Label>("", kText, sh.theme.text_dim);
  lbl->max_w = 280;
  Label* raw = lbl.get();
  auto upd = [&sh, raw] { raw->set_text(sh.comp().active_title()); };
  upd();
  c.conns.add(sh.comp().title_changed, upd);
  if (c.vertical) lbl->visible = false;
  return lbl;
}

std::unique_ptr<Widget> mod_battery(ModuleCtx& c) {
  Shell& sh = c.sh;
  if (!sh.battery.present()) return nullptr;
  const Theme& th = sh.theme;
  auto b = std::make_unique<Box>(!c.vertical, 4);
  auto* ic = b->add(std::make_unique<IconW>(Icon::Battery, 17, th.text));
  auto* lb = b->add(std::make_unique<Label>("", c.vertical ? kSmall : kText, th.text));
  auto upd = [&sh, ic, lb] {
    const Theme& t = sh.theme;
    int p = sh.battery.percent();
    ic->set(sh.battery.charging() ? Icon::BatteryCharging : Icon::Battery, p);
    Color col = sh.battery.charging() ? t.ok : p <= 10 ? t.danger : p <= 20 ? t.warn : t.text;
    ic->set_color(col);
    lb->set_text(std::to_string(p) + "%");
    lb->set_color(p <= 20 && !sh.battery.charging() ? col : t.text);
  };
  upd();
  c.conns.add(sh.battery.changed, upd);
  return b;
}

std::unique_ptr<Widget> mod_volume(ModuleCtx& c) {
  Shell& sh = c.sh;
  const Theme& th = sh.theme;
  struct Wheel : Button {  // scroll adjusts volume by 5%
    Shell* sh;
    bool pointer(const PtrEvent& e) override {
      if (e.type == PtrEvent::Scroll) {
        sh->audio.set_volume(sh->audio.volume() - e.scroll * 0.05f);
        sh->show_osd("volume", sh->audio.volume(), sh->audio.muted());
        return true;
      }
      return Button::pointer(e);
    }
  };
  auto w = std::make_unique<Wheel>();
  w->sh = &sh;
  w->horizontal = !c.vertical;
  w->spacing = 4;
  w->radius = th.radius_small;
  w->hover_bg = th.text.with_alpha(0.10f);
  w->set_pad(5, 3);
  // move children from btn to w
  auto* ic2 = w->add(std::make_unique<IconW>(Icon::VolumeHigh, 17, th.text));
  auto* lb2 = w->add(std::make_unique<Label>("", c.vertical ? kSmall : kText, th.text));
  auto upd2 = [&sh, ic2, lb2, raw = w.get()] {
    bool ok = sh.audio.available();
    raw->visible = ok;
    if (!ok) return;
    int pct = int(sh.audio.volume() * 100 + 0.5f);
    ic2->set(sh.audio.muted() ? Icon::VolumeMute : pct < 40 ? Icon::VolumeLow : Icon::VolumeHigh);
    ic2->set_color(sh.audio.muted() ? sh.theme.text_dim : sh.theme.text);
    lb2->set_text(sh.audio.muted() ? "mute" : std::to_string(pct) + "%");
    raw->relayout();
  };
  upd2();
  w->on_click = [&sh] { sh.audio.toggle_mute(); };
  w->on_right = [&sh] { sh.toggle_panel(); };
  c.conns.add(sh.audio.changed, upd2);
  return w;
}

std::unique_ptr<Widget> mod_network(ModuleCtx& c) {
  Shell& sh = c.sh;
  auto b = std::make_unique<Button>(true, 0);
  b->radius = sh.theme.radius_small;
  b->hover_bg = sh.theme.text.with_alpha(0.10f);
  b->set_pad(5, 3);
  auto* ic = b->add(std::make_unique<IconW>(Icon::WifiOn, 17, sh.theme.text));
  auto upd = [&sh, ic, raw = b.get()] {
    raw->visible = sh.sys.has_network_manager();
    NetKind k = sh.sys.net_kind();
    ic->set(k == NetKind::Wired ? Icon::Ethernet : k == NetKind::Wifi ? Icon::WifiOn : Icon::WifiOff);
    ic->set_color(k == NetKind::None || k == NetKind::Unknown ? sh.theme.text_dim : sh.theme.text);
    raw->relayout();
  };
  upd();
  b->on_click = [&sh] { sh.toggle_panel(); };
  c.conns.add(sh.sys.net_changed, upd);
  return b;
}

std::unique_ptr<Widget> mod_bell(ModuleCtx& c) {
  Shell& sh = c.sh;
  struct Bell : Button {
    bool dot = false;
    Color dot_c;
    void draw_self(Painter& p) override {
      Button::draw_self(p);
      if (dot) p.fill_rrect({rect.x + rect.w - 11, rect.y + 4, 7, 7}, 3.5f, dot_c);
    }
  };
  auto b = std::make_unique<Bell>();
  b->radius = sh.theme.radius_small;
  b->hover_bg = sh.theme.text.with_alpha(0.10f);
  b->set_pad(5, 3);
  b->dot_c = sh.theme.accent;
  auto* ic = b->add(std::make_unique<IconW>(Icon::Bell, 17, sh.theme.text));
  auto upd = [&sh, ic, raw = b.get()] {
    ic->set(sh.dnd ? Icon::BellOff : Icon::Bell);
    ic->set_color(sh.dnd ? sh.theme.text_dim : sh.theme.text);
    bool d = sh.notifd.unread() > 0 && !sh.dnd;
    if (d != raw->dot) {
      raw->dot = d;
      raw->invalidate();
    }
  };
  upd();
  b->on_click = [&sh] { sh.toggle_notifications(); };
  b->on_right = [&sh] { sh.set_dnd(!sh.dnd); };
  c.conns.add(sh.notifd.added, upd);
  c.conns.add(sh.dnd_changed, upd);
  c.conns.add(sh.notifd.closed, upd);
  return b;
}

std::unique_ptr<Widget> mod_icon_button(ModuleCtx& c, Icon icon, std::function<void()> fn) {
  Shell& sh = c.sh;
  auto b = std::make_unique<Button>(true, 0);
  b->radius = sh.theme.radius_small;
  b->hover_bg = sh.theme.text.with_alpha(0.10f);
  b->set_pad(5, 3);
  b->add(std::make_unique<IconW>(icon, 17, sh.theme.text));
  b->on_click = std::move(fn);
  return b;
}

std::unique_ptr<Widget> mod_sprite(ModuleCtx& c) {
  Shell& sh = c.sh;
  if (sh.sprites.size() == 0) return nullptr;
  auto w = std::make_unique<SpriteW>();
  w->size = 26;
  SpriteW* raw = w.get();
  std::string out = c.output;
  auto upd = [&sh, raw, out] {
    int ws = sh.comp().available() ? sh.comp().active_workspace(out) : 1;
    raw->set(sh.sprites.get(size_t(std::max(0, ws - 1))), sh.sprite_frame);
  };
  upd();
  c.conns.add(sh.comp().changed, upd);
  c.conns.add(sh.sprite_tick, upd);
  sh.need_sprite_anim(true);
  struct Guard {
    Shell& s;
    ~Guard() { s.need_sprite_anim(false); }
  };
  struct G : Widget {
    std::unique_ptr<Guard> g;
  };
  auto g = std::make_unique<G>();
  g->g = std::make_unique<Guard>(Guard{sh});
  w->adopt(std::move(g));
  return w;
}

// --- dock: pinned apps + running windows
std::unique_ptr<Widget> mod_dock(ModuleCtx& c) {
  Shell& sh = c.sh;
  auto box = std::make_unique<Box>(true, 6);
  Box* raw = box.get();
  auto rebuild = [&sh, raw] {
    const Theme& th = sh.theme;
    raw->clear_kids();
    if (sh.apps.list().empty()) sh.apps.reload(sh.cfg.launcher_extra_dirs);
    struct Item { std::string key; const AppEntry* app; std::string cls; bool running; std::string addr; };
    std::vector<Item> items;
    auto running = [&](const std::string& cls) -> const CompClient* {
      for (auto& cl : sh.comp().clients())
        if (lower(cl.cls) == lower(cls)) return &cl;
      return nullptr;
    };
    for (auto& pin : sh.cfg.dock_pinned) {
      const AppEntry* a = sh.apps.find(pin);
      const CompClient* rc = running(a ? (a->id) : pin);
      items.push_back({pin, a, pin, rc != nullptr, rc ? rc->address : ""});
    }
    for (auto& cl : sh.comp().clients()) {
      bool listed = false;
      for (auto& it : items)
        if (lower(it.cls) == lower(cl.cls) || (it.app && lower(it.app->id) == lower(cl.cls))) listed = true;
      if (listed) continue;
      const AppEntry* a = sh.apps.find(cl.cls);
      items.push_back({cl.cls, a, cl.cls, true, cl.address});
    }
    for (auto& it : items) {
      struct DockBtn : Button {
        bool run = false;
        Color dot;
        void draw_self(Painter& p) override {
          Button::draw_self(p);
          if (run) p.fill_rrect({rect.x + rect.w / 2 - 8, rect.y + rect.h - 6, 16, 3}, 1.5f, dot);
        }
      };
      auto b = std::make_unique<DockBtn>();
      b->radius = th.radius_small + 2;
      b->hover_bg = th.text.with_alpha(0.12f);
      b->set_pad(7, 6);
      b->run = it.running;
      b->dot = th.accent;
      b->add(std::make_unique<AppIconW>(sh, it.app ? it.app->icon : it.key, it.app ? it.app->name : it.key, 36));
      std::string addr = it.addr, key = it.key;
      const AppEntry* app = it.app;
      bool is_running = it.running;
      b->on_click = [&sh, addr, app, is_running, key] {
        if (is_running && !addr.empty()) sh.comp().focus_client(addr);
        else if (app) {
          Apps::launch(*app, sh.cfg.terminal);
          sh.apps.bump_usage(app->id);
        } else Apps::spawn_shell("exec " + key);
      };
      raw->adopt(std::move(b));
    }
    raw->relayout();
    raw->invalidate();
  };
  rebuild();
  c.conns.add(sh.comp().clients_changed, rebuild);
  return box;
}

}  // namespace

// ---- modules for the "editorial" / "rail" profiles ----------------------------------------------------------------
// Runs a callback when the owning widget tree is destroyed (bars are rebuilt on layout change), used to balance
// need()/timer registrations made by a module.
void on_destroy(Widget& w, std::function<void()> fn) {
  struct G : Widget {
    std::function<void()> f;
    ~G() override {
      if (f) f();
    }
  };
  auto g = std::make_unique<G>();
  g->f = std::move(fn);
  w.adopt(std::move(g));
}

std::unique_ptr<Widget> mod_clock_big(ModuleCtx& c) {
  Shell& sh = c.sh;
  const Theme& th = sh.theme;
  struct Big : Box {
    Label *time, *date;
    void refresh() {
      time_t t = ::time(nullptr);
      tm lt;
      localtime_r(&t, &lt);
      char b[64];
      std::strftime(b, sizeof b, "%H:%M", &lt);
      time->set_text(b);
      std::strftime(b, sizeof b, "%a, %d %b", &lt);
      date->set_text(b);
    }
  };
  auto w = std::make_unique<Big>();
  w->horizontal = false;
  w->cross_start = true;
  w->spacing = 0;
  w->time = w->add(std::make_unique<Label>("00:00", TextStyle{c.vertical ? 15.f : 26.f, 700, true}, th.text));
  w->date = w->add(std::make_unique<Label>("", TextStyle{c.vertical ? 10.f : 12.f, 500, false}, th.text_dim));
  if (c.vertical) w->date->visible = false;
  w->refresh();
  Big* raw = w.get();
  c.conns.add(sh.minute_tick, [raw] { raw->refresh(); });
  sh.need_minute(true);
  on_destroy(*w, [&sh] { sh.need_minute(false); });
  return w;
}

std::unique_ptr<Widget> mod_media(ModuleCtx& c) {
  Shell& sh = c.sh;
  const Theme& th = sh.theme;
  auto box = std::make_unique<Box>(!c.vertical, 6);
  box->visible = false;
  auto mk = [&](Icon ic, std::function<void()> fn) {
    auto b = std::make_unique<Button>(true, 0);
    b->radius = th.radius_small;
    b->hover_bg = th.text.with_alpha(0.12f);
    b->set_pad(4, 3);
    b->add(std::make_unique<IconW>(ic, 16, th.text));
    b->on_click = std::move(fn);
    return b;
  };
  Mpris* mp = &sh.mpris;
  Label *title = nullptr, *artist = nullptr;
  if (!c.vertical) {
    auto col = std::make_unique<Box>(false, 0);
    col->cross_start = true;
    title = col->add(std::make_unique<Label>("", TextStyle{13, 600, false}, th.text));
    artist = col->add(std::make_unique<Label>("", TextStyle{11, 500, false}, th.text_dim));
    title->max_w = artist->max_w = 160;
    box->adopt(std::move(col));
  }
  box->adopt(mk(Icon::Prev, [mp] { mp->previous(); }));
  Button* pp = box->add(mk(Icon::Play, [mp] { mp->play_pause(); }));
  IconW* ppi = static_cast<IconW*>(pp->kids[0].get());
  box->adopt(mk(Icon::Next, [mp] { mp->next(); }));
  Box* raw = box.get();
  auto upd = [mp, raw, title, artist, ppi] {
    raw->visible = mp->active();
    ppi->set(mp->playing() ? Icon::Pause : Icon::Play);
    if (title) title->set_text(mp->title().empty() ? mp->player_name() : mp->title());
    if (artist) artist->set_text(mp->artist());
    raw->relayout();
  };
  c.conns.add(mp->changed, upd);
  mp->need(true);
  upd();
  on_destroy(*box, [mp] { mp->need(false); });
  return box;
}

// Tiny CPU / RAM meters. This is the only bar module that wakes on a timer (every 2 s), and only while it is part of
// the active layout; layouts without it keep the shell at zero idle wakeups.
struct MeterW : Widget {
  std::string label;
  float value = 0;  // 0..1
  Color fg, dim, track;
  bool vertical = false;
  Size measure(Painter&) override { return vertical ? Size{34, 30} : Size{74, 18}; }
  void draw_self(Painter& p) override {
    const std::string v = std::to_string(int(value * 100 + 0.5f)) + "%";
    if (vertical) {
      p.text(label, TextStyle{9, 600, false}, rect.x + 2, rect.y, dim);
      p.text(v, TextStyle{11, 600, true}, rect.x + 2, rect.y + 11, fg);
      p.fill_rrect({rect.x + 2, rect.y + rect.h - 4, rect.w - 4, 3}, 1.5f, track);
      p.fill_rrect({rect.x + 2, rect.y + rect.h - 4, std::max(3.f, (rect.w - 4) * value), 3}, 1.5f, fg);
    } else {
      p.text(label, TextStyle{10, 600, false}, rect.x, rect.y, dim);
      p.text(v, TextStyle{10, 600, true}, rect.x + rect.w - 26, rect.y, fg);
      p.fill_rrect({rect.x, rect.y + rect.h - 4, rect.w, 3}, 1.5f, track);
      p.fill_rrect({rect.x, rect.y + rect.h - 4, std::max(3.f, rect.w * value), 3}, 1.5f, fg);
    }
  }
};

std::unique_ptr<Widget> mod_sysmon(ModuleCtx& c) {
  Shell& sh = c.sh;
  const Theme& th = sh.theme;
  auto box = std::make_unique<Box>(!c.vertical, c.vertical ? 4 : 10);
  auto mk = [&](const char* lbl, Color col) {
    auto m = std::make_unique<MeterW>();
    m->label = lbl;
    m->fg = col;
    m->dim = th.text_dim;
    m->track = th.text.with_alpha(0.12f);
    m->vertical = c.vertical;
    return m;
  };
  MeterW* cpu = box->add(mk("CPU", th.accent));
  MeterW* mem = box->add(mk("RAM", th.ok));
  struct Prev { unsigned long long idle = 0, total = 0; };
  auto prev = std::make_shared<Prev>();
  Box* raw = box.get();
  auto sample = [cpu, mem, prev, raw] {
    std::string t;
    if (read_file("/proc/stat", t)) {
      unsigned long long u, n, s, i, io, irq, sirq, st;
      if (std::sscanf(t.c_str(), "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &u, &n, &s, &i, &io, &irq, &sirq, &st) == 8) {
        unsigned long long idle = i + io, total = u + n + s + i + io + irq + sirq + st;
        if (prev->total && total > prev->total) cpu->value = 1.f - float(idle - prev->idle) / float(total - prev->total);
        prev->idle = idle;
        prev->total = total;
      }
    }
    mem->value = float(SysInfo::mem_percent()) / 100.f;
    raw->invalidate();
  };
  sample();
  auto id = sh.loop.add_timer(2000, 2000, sample, 500);
  EventLoop* lp = &sh.loop;
  on_destroy(*box, [lp, id] { lp->cancel_timer(id); });
  return box;
}

// Circular usage ring (CPU / RAM). Real /proc data sampled every 2 s; the arc eases to each new sample (the animator's
// 16 ms timer exists only during that ~350 ms tween), so nothing runs between samples beyond the 2 s sampler.
struct RingW : Widget {
  float value = 0, d = 28;  // value 0..1 (what is drawn)
  std::string label;
  Color fg, track, text;
  Size measure(Painter&) override { return {d, d}; }
  void draw_self(Painter& p) override {
    const float sw = std::max(3.f, d * 0.13f), r = (d - sw) / 2, cx = rect.x + d / 2, cy = rect.y + d / 2;
    cairo_t* cr = p.cr;
    cairo_save(cr);
    cairo_new_path(cr);  // arcs join the current point with a line; start from a clean path
    cairo_set_line_width(cr, sw);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_source_rgba(cr, track.r, track.g, track.b, track.a);
    cairo_arc(cr, cx, cy, r, 0, 2 * M_PI);
    cairo_stroke(cr);
    if (value > 0.004f) {
      cairo_set_source_rgba(cr, fg.r, fg.g, fg.b, fg.a);
      cairo_new_path(cr);
      cairo_arc(cr, cx, cy, r, -M_PI / 2, -M_PI / 2 + 2 * M_PI * std::min(1.f, value));
      cairo_stroke(cr);
    }
    cairo_restore(cr);
    const std::string v = std::to_string(int(value * 100 + 0.5f));
    const TextStyle st{d * 0.30f, 700, true};
    Size m = measure_text(v, st);
    p.text(v, st, cx - m.w / 2, cy - m.h / 2, text, d);
  }
};

std::unique_ptr<Widget> mod_ring(ModuleCtx& c, bool cpu) {
  Shell& sh = c.sh;
  const Theme& th = sh.theme;
  auto w = std::make_unique<RingW>();
  w->d = 28;
  w->fg = cpu ? th.accent : th.ok;
  w->track = th.text.with_alpha(0.14f);
  w->text = th.text;
  w->label = cpu ? "CPU" : "RAM";
  RingW* rp = w.get();
  struct S { unsigned long long idle = 0, total = 0; float from = 0, target = 0; uint64_t tw = 0; };
  auto st = std::make_shared<S>();
  Animator* an = &sh.anim;
  auto sample = [rp, st, cpu, an] {
    float target = st->target;
    if (cpu) {
      std::string t;
      if (read_file("/proc/stat", t)) {
        unsigned long long u, n, s, i, io, irq, sirq, stl;
        if (std::sscanf(t.c_str(), "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &u, &n, &s, &i, &io, &irq, &sirq, &stl) == 8) {
          const unsigned long long idle = i + io, total = u + n + s + i + io + irq + sirq + stl;
          if (st->total && total > st->total) target = 1.f - float(idle - st->idle) / float(total - st->total);
          st->idle = idle;
          st->total = total;
        }
      }
    } else {
      target = float(SysInfo::mem_percent()) / 100.f;
    }
    target = std::clamp(target, 0.f, 1.f);
    if (std::abs(target - rp->value) < 0.005f) return;
    if (st->tw) an->cancel(st->tw);
    st->from = rp->value;
    st->target = target;
    st->tw = an->run(350, ease_out_cubic, [rp, st](float t) {
      rp->value = st->from + (st->target - st->from) * t;
      rp->invalidate();
    });
  };
  sample();
  auto id = sh.loop.add_timer(2000, 2000, sample, 500);
  EventLoop* lp = &sh.loop;
  uint64_t* twp = &st->tw;
  (void)twp;
  on_destroy(*w, [lp, id, st, an] {
    lp->cancel_timer(id);
    if (st->tw) an->cancel(st->tw);
  });
  return w;
}

std::unique_ptr<Widget> mod_bluetooth(ModuleCtx& c) {
  Shell& sh = c.sh;
  auto b = std::make_unique<Button>(true, 0);
  b->radius = sh.theme.radius_small;
  b->hover_bg = sh.theme.text.with_alpha(0.10f);
  b->set_pad(5, 3);
  auto* ic = b->add(std::make_unique<IconW>(Icon::Bluetooth, 17, sh.theme.text));
  auto upd = [&sh, ic, raw = b.get()] {
    raw->visible = sh.sys.has_bluetooth();
    ic->set(sh.sys.bluetooth_enabled() ? Icon::Bluetooth : Icon::BluetoothOff);
    ic->set_color(sh.sys.bluetooth_connected() > 0 ? sh.theme.accent : sh.sys.bluetooth_enabled() ? sh.theme.text : sh.theme.text_dim);
    raw->relayout();
  };
  upd();
  b->on_click = [&sh] { sh.toggle_panel(); };
  c.conns.add(sh.sys.bt_changed, upd);
  return b;
}

std::unique_ptr<Widget> make_module(const std::string& name, ModuleCtx& c) {
  Shell& sh = c.sh;
  if (sh.cfg.module_hidden(name)) return nullptr;
  if (name == "workspaces") return mod_workspaces(c);
  if (name == "clock") return mod_clock(c);
  if (name == "window_title") return mod_title(c);
  if (name == "battery") return mod_battery(c);
  if (name == "volume") return mod_volume(c);
  if (name == "network") return mod_network(c);
  if (name == "notif_bell") return mod_bell(c);
  if (name == "sprite") return mod_sprite(c);
  if (name == "dock") return mod_dock(c);
  if (name == "clock_big") return mod_clock_big(c);
  if (name == "media") return mod_media(c);
  if (name == "sysmon") return mod_sysmon(c);
  if (name == "ring_cpu") return mod_ring(c, true);
  if (name == "ring_ram") return mod_ring(c, false);
  if (name == "bluetooth") return mod_bluetooth(c);
  if (name == "cc_btn") return mod_icon_button(c, Icon::Settings, [&sh] { sh.toggle_panel(); });
  if (name == "launcher_btn") return mod_icon_button(c, Icon::Grid, [&sh] { sh.toggle_launcher(); });
  if (name == "power_btn") return mod_icon_button(c, Icon::Power, [&sh] { sh.toggle_panel(); });
  LOGW("bar", "unknown module '%s'", name.c_str());
  return nullptr;
}

// ---- BarManager ---------------------------------------------------------------------------------------------------
BarManager::~BarManager() { clear(); }
void BarManager::clear() {
  bars_.clear();
  struts_.clear();
}

void BarManager::build() {
  clear();
  for (auto& o : sh_.dpy.outputs) {
    for (auto& spec : sh_.layout.bars) make(*o, spec);
    make_struts(*o);
  }
}
void BarManager::add_output(Output& o) {
  for (auto& b : bars_)
    if (b->out == &o) return;
  for (auto& spec : sh_.layout.bars) make(o, spec);
  make_struts(o);
}
void BarManager::remove_output(Output& o) {
  std::erase_if(bars_, [&](auto& b) { return b->out == &o; });
  std::erase_if(struts_, [&](auto& s) { return s.out == &o; });
}

// Why struts: wlr-layer-shell only honours an exclusive zone for a surface anchored to ONE edge (plus, optionally,
// both perpendicular edges). A floating pill anchored top+left is a corner anchor, so compositors silently ignore its
// zone and windows tile underneath it. Instead every bar keeps exclusive=0 and one invisible full-edge surface per
// edge reserves exactly thickness + edge margin.
void BarManager::make_struts(Output& o) {
  int zone[4] = {0, 0, 0, 0};  // top right bottom left
  for (auto& spec : sh_.layout.bars) {
    if (!spec.exclusive) continue;
    int idx = spec.edge == "top" ? 0 : spec.edge == "right" ? 1 : spec.edge == "bottom" ? 2 : 3;
    zone[idx] = std::max(zone[idx], spec.thickness + std::max(0, spec.margin[idx]));
  }
  static const uint32_t kAnchors[4] = {
      ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT,
      ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT | ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM,
      ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT,
      ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM};
  for (int i = 0; i < 4; ++i) {
    if (zone[i] <= 0 || !sh_.dpy.single_pixel) continue;
    SurfaceSpec ss;
    ss.ns = "pokeshell-strut";
    ss.layer = ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM;
    ss.anchor = kAnchors[i];
    ss.output = &o;
    ss.exclusive = zone[i];
    ss.pixel_catcher = true;
    ss.catcher_alpha = 0;  // fully transparent
    if (i == 0 || i == 2) ss.h = zone[i];
    else ss.w = zone[i];
    auto surf = std::make_unique<Surface>(sh_.dpy, &sh_.theme);
    if (!surf->create(ss)) continue;
    surf->set_input_none();
    struts_.push_back({&o, std::move(surf)});
  }
}
Surface* BarManager::find(const std::string& id, const std::string& output) {
  for (auto& b : bars_)
    if (b->id == id && (output.empty() || b->output == output)) return b->surf.get();
  return nullptr;
}
std::vector<Surface*> BarManager::surfaces() {
  std::vector<Surface*> v;
  for (auto& b : bars_) v.push_back(b->surf.get());
  return v;
}

void BarManager::make(Output& o, const BarSpec& spec) {
  const Theme& th = sh_.theme;
  auto inst = std::make_unique<Instance>();
  inst->id = spec.id;
  inst->out = &o;
  inst->output = o.name;
  inst->spec = spec;
  const bool vertical = spec.edge == "left" || spec.edge == "right";
  const bool pill = spec.style == "pill";
  const bool fit = spec.length == "auto";

  auto root = std::make_unique<BarRoot>();
  root->vertical = vertical;
  root->pill = pill;
  root->pad = pill ? (spec.thickness >= 50 ? 18 : 10) : 10;
  root->cross_pad = pill ? 8 : 3;
  root->gap = 14;
  root->bg = th.bg;
  root->border = pill ? th.border : th.border.with_alpha(th.border.a * 0.7f);
  root->radius = spec.radius >= 0 ? spec.radius : (pill ? float(spec.thickness) / 2 : 0);
  ModuleCtx ctx{sh_, inst->conns, vertical, o.name};
  auto fill = [&](const std::vector<std::string>& names, float gap_between) {
    auto box = std::make_unique<Box>(!vertical, gap_between);
    for (auto& n : names)
      if (auto w = make_module(n, ctx)) box->adopt(std::move(w));
    return box;
  };
  root->start = root->add(fill(spec.start, vertical ? 8 : 6));
  root->center = root->add(fill(spec.center, vertical ? 8 : 10));
  root->end = root->add(fill(spec.end, vertical ? 8 : 4));
  inst->root = root.get();

  SurfaceSpec ss;
  ss.ns = "pokeshell-" + std::string(spec.id == "dock" ? "dock" : "bar");
  ss.layer = ZWLR_LAYER_SHELL_V1_LAYER_TOP;
  ss.output = &o;
  const int t = spec.thickness;
  uint32_t anchor = 0;
  const std::string& e = spec.edge;
  if (e == "top") anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP;
  else if (e == "bottom") anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
  else if (e == "left") anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
  else anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
  if (!vertical) {
    if (!fit) anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    else if (spec.align == "start") anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
    else if (spec.align == "end") anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    ss.h = t;
    ss.fit_w = fit;
    ss.w = 0;
  } else {
    if (!fit) anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
    else if (spec.align == "start") anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP;
    else if (spec.align == "end") anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
    ss.w = t;
    ss.fit_h = fit;
    ss.h = 0;
  }
  ss.anchor = anchor;
  for (int i = 0; i < 4; ++i) ss.margin[i] = spec.margin[i];
  ss.exclusive = -1;  // ignore other surfaces' zones; space is reserved by make_struts() (corner-anchored pills cannot carry a zone)

  inst->surf = std::make_unique<Surface>(sh_.dpy, &sh_.theme);
  inst->surf->set_root(std::move(root));
  Surface* sp = inst->surf.get();
  BarRoot* rp = inst->root;
  sp->on_mapped = [this, sp, rp] {
    if (sh_.cfg.blur) sp->set_blur_rounded({0, 0, float(sp->lw()), float(sp->lh())}, rp->radius);
  };
  if (!sp->create(ss)) {
    LOGE("bar", "failed to create bar '%s' on %s", spec.id.c_str(), o.name.c_str());
    return;
  }
  bars_.push_back(std::move(inst));
}

}  // namespace ps
