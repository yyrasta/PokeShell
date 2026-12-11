// SPDX-License-Identifier: MIT
#include "modules/lock.hpp"

#include <pwd.h>
#include <sys/eventfd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <atomic>
#include <cstring>
#include <ctime>
#include <thread>

#include "ext-session-lock-v1-client-protocol.h"
#include "modules/wallpaper.hpp"
#include "ui/display.hpp"
#include "ui/sprites.hpp"
#include "ui/surface.hpp"

#ifdef PS_HAVE_PAM
#include <security/pam_appl.h>
#endif

namespace ps {

int lock_dot_count(size_t n) { return int(std::min<size_t>(n, 24)); }

namespace {

#ifdef PS_HAVE_PAM
struct Conv {
  const char* pw;
};
int pam_conv_fn(int n, const pam_message** msg, pam_response** resp, void* data) {
  auto* c = static_cast<Conv*>(data);
  auto* r = static_cast<pam_response*>(calloc(size_t(n), sizeof(pam_response)));
  for (int i = 0; i < n; ++i)
    if (msg[i]->msg_style == PAM_PROMPT_ECHO_OFF || msg[i]->msg_style == PAM_PROMPT_ECHO_ON) r[i].resp = strdup(c->pw);
  *resp = r;
  return PAM_SUCCESS;
}
bool pam_check(const std::string& service, const std::string& user, const std::string& pw) {
  Conv c{pw.c_str()};
  pam_conv conv{pam_conv_fn, &c};
  pam_handle_t* h = nullptr;
  if (pam_start(service.c_str(), user.c_str(), &conv, &h) != PAM_SUCCESS) return false;
  int rc = pam_authenticate(h, 0);
  if (rc == PAM_SUCCESS) rc = pam_acct_mgmt(h, 0);
  pam_end(h, rc);
  return rc == PAM_SUCCESS;
}
#else
bool pam_check(const std::string&, const std::string&, const std::string&) { return false; }
#endif

struct LockApp {
  EventLoop loop;
  Display dpy{loop};
  Paths paths;
  Config cfg;
  Theme theme;
  SpritePack sprites;
  ext_session_lock_v1* lock = nullptr;
  bool locked = false, finished = false, checking = false, unlocked = false;
  std::string input, message, user, service;
  struct View {
    Output* out;
    std::unique_ptr<Surface> surf;
    Label* msg = nullptr;
    Label* clock = nullptr;
    Label* date = nullptr;
    struct Dots : Widget {
      LockApp* app;
      Color on, off;
      Size measure(Painter&) override { return {260, 20}; }
      void draw_self(Painter& p) override {
        int n = lock_dot_count(app->input.size());
        float d = 10, gap = 8, total = float(n) * d + float(std::max(0, n - 1)) * gap;
        if (n == 0) {
          p.fill_rrect({rect.x + (rect.w - 40) / 2, rect.y + rect.h / 2 - 1.5f, 40, 3}, 1.5f, off);
          return;
        }
        float x = rect.x + (rect.w - total) / 2;
        for (int i = 0; i < n; ++i) p.fill_rrect({x + float(i) * (d + gap), rect.y + (rect.h - d) / 2, d, d}, d / 2, on);
      }
    };
    Dots* dots = nullptr;
  };
  std::vector<std::unique_ptr<View>> views;
  int efd = -1;
  std::atomic<int> result{-1};
  std::thread worker;

  void refresh() {
    time_t t = ::time(nullptr);
    tm lt;
    localtime_r(&t, &lt);
    char b[64];
    for (auto& v : views) {
      if (!v->clock) continue;
      std::strftime(b, sizeof b, cfg.time_format.c_str(), &lt);
      v->clock->set_text(b);
      std::strftime(b, sizeof b, "%A, %d %B", &lt);
      v->date->set_text(b);
      v->msg->set_text(checking ? "Checking…" : message.empty() ? "Type your password" : message);
      v->msg->set_color(!message.empty() && !checking ? theme.danger : theme.text_dim);
      v->dots->invalidate();
    }
  }

  void build_view(View& v) {
    auto root = std::make_unique<Box>(false, 10);
    struct Full : Box {
      Color a, b;
      using Box::Box;
      void draw_self(Painter& p) override {
        cairo_pattern_t* g = cairo_pattern_create_linear(0, rect.y, 0, rect.y + rect.h);
        cairo_pattern_add_color_stop_rgb(g, 0, a.r, a.g, a.b);
        cairo_pattern_add_color_stop_rgb(g, 1, b.r, b.g, b.b);
        cairo_set_source(p.cr, g);
        cairo_paint(p.cr);
        cairo_pattern_destroy(g);
      }
      void layout(Rect r) override {
        // centre the single child column
        rect = r;
        Painter& pp = null_painter();
        for (auto& k : kids) {
          Size m = k->measure(pp);
          k->layout({r.x + (r.w - m.w) / 2, r.y + (r.h - m.h) / 2 - r.h * 0.04f, m.w, m.h});
        }
      }
    };
    auto full = std::make_unique<Full>(false, 0);
    full->a = theme.surface.mix(theme.bg, 0.6f).with_alpha(1);
    full->b = theme.accent.mix(theme.surface, 0.88f);
    auto col = std::make_unique<Box>(false, 6);
    if (const Sprite* sp = sprites.get(0)) {
      auto s = std::make_unique<SpriteW>();
      s->size = 64;
      s->set(sp, 0);
      auto wrap = std::make_unique<Box>(true, 0);
      wrap->adopt(std::move(s));
      col->adopt(std::move(wrap));
    }
    v.clock = col->add(std::make_unique<Label>("", TextStyle{84, 600, true}, theme.text));
    v.date = col->add(std::make_unique<Label>("", TextStyle{18, 500}, theme.text_dim));
    col->add(std::make_unique<Spacer>(18));
    auto card = std::make_unique<Box>(false, 12);
    card->set_pad(24, 18);
    card->bg = theme.bg.with_alpha(0.75f);
    card->border = theme.border;
    card->radius = theme.radius + 4;
    card->add(std::make_unique<Label>(user, TextStyle{15, 600}, theme.text));
    auto dots = std::make_unique<View::Dots>();
    dots->app = this;
    dots->on = theme.accent;
    dots->off = theme.text_dim.with_alpha(0.5f);
    v.dots = card->add(std::move(dots));
    v.msg = card->add(std::make_unique<Label>("", TextStyle{12, 500}, theme.text_dim));
    col->adopt(std::move(card));
    full->adopt(std::move(col));
    v.surf->set_root(std::move(full));
  }

  void add_view(Output& o) {
    for (auto& v : views)
      if (v->out == &o) return;
    auto v = std::make_unique<View>();
    v->out = &o;
    v->surf = std::make_unique<Surface>(dpy, &theme);
    build_view(*v);
    View* vp = v.get();
    v->surf->on_key = [this](const KeyEvent& e) { return on_key(e); };
    v->surf->on_mapped = [this] { refresh(); };
    v->surf->create_lock(lock, &o);
    (void)vp;
    views.push_back(std::move(v));
  }

  bool on_key(const KeyEvent& e) {
    if (checking) return true;
    if (e.sym == XKB_KEY_Return || e.sym == XKB_KEY_KP_Enter) {
      if (input.empty()) return true;
      checking = true;
      std::string pw = input, u = user, svc = service;
      input.clear();
      if (worker.joinable()) worker.join();
      worker = std::thread([this, pw, u, svc] {
        bool ok = pam_check(svc, u, pw);
        result = ok ? 1 : 0;
        uint64_t one = 1;
        (void)!write(efd, &one, sizeof one);
      });
    } else if (e.sym == XKB_KEY_BackSpace) {
      while (!input.empty() && (uint8_t(input.back()) & 0xC0) == 0x80) input.pop_back();
      if (!input.empty()) input.pop_back();
      message.clear();
    } else if (e.sym == XKB_KEY_Escape) {
      input.clear();
      message.clear();
    } else if (!e.utf8.empty() && !e.ctrl && uint8_t(e.utf8[0]) >= 0x20 && e.utf8[0] != 0x7f) {
      input += e.utf8;
      message.clear();
    }
    refresh();
    return true;
  }
};

LockApp* g_app = nullptr;
void lock_locked(void*, ext_session_lock_v1*) { g_app->locked = true; }
void lock_finished(void*, ext_session_lock_v1*) {
  g_app->finished = true;
  g_app->loop.quit(1);
}
const ext_session_lock_v1_listener kLockListener = {lock_locked, lock_finished};

}  // namespace

int lock_main(const Paths& paths) {
  LockApp app;
  g_app = &app;
  app.paths = paths;
  app.cfg = load_config(paths);
  app.theme = load_theme(paths, app.cfg.theme);
  apply_theme_overrides(app.theme, app.cfg);
  std::vector<std::string> fonts;
  for (const char* f : {"Inter-Regular.otf", "Inter-Medium.otf", "Inter-SemiBold.otf"})
    if (std::string p = paths.find(std::string("assets/fonts/") + f); !p.empty()) fonts.push_back(p);
  text_init(app.theme.font_ui, fonts);
  app.sprites.load(paths, app.theme.sprite_pack);
  passwd* pw = getpwuid(getuid());
  app.user = pw ? pw->pw_name : "user";
  app.service = env_or("POKESHELL_PAM_SERVICE", app.cfg.lock_service);
  app.efd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  if (!app.dpy.connect()) return 2;
  if (!app.dpy.session_lock) {
    LOGE("lock", "compositor does not support ext-session-lock-v1; refusing to pretend to lock");
    return 3;
  }
  app.lock = ext_session_lock_manager_v1_lock(app.dpy.session_lock);
  ext_session_lock_v1_add_listener(app.lock, &kLockListener, nullptr);
  for (auto& o : app.dpy.outputs) app.add_view(*o);
  app.dpy.on_output_added = [&app](Output& o) { app.add_view(o); };
  app.dpy.flush();
  app.loop.add_fd(app.efd, EPOLLIN, [&app](uint32_t) {
    uint64_t n;
    (void)!read(app.efd, &n, sizeof n);
    if (app.worker.joinable()) app.worker.join();
    app.checking = false;
    if (app.result == 1) {
      ext_session_lock_v1_unlock_and_destroy(app.lock);
      app.unlocked = true;
      app.dpy.flush();
      wl_display_roundtrip(app.dpy.dpy);
      app.loop.quit(0);
      return;
    }
    app.message = "Wrong password";
    app.refresh();
  });
  // clock: one wake per minute while locked
  app.loop.add_timer(60000 - (uint64_t(::time(nullptr)) % 60) * 1000, 60000, [&app] { app.refresh(); }, 1000);
  // Test hook (never active in normal use): feed a password through the same on_key path.
  if (env_or("PS_TESTHOOKS", "") == "1" && !env_or("PS_LOCK_TEST_PW", "").empty()) {
    app.loop.add_timer(700, 0, [&app] {
      KeyEvent k;
      k.utf8 = env_or("PS_LOCK_TEST_PW", "");
      k.sym = 0;
      app.input = k.utf8;
      app.refresh();
      KeyEvent r;
      r.sym = XKB_KEY_Return;
      app.on_key(r);
    });
  }
  app.loop.run();
  if (app.worker.joinable()) app.worker.join();
  return app.unlocked ? 0 : 1;
}

}  // namespace ps
