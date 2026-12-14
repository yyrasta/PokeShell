// SPDX-License-Identifier: MIT
// Control Center selector pages (Wi-Fi, Bluetooth) and the Notification Center page. Everything shown here comes from
// the real services (NetworkManager / BlueZ via NetBt, NotifD history); empty or unavailable states are explicit.
#include <xkbcommon/xkbcommon-keysyms.h>

#include <ctime>

#include "modules/panel.hpp"
#include "modules/shell.hpp"
#include "ui/vscroll.hpp"

namespace ps {

namespace {

// Four-step signal strength glyph.
struct SignalBars : Widget {
  int strength = 0;
  Color on, off;
  Size measure(Painter&) override { return {20, 16}; }
  void draw_self(Painter& p) override {
    const int lit = strength >= 75 ? 4 : strength >= 50 ? 3 : strength >= 25 ? 2 : strength > 0 ? 1 : 0;
    for (int i = 0; i < 4; ++i) {
      const float h = 4 + 4 * float(i), x = rect.x + 2 + 4.5f * float(i);
      p.fill_rrect({x, rect.y + rect.h - h, 3, h}, 1, i < lit ? on : off);
    }
  }
};

// Initial of an app on a tinted disc: stands in for an app icon (notifications carry icon names we may not resolve).
struct AppDisc : Widget {
  std::string letter;
  Color bg, fg;
  float d = 30;
  Size measure(Painter&) override { return {d, d}; }
  void draw_self(Painter& p) override {
    p.fill_rrect(rect, d / 2, bg);
    Size m = measure_text(letter, TextStyle{13, 700});
    p.text(letter, TextStyle{13, 700}, rect.x + (d - m.w) / 2, rect.y + (d - m.h) / 2, fg, d);
  }
};

std::string ago(uint64_t ms) {
  const time_t now = ::time(nullptr), t = time_t(ms / 1000);
  const long d = long(now - t);
  if (d < 45) return "now";
  if (d < 3600) return std::to_string(std::max(1L, d / 60)) + " min ago";
  tm a, b;
  localtime_r(&t, &a);
  localtime_r(&now, &b);
  char buf[24];
  if (a.tm_yday == b.tm_yday && a.tm_year == b.tm_year) std::strftime(buf, sizeof buf, "%H:%M", &a);
  else std::strftime(buf, sizeof buf, "%a %H:%M", &a);
  return buf;
}

}  // namespace

// Shared page chrome: [back] Title ........ [trailing]
static Box* page_header(Box& R, Shell& sh, const std::string& title, std::function<void()> back, std::unique_ptr<Widget> trailing) {
  const Theme& th = sh.theme;
  const Tokens& ds = sh.ds;
  auto h = std::make_unique<Box>(true, ds.sp2);
  h->stretch = true;
  if (back) {
    auto b = std::make_unique<Button>(true, 0);
    b->set_pad(ds.sp2, ds.sp2);
    b->radius = ds.r_sm;
    b->hover_bg = th.text.with_alpha(ds.hover_alpha);
    b->add(std::make_unique<IconW>(Icon::Prev, ds.ic_lg, th.text));
    b->on_click = std::move(back);
    h->adopt(std::move(b));
  }
  auto t = std::make_unique<Label>(title, ds.title, th.text);
  t->flex = 1;
  h->adopt(std::move(t));
  if (trailing) {  // wrapped so a switch keeps its natural size instead of stretching to the row height
    auto w = std::make_unique<Box>(false, 0);
    w->adopt(std::move(trailing));
    h->adopt(std::move(w));
  }
  return R.add(std::move(h));
}

static std::unique_ptr<Button> text_button(Shell& sh, const std::string& text, bool primary, std::function<void()> fn) {
  const Theme& th = sh.theme;
  const Tokens& ds = sh.ds;
  auto b = std::make_unique<Button>(true, 0);
  b->set_pad(ds.sp3, ds.sp1 + 1);
  b->radius = ds.r_sm;
  b->center_main = true;
  if (primary) {
    b->bg = th.accent;
    b->hover_bg = th.accent_fg.with_alpha(0.12f);
  } else {
    b->bg = th.surface_hi.with_alpha(0.7f);
    b->hover_bg = th.text.with_alpha(ds.hover_alpha * 1.5f);
  }
  b->add(std::make_unique<Label>(text, ds.caption, primary ? th.accent_fg : th.text));
  b->on_click = std::move(fn);
  return b;
}

static std::unique_ptr<Toggle> switch_widget(Shell& sh, bool on, std::function<void(bool)> fn) {
  auto t = std::make_unique<Toggle>();
  t->on = on;
  t->on_c = sh.theme.accent;
  t->off_c = sh.theme.text.with_alpha(0.2f);
  t->knob = sh.theme.dark ? Color{1, 1, 1, 1} : sh.theme.surface;
  t->on_toggle = std::move(fn);
  return t;
}

static Box* card(Box& parent, const Shell& sh, bool horizontal, float spacing) {
  auto b = std::make_unique<Box>(horizontal, spacing);
  b->set_pad(sh.ds.sp3, sh.ds.sp3);
  b->bg = sh.theme.surface.with_alpha(0.62f);
  b->border = sh.theme.border;
  b->radius = sh.ds.r_md;
  b->stretch = true;
  return parent.add(std::move(b));
}

static std::unique_ptr<Widget> note(Shell& sh, const std::string& text, bool bad = false) {
  auto l = std::make_unique<Label>(text, sh.ds.body, bad ? sh.theme.danger : sh.theme.text_dim);
  l->max_w = sh.ds.panel_w - 40;
  return l;
}

// ================================ Wi-Fi ====================================================================================
void ControlCenter::build_wifi_page(Box& R) {
  Shell& sh = sh_;
  const Theme& th = sh.theme;
  const Tokens& ds = sh.ds;
  NetBt& nb = sh.netbt;
  conns_.add(nb.wifi_changed, [this] { queue_rebuild(); });

  page_header(R, sh, "Wi-Fi", [this] { sh_.loop.defer([this] { page_ = Page::Main; pw_ssid_.clear(); pw_text_.clear(); rebuild(); }); },
              nb.wifi_available() ? switch_widget(sh, nb.wifi_enabled(), [this](bool on) { sh_.netbt.wifi_set_enabled(on); }) : nullptr);

  if (!nb.wifi_available()) {
    R.adopt(note(sh, "NetworkManager or Wi-Fi adapter not found."));
    return;
  }
  if (!nb.wifi_enabled()) {
    R.adopt(note(sh, "Wi-Fi is turned off."));
    return;
  }
  if (!nb.wifi_status().empty()) R.adopt(note(sh, nb.wifi_status(), nb.wifi_status().rfind("Failed", 0) == 0));

  // inline password prompt
  if (!pw_ssid_.empty()) {
    Box* c = card(R, sh, false, ds.sp2);
    c->add(std::make_unique<Label>("Password for " + pw_ssid_, ds.body_b, th.text))->max_w = ds.panel_w - 90;
    auto f = std::make_unique<TextField>();
    f->password = true;
    f->placeholder = "Network password";
    f->width = ds.panel_w - 110;
    f->style = TextStyle{14, 500};
    f->color = th.text;
    f->dim = th.text_dim;
    f->caret = th.accent;
    f->set_text(pw_text_);
    TextField* fp = f.get();
    f->on_change = [this](const std::string& t) { pw_text_ = t; };
    auto submit = [this] {
      if (pw_text_.size() < 8) {  // WPA passphrases are 8..63 chars; saves a round trip that can only fail
        sh_.netbt.set_wifi_status("Failed: password must be at least 8 characters");
        sh_.loop.defer([this] { rebuild(); });
        return;
      }
      const std::string ssid = pw_ssid_, pw = pw_text_;
      pw_ssid_.clear();
      pw_text_.clear();
      sh_.netbt.wifi_connect(ssid, pw);
      sh_.loop.defer([this] { rebuild(); });
    };
    f->on_submit = submit;
    c->adopt(std::move(f));
    (void)fp;
    auto row = std::make_unique<Box>(true, ds.sp2);
    row->adopt(text_button(sh, "Connect", true, submit));
    row->adopt(text_button(sh, "Cancel", false, [this] {
      sh_.loop.defer([this] {
        pw_ssid_.clear();
        pw_text_.clear();
        rebuild();
      });
    }));
    c->adopt(std::move(row));
    return;
  }

  if (nb.aps().empty()) {
    R.adopt(note(sh, "No networks found yet. Scanning…"));
  } else {
    auto scroll = std::make_unique<VScroll>(false, ds.sp1);
    scroll->stretch = true;
    scroll->cross_start = true;
    scroll->view_h = std::min<float>(float(nb.aps().size()) * (ds.card_h * 0.8f + ds.sp1), 340);
    for (const WifiAp& ap : nb.aps()) {
      auto row = std::make_unique<Button>(true, ds.sp3);
      row->stretch = true;
      row->set_pad(ds.sp3, ds.sp2);
      row->radius = ds.r_md;
      row->bg = ap.active ? th.accent.with_alpha(0.16f) : th.surface.with_alpha(0.5f);
      row->hover_bg = th.text.with_alpha(ds.hover_alpha);
      auto bars = std::make_unique<SignalBars>();
      bars->strength = ap.strength;
      bars->on = ap.active ? th.accent : th.text;
      bars->off = th.text.with_alpha(0.2f);
      row->adopt(std::move(bars));
      auto col = std::make_unique<Box>(false, 1);
      col->flex = 1;
      col->cross_start = true;
      col->add(std::make_unique<Label>(ap.ssid, ds.body_b, th.text))->max_w = ds.panel_w - 210;
      std::string sub = ap.security;
      if (ap.active) sub = "Connected · " + sub;
      else if (ap.known) sub = "Saved · " + sub;
      sub += " · " + std::to_string(ap.strength) + "%";
      col->add(std::make_unique<Label>(sub, ds.caption, th.text_dim))->max_w = ds.panel_w - 210;
      row->adopt(std::move(col));
      if (ap.secured) row->add(std::make_unique<IconW>(Icon::Lock, ds.ic_sm, th.text_dim));
      const std::string ssid = ap.ssid;
      if (ap.active) {
        row->adopt(text_button(sh, "Disconnect", false, [this] { sh_.loop.defer([this] { sh_.netbt.wifi_disconnect(); }); }));
      } else {
        if (ap.known) row->adopt(text_button(sh, "Forget", false, [this, ssid] { sh_.loop.defer([this, ssid] { sh_.netbt.wifi_forget(ssid); }); }));
        const bool enterprise = ap.security == "802.1X";
        row->on_click = [this, ssid, secured = ap.secured, known = ap.known, enterprise] {
          sh_.loop.defer([this, ssid, secured, known, enterprise] {
            if (enterprise) {
              sh_.netbt.set_wifi_status("802.1X (enterprise) networks need a profile from nm-connection-editor");
              rebuild();
            } else if (secured && !known) {
              pw_ssid_ = ssid;
              pw_text_.clear();
              rebuild();
            } else {
              sh_.netbt.wifi_connect(ssid, "");
            }
          });
        };
      }
      scroll->adopt(std::move(row));
    }
    R.adopt(std::move(scroll));
  }
  auto bottom = std::make_unique<Box>(true, ds.sp2);
  bottom->adopt(text_button(sh, "Rescan", false, [this] { sh_.netbt.wifi_scan(); }));
  R.adopt(std::move(bottom));
}

// ================================ Bluetooth ================================================================================
void ControlCenter::build_bt_page(Box& R) {
  Shell& sh = sh_;
  const Theme& th = sh.theme;
  const Tokens& ds = sh.ds;
  NetBt& nb = sh.netbt;
  conns_.add(nb.bt_changed, [this] { queue_rebuild(); });

  page_header(R, sh, "Bluetooth", [this] { sh_.loop.defer([this] { page_ = Page::Main; rebuild(); }); },
              nb.bt_available() ? switch_widget(sh, nb.bt_enabled(), [this](bool on) { sh_.netbt.bt_set_enabled(on); }) : nullptr);
  if (!nb.bt_available()) {
    R.adopt(note(sh, "BlueZ or Bluetooth adapter not found."));
    return;
  }
  if (!nb.bt_enabled()) {
    R.adopt(note(sh, "Bluetooth is turned off."));
    return;
  }
  if (!nb.bt_status().empty()) R.adopt(note(sh, nb.bt_status(), nb.bt_status().rfind("Failed", 0) == 0));
  if (nb.bt_scanning()) R.adopt(note(sh, "Scanning for devices…"));

  auto section = [&](const char* title, const std::vector<const BtDevice*>& devs) {
    if (devs.empty()) return;
    R.add(std::make_unique<Label>(title, ds.caption, th.text_dim));
    for (const BtDevice* d : devs) {
      auto row = std::make_unique<Box>(true, ds.sp3);
      row->stretch = true;
      row->set_pad(ds.sp3, ds.sp2);
      row->radius = ds.r_md;
      row->bg = d->connected ? th.accent.with_alpha(0.16f) : th.surface.with_alpha(0.5f);
      row->add(std::make_unique<IconW>(Icon::Bluetooth, ds.ic_lg, d->connected ? th.accent : th.text));
      auto col = std::make_unique<Box>(false, 1);
      col->flex = 1;
      col->cross_start = true;
      col->add(std::make_unique<Label>(d->name, ds.body_b, th.text))->max_w = ds.panel_w - 230;
      std::string sub = d->kind == "audio" ? "Audio" : d->kind == "input" ? "Input" : d->kind == "phone" ? "Phone" : d->kind == "computer" ? "Computer" : "Device";
      sub += d->connected ? " · Connected" : d->paired ? " · Paired" : " · Available";
      if (d->battery >= 0) sub += " · " + std::to_string(d->battery) + "%";
      if (nb.bt_busy_path() == d->path) sub = "Working…";
      col->add(std::make_unique<Label>(sub, ds.caption, th.text_dim))->max_w = ds.panel_w - 230;
      row->adopt(std::move(col));
      const std::string path = d->path;
      if (nb.bt_busy_path() != d->path) {
        if (d->connected) row->adopt(text_button(sh, "Disconnect", false, [this, path] { sh_.loop.defer([this, path] { sh_.netbt.bt_disconnect(path); }); }));
        else if (d->paired) row->adopt(text_button(sh, "Connect", true, [this, path] { sh_.loop.defer([this, path] { sh_.netbt.bt_connect(path); }); }));
        else row->adopt(text_button(sh, "Pair", true, [this, path] { sh_.loop.defer([this, path] { sh_.netbt.bt_pair(path); }); }));
        if (d->paired) row->adopt(text_button(sh, "Remove", false, [this, path] { sh_.loop.defer([this, path] { sh_.netbt.bt_remove(path); }); }));
      }
      R.adopt(std::move(row));
    }
  };
  std::vector<const BtDevice*> conn, mine, avail;
  for (auto& d : nb.bt_devices()) (d.connected ? conn : d.paired ? mine : avail).push_back(&d);
  if (conn.empty() && mine.empty() && avail.empty()) R.adopt(note(sh, nb.bt_scanning() ? "No devices in range yet." : "No devices. Start a scan to look for some."));
  section("CONNECTED", conn);
  section("MY DEVICES", mine);
  section("AVAILABLE", avail);
  auto bottom = std::make_unique<Box>(true, ds.sp2);
  bottom->adopt(text_button(sh, nb.bt_scanning() ? "Stop scan" : "Scan", false, [this] {
    sh_.netbt.bt_scan(!sh_.netbt.bt_scanning());
    sh_.loop.defer([this] { rebuild(); });
  }));
  R.adopt(std::move(bottom));
}

// ================================ Notification Center ======================================================================
void ControlCenter::build_notif_page(Box& R) {
  Shell& sh = sh_;
  const Theme& th = sh.theme;
  const Tokens& ds = sh.ds;
  auto& hist = sh.notifd.history();

  std::unique_ptr<Widget> trailing;
  if (!hist.empty()) {
    trailing = text_button(sh, "Clear all", false, [this] {
      sh_.notifd.clear_history();
      sh_.notifd.closed.emit();
      sh_.loop.defer([this] { rebuild(); });
    });
  }
  page_header(R, sh, "Notifications" + (sh.dnd ? std::string("  ·  DND") : std::string()), nullptr, std::move(trailing));
  sh.notifd.mark_read();
  sh.notifd.closed.emit();  // refreshes the bell's unread dot
  conns_.add(sh.notifd.added, [this] { queue_rebuild(); });

  if (hist.empty()) {
    Box* c = card(R, sh, false, ds.sp2);
    c->min_h = 120;
    c->cross_start = true;
    c->add(std::make_unique<IconW>(Icon::BellOff, ds.ic_lg * 1.6f, th.text_dim));
    c->add(std::make_unique<Label>("No notifications", ds.body_b, th.text));
    c->add(std::make_unique<Label>("You are all caught up.", ds.caption, th.text_dim));
    return;
  }

  // group by app; groups ordered by their newest notification (history() is newest first)
  std::vector<std::string> order;
  for (auto& n : hist)
    if (std::find(order.begin(), order.end(), n.app) == order.end()) order.push_back(n.app);

  auto scroll = std::make_unique<VScroll>(false, ds.sp2);
  scroll->stretch = true;
  scroll->cross_start = true;
  scroll->view_h = std::min<float>(float(hist.size()) * 66.f + float(order.size()) * 30.f, 440);
  for (const std::string& app : order) {
    size_t count = 0;
    for (auto& n : hist) count += n.app == app;
    auto gh = std::make_unique<Box>(true, ds.sp2);
    gh->stretch = true;
    const std::string title = (app.empty() ? std::string("Unknown") : app);
    auto disc = std::make_unique<AppDisc>();
    disc->letter = std::string(1, char(std::toupper(static_cast<unsigned char>(title[0]))));
    disc->bg = th.accent.with_alpha(0.22f);
    disc->fg = th.accent;
    disc->d = 22;
    gh->adopt(std::move(disc));
    auto gl = std::make_unique<Label>(title + (count > 1 ? "  ·  " + std::to_string(count) : ""), ds.label, th.text_dim);
    gl->flex = 1;
    gh->adopt(std::move(gl));
    if (count > 1) gh->adopt(text_button(sh, "Clear", false, [this, app] {
      sh_.notifd.remove_app_history(app);
      sh_.notifd.closed.emit();
      sh_.loop.defer([this] { rebuild(); });
    }));
    scroll->adopt(std::move(gh));
    for (auto& n : hist) {
      if (n.app != app) continue;
      auto row = std::make_unique<Box>(true, ds.sp3);
      row->stretch = true;
      row->set_pad(ds.sp3, ds.sp2);
      row->radius = ds.r_md;
      row->bg = th.surface.with_alpha(0.55f);
      row->border = n.urgency == 2 ? th.danger.with_alpha(0.6f) : th.border;
      auto col = std::make_unique<Box>(false, 1);
      col->flex = 1;
      col->cross_start = true;
      auto top = std::make_unique<Box>(true, ds.sp2);
      auto sm = std::make_unique<Label>(n.summary, ds.label, n.urgency == 2 ? th.danger : th.text);
      sm->max_w = ds.panel_w - 190;
      top->adopt(std::move(sm));
      col->adopt(std::move(top));
      if (!n.body.empty()) col->add(std::make_unique<Label>(n.body, ds.caption, th.text_dim))->max_w = ds.panel_w - 130;
      col->add(std::make_unique<Label>(ago(n.time_ms), ds.caption, th.text_dim.with_alpha(0.8f)));
      row->adopt(std::move(col));
      auto x = std::make_unique<Button>(true, 0);
      x->set_pad(5, 5);
      x->radius = 100;
      x->hover_bg = th.text.with_alpha(0.14f);
      x->add(std::make_unique<IconW>(Icon::Close, ds.ic_sm, th.text_dim));
      const uint32_t id = n.id;
      x->on_click = [this, id] {
        sh_.notifd.remove_history(id);
        sh_.notifd.closed.emit();
        sh_.loop.defer([this] { rebuild(); });
      };
      row->adopt(std::move(x));
      scroll->adopt(std::move(row));
    }
  }
  R.adopt(std::move(scroll));
}

}  // namespace ps
