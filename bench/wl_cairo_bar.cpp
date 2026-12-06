// SPDX-License-Identifier: MIT
// PokeShell Phase-1 benchmark client. NOT shell code: it exists to put numbers on the rendering choice.
//
//   wl_cairo_bar --mode bar|island|panel|full [--text pango|cairo] [--anim-fps N] [--no-damage] [--devanagari]
//       Real Wayland client: wlr-layer-shell + wl_shm + fractional-scale-v1 + viewporter.
//       Idle = poll() with an infinite timeout and zero timers (unless --anim-fps is given).
//       Damage tracking: per-buffer "dirty" regions (buffer-age scheme), only the damaged rectangle is redrawn.
//         bar    : full-width 34 px strip anchored top (the always-resident surface)
//         island : 640x40 centred pill
//         panel  : 420x520 card; with --anim-fps >0 it runs a continuous 60 fps slide/fade (frame-callback driven)
//         full   : full-output transparent surface (what a Caelestia-style "drawer window" costs), empty input region
//       --anim-fps N (bar/island/full): sprite idle loop at N fps, timerfd-driven, damage = sprite rectangle only.
//
//   wl_cairo_bar --bench [--text pango|cairo] [--iters N]
//       Compositor-free frame-cost microbenchmarks on Cairo image surfaces; prints one JSON object per line.
//
// Protocol lines on stdout (parsed by measure.sh):  COMMIT <realtime_ns>   READY <realtime_ns>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include <csignal>

#include <poll.h>
#include <sys/mman.h>
#include <sys/signalfd.h>
#include <sys/timerfd.h>
#include <unistd.h>

#include <cairo/cairo.h>
#include <pango/pangocairo.h>
#include <wayland-client.h>

#include "fractional-scale-v1-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

static uint64_t ns_now(clockid_t c) {
  timespec ts;
  clock_gettime(c, &ts);
  return uint64_t(ts.tv_sec) * 1000000000ull + uint64_t(ts.tv_nsec);
}

struct Opts {
  std::string mode = "bar";
  std::string text = "pango";
  int anim_fps = 0;
  bool bench = false;
  bool devanagari = false;
  bool no_damage = false;  // redraw + damage the whole buffer every frame (what a toolkit without damage tracking does)
  int iters = 300;
};
static Opts g_opt;
static unsigned long g_commits = 0;  // dumped on SIGUSR1 so the harness can compute frames/s over its idle window

// ---------------------------------------------------------------------------------------------
// Geometry helpers
// ---------------------------------------------------------------------------------------------
struct Rect {
  int x = 0, y = 0, w = 0, h = 0;
  bool empty() const { return w <= 0 || h <= 0; }
  static Rect unite(const Rect& a, const Rect& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    int x0 = std::min(a.x, b.x), y0 = std::min(a.y, b.y);
    int x1 = std::max(a.x + a.w, b.x + b.w), y1 = std::max(a.y + a.h, b.y + b.h);
    return {x0, y0, x1 - x0, y1 - y0};
  }
};

static void rrect(cairo_t* cr, double x, double y, double w, double h, double r) {
  r = std::min(r, std::min(w, h) / 2);
  cairo_new_sub_path(cr);
  cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2, 0);
  cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI / 2);
  cairo_arc(cr, x + r, y + h - r, r, M_PI / 2, M_PI);
  cairo_arc(cr, x + r, y + r, r, M_PI, 3 * M_PI / 2);
  cairo_close_path(cr);
}

// ---------------------------------------------------------------------------------------------
// UI: a tiny immediate-mode scene that is representative of a bar and a control-centre card.
// Original placeholder art only (a green blob), no third-party sprites.
// ---------------------------------------------------------------------------------------------
class Ui {
 public:
  explicit Ui(bool use_pango) : pango_(use_pango) {
    fd_ = pango_font_description_from_string("Sans 10");
    fd_bold_ = pango_font_description_from_string("Sans Bold 11");
    for (int f = 0; f < 2; ++f) sprite_[f] = make_sprite(f);
  }
  ~Ui() {
    for (auto& kv : layouts_) g_object_unref(kv.second);
    for (auto* s : sprite_) cairo_surface_destroy(s);
    pango_font_description_free(fd_);
    pango_font_description_free(fd_bold_);
  }

  int sprite_frame = 0;
  int ws_active = 1;
  // Retained-tree behaviour: skip children whose bounds do not intersect the clip. With cull=false the clip still
  // limits rasterisation but every draw command is still issued (what immediate-mode redraw-with-clip costs).
  bool cull = true;

  int sprite_k(double scale) const { return std::max(1, int(std::floor(2.0 * scale + 0.5))); }

  // x,y,w,h are logical px; clip is device px.
  bool visible(const Rect* clip, double s, double x, double y, double w, double h) const {
    if (!clip || !cull) return true;
    const int rx = int(std::floor(x * s)) - 1, ry = int(std::floor(y * s)) - 1;
    const int rw = int(std::ceil(w * s)) + 2, rh = int(std::ceil(h * s)) + 2;
    return !(rx >= clip->x + clip->w || rx + rw <= clip->x || ry >= clip->y + clip->h || ry + rh <= clip->y);
  }

  // Sprite rectangle in device px (for damage).
  Rect sprite_rect_px(double scale, int bar_h) const {
    int k = sprite_k(scale);
    double sz = 12.0 * k;                       // device px
    double x = kSpriteX * scale, y = (bar_h * scale - sz) / 2.0;
    return {int(std::floor(x)) - 1, int(std::floor(y)) - 1, int(sz) + 2, int(sz) + 2};
  }

  // clip_px: device-space rectangle to redraw (nullptr = everything).
  void draw_bar(cairo_t* cr, double scale, int w, int h, bool island, bool full, const Rect* clip_px) {
    cairo_save(cr);
    if (clip_px) {
      cairo_rectangle(cr, clip_px->x, clip_px->y, clip_px->w, clip_px->h);
      cairo_clip(cr);
    }
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_scale(cr, scale, scale);

    if (full) {  // drawer-window frame: 2 px border around the whole output
      rrect(cr, 1, 1, w - 2, (full_h_ > 0 ? full_h_ : 1) - 2, 12);
      cairo_set_source_rgba(cr, 1, 1, 1, 0.06);
      cairo_set_line_width(cr, 2);
      cairo_stroke(cr);
    }
    const double r = island ? h / 2.0 : 0.0;
    rrect(cr, 0, 0, w, h, r);
    cairo_set_source_rgba(cr, 0.06, 0.08, 0.12, 0.88);
    cairo_fill_preserve(cr);
    cairo_set_source_rgba(cr, 1, 1, 1, 0.08);
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);

    for (int i = 0; i < 5; ++i) {  // "party slots"
      double x = 10 + i * 32;
      if (!visible(clip_px, scale, x, 5, 26, h - 10)) continue;
      rrect(cr, x, 5, 26, h - 10, 7);
      if (i == ws_active) cairo_set_source_rgba(cr, 1.0, 0.48, 0.27, 1);
      else cairo_set_source_rgba(cr, 1, 1, 1, 0.10);
      cairo_fill(cr);
      char num[2] = {char('1' + i), 0};
      double tw = text_width(cr, num, false);
      draw_text(cr, x + (26 - tw) / 2, h / 2.0, num, i == ws_active ? 0.06 : 0.9, i == ws_active ? 0.06 : 0.93,
                i == ws_active ? 0.06 : 0.97, 1, false);
    }
    if (visible(clip_px, scale, kSpriteX, 0, 12.0 * sprite_k(scale) / scale, h)) draw_sprite(cr, scale, h);

    std::string clock = "Thu 03 Dec  17:33";
    if (g_opt.devanagari) clock += "  \xe0\xa4\xa8\xe0\xa4\xae\xe0\xa4\xb8\xe0\xa5\x8d\xe0\xa4\xa4\xe0\xa5\x87";
    double cw = text_width(cr, clock, false);
    if (visible(clip_px, scale, (w - cw) / 2.0, 0, cw, h)) draw_text(cr, (w - cw) / 2.0, h / 2.0, clock, 0.91, 0.93, 0.97, 1, false);
    std::string right = "CPU 07%   BAT 87%   VOL 40%";
    double rw = text_width(cr, right, false);
    if (visible(clip_px, scale, w - rw - 14, 0, rw, h)) draw_text(cr, w - rw - 14, h / 2.0, right, 0.91, 0.93, 0.97, 1, false);
    cairo_restore(cr);
  }

  void draw_panel(cairo_t* cr, double scale, int w, int h) {
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_scale(cr, scale, scale);
    rrect(cr, 4, 4, w - 8, h - 8, 16);
    cairo_set_source_rgba(cr, 0.07, 0.09, 0.13, 0.92);
    cairo_fill_preserve(cr);
    cairo_set_source_rgba(cr, 1, 1, 1, 0.10);
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
    draw_text(cr, 20, 28, "Control Center", 0.95, 0.96, 1, 1, true);
    static const char* labels[12] = {"Wi-Fi", "Bluetooth", "Brightness", "Volume", "Night light", "Do not disturb",
                                     "Power profile", "Media", "Battery", "Display", "Keyboard", "Lock"};
    static const char* values[12] = {"HomeNet", "Off", "62%", "40%", "Off", "On",
                                     "Balanced", "Paused", "87%", "1920x1080", "us", "-"};
    static const double cols[6][3] = {{1.0, 0.48, 0.27}, {0.30, 0.65, 1.0}, {0.40, 0.80, 0.45},
                                      {1.0, 0.85, 0.25}, {0.75, 0.50, 1.0}, {0.50, 0.50, 0.58}};
    for (int i = 0; i < 12; ++i) {
      double y = 56 + i * 38;
      cairo_arc(cr, 34, y + 16, 11, 0, 2 * M_PI);
      cairo_set_source_rgba(cr, cols[i % 6][0], cols[i % 6][1], cols[i % 6][2], 1);
      cairo_fill(cr);
      draw_text(cr, 56, y + 16, labels[i], 0.91, 0.93, 0.97, 1, false);
      double vw = text_width(cr, values[i], false);
      draw_text(cr, w - 90 - vw, y + 16, values[i], 0.62, 0.66, 0.74, 1, false);
      bool on = (i % 3) != 1;
      rrect(cr, w - 70, y + 5, 44, 22, 11);
      if (on) cairo_set_source_rgba(cr, 1.0, 0.48, 0.27, 1);
      else cairo_set_source_rgba(cr, 1, 1, 1, 0.20);
      cairo_fill(cr);
      cairo_arc(cr, on ? w - 37 : w - 59, y + 16, 8, 0, 2 * M_PI);
      cairo_set_source_rgba(cr, 1, 1, 1, 1);
      cairo_fill(cr);
    }
    cairo_restore(cr);
  }

  void set_full_height(int h) { full_h_ = h; }

 private:
  static constexpr double kSpriteX = 10 + 5 * 32 + 6;

  static cairo_surface_t* make_sprite(int frame) {
    static const char* A[12] = {"....oooo....", "..oooooooo..", ".oooooooooo.", ".ooWKooWKoo.", ".oooooooooo.", ".ooooRRoooo.",
                                ".oooooooooo.", "..oooooooo..", "..o.oooo.o..", "..o..oo..o..", "............", "............"};
    static const char* B[12] = {"....oooo....", "..oooooooo..", ".oooooooooo.", ".oKKooKKooo.", ".oooooooooo.", ".ooooRRoooo.",
                                ".oooooooooo.", "..oooooooo..", ".o..oooo..o.", "....oooo....", "............", "............"};
    const char** rows = frame ? B : A;
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 12, 12);
    uint32_t* px = reinterpret_cast<uint32_t*>(cairo_image_surface_get_data(s));
    int stride = cairo_image_surface_get_stride(s) / 4;
    for (int y = 0; y < 12; ++y)
      for (int x = 0; x < 12; ++x) {
        uint32_t c = 0;
        switch (rows[y][x]) {
          case 'o': c = 0xff5aa469; break;
          case 'W': c = 0xfff4f4f4; break;
          case 'K': c = 0xff1a1a1a; break;
          case 'R': c = 0xffe06070; break;
          default: break;
        }
        px[y * stride + x] = c;
      }
    cairo_surface_mark_dirty(s);
    return s;
  }

  void draw_sprite(cairo_t* cr, double scale, int bar_h) {
    int k = sprite_k(scale);
    double logical = 12.0 * k / scale;  // integer device-pixel multiple => crisp nearest-neighbour pixels
    cairo_save(cr);
    cairo_translate(cr, kSpriteX, (bar_h - logical) / 2.0);
    cairo_scale(cr, double(k) / scale, double(k) / scale);
    cairo_set_source_surface(cr, sprite_[sprite_frame], 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
    cairo_paint(cr);
    cairo_restore(cr);
  }

  PangoLayout* layout_for(cairo_t* cr, const std::string& s, bool bold) {
    std::string key = (bold ? "B:" : "N:") + s;
    auto it = layouts_.find(key);
    if (it == layouts_.end()) {
      PangoLayout* l = pango_cairo_create_layout(cr);
      pango_layout_set_font_description(l, bold ? fd_bold_ : fd_);
      pango_layout_set_text(l, s.c_str(), -1);
      it = layouts_.emplace(key, l).first;
    }
    pango_cairo_update_layout(cr, it->second);
    return it->second;
  }

  double text_width(cairo_t* cr, const std::string& s, bool bold) {
    if (pango_) {
      int w, h;
      pango_layout_get_pixel_size(layout_for(cr, s, bold), &w, &h);
      return w;
    }
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 13);
    cairo_text_extents_t e;
    cairo_text_extents(cr, s.c_str(), &e);
    return e.x_advance;
  }

  void draw_text(cairo_t* cr, double x, double y_center, const std::string& s, double r, double g, double b, double a,
                 bool bold) {
    cairo_set_source_rgba(cr, r, g, b, a);
    if (pango_) {
      PangoLayout* l = layout_for(cr, s, bold);
      int w, h;
      pango_layout_get_pixel_size(l, &w, &h);
      cairo_move_to(cr, x, y_center - h / 2.0);
      pango_cairo_show_layout(cr, l);
    } else {
      cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
      cairo_set_font_size(cr, bold ? 14 : 13);
      cairo_font_extents_t fe;
      cairo_font_extents(cr, &fe);
      cairo_move_to(cr, x, y_center + (fe.ascent - fe.descent) / 2.0);
      cairo_show_text(cr, s.c_str());
    }
  }

  bool pango_;
  int full_h_ = 0;
  PangoFontDescription *fd_, *fd_bold_;
  std::unordered_map<std::string, PangoLayout*> layouts_;
  cairo_surface_t* sprite_[2];
};

static double ease_out_cubic(double p) { return 1.0 - std::pow(1.0 - p, 3.0); }

// Slide/fade a cached panel into dst (device px). Triangle wave, 1400 ms period: every frame changes,
// so this is a true worst-case "animating at the display rate" workload (no idle hold phase).
static void blit_panel(cairo_t* cr, cairo_surface_t* cache, double scale, double t_ms) {
  double ph = std::fmod(t_ms, 1400.0) / 1400.0;
  double tri = ph < 0.5 ? ph * 2.0 : (1.0 - ph) * 2.0;
  double e = ease_out_cubic(tri);
  cairo_save(cr);
  cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
  cairo_paint(cr);
  cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
  cairo_set_source_surface(cr, cache, std::round((1.0 - e) * 60.0 * scale), 0);
  cairo_paint_with_alpha(cr, e);
  cairo_restore(cr);
}

// ---------------------------------------------------------------------------------------------
// Compositor-free microbenchmarks
// ---------------------------------------------------------------------------------------------
struct Stat {
  double med = 0, p95 = 0, p99 = 0, mean = 0;
};
static Stat stats(std::vector<double> v) {
  std::sort(v.begin(), v.end());
  Stat s;
  double sum = 0;
  for (double x : v) sum += x;
  s.mean = sum / v.size();
  s.med = v[v.size() / 2];
  s.p95 = v[size_t(v.size() * 0.95)];
  s.p99 = v[std::min(v.size() - 1, size_t(v.size() * 0.99))];
  return s;
}

template <class F>
static void bench_case(const char* name, double scale, int pw, int ph, F&& fn) {
  for (int i = 0; i < 30; ++i) fn(i);
  std::vector<double> us;
  us.reserve(g_opt.iters);
  for (int i = 0; i < g_opt.iters; ++i) {
    uint64_t t0 = ns_now(CLOCK_MONOTONIC);
    fn(i);
    us.push_back((ns_now(CLOCK_MONOTONIC) - t0) / 1000.0);
  }
  Stat s = stats(us);
  std::printf(
      "{\"bench\":\"%s\",\"text\":\"%s\",\"scale\":%.2f,\"px\":\"%dx%d\",\"iters\":%d,\"median_us\":%.1f,"
      "\"p95_us\":%.1f,\"p99_us\":%.1f,\"mean_us\":%.1f,\"cpu_pct_at_60fps_median\":%.2f,"
      "\"cpu_pct_at_60fps_p95\":%.2f}\n",
      name, g_opt.text.c_str(), scale, pw, ph, g_opt.iters, s.med, s.p95, s.p99, s.mean, s.med * 60 / 1e4,
      s.p95 * 60 / 1e4);
  std::fflush(stdout);
}

static void box_blur(std::vector<uint8_t>& px, std::vector<uint8_t>& tmp, int w, int h, int stride, int r) {
  auto clampi = [](int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); };
  const int n = 2 * r + 1;
  for (int pass = 0; pass < 3; ++pass) {
    for (int y = 0; y < h; ++y) {  // horizontal
      const uint8_t* s = &px[size_t(y) * stride];
      uint8_t* d = &tmp[size_t(y) * stride];
      for (int c = 0; c < 4; ++c) {
        int sum = 0;
        for (int i = -r; i <= r; ++i) sum += s[clampi(i, 0, w - 1) * 4 + c];
        for (int x = 0; x < w; ++x) {
          d[x * 4 + c] = uint8_t(sum / n);
          sum += s[clampi(x + r + 1, 0, w - 1) * 4 + c] - s[clampi(x - r, 0, w - 1) * 4 + c];
        }
      }
    }
    for (int x = 0; x < w; ++x) {  // vertical
      for (int c = 0; c < 4; ++c) {
        int sum = 0;
        for (int i = -r; i <= r; ++i) sum += tmp[size_t(clampi(i, 0, h - 1)) * stride + x * 4 + c];
        for (int y = 0; y < h; ++y) {
          px[size_t(y) * stride + x * 4 + c] = uint8_t(sum / n);
          sum += tmp[size_t(clampi(y + r + 1, 0, h - 1)) * stride + x * 4 + c] -
                 tmp[size_t(clampi(y - r, 0, h - 1)) * stride + x * 4 + c];
        }
      }
    }
  }
}

static int run_bench() {
  Ui ui(g_opt.text == "pango");
  const double scales[] = {1.0, 1.25, 1.5};
  for (double s : scales) {
    {  // bar 1366x34, full redraw (what a naive "redraw everything" frame costs)
      int w = 1366, h = 34, pw = int(std::ceil(w * s)), ph = int(std::ceil(h * s));
      cairo_surface_t* dst = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
      bench_case("bar_full_redraw", s, pw, ph, [&](int) {
        cairo_t* cr = cairo_create(dst);
        ui.draw_bar(cr, s, w, h, false, false, nullptr);
        cairo_destroy(cr);
        cairo_surface_flush(dst);
      });
      Rect sr = ui.sprite_rect_px(s, h);
      ui.cull = false;  // clip only: every draw command is still issued
      bench_case("bar_sprite_clip_only_redraw", s, sr.w, sr.h, [&](int i) {
        ui.sprite_frame = i & 1;
        cairo_t* cr = cairo_create(dst);
        ui.draw_bar(cr, s, w, h, false, false, &sr);
        cairo_destroy(cr);
        cairo_surface_flush(dst);
      });
      ui.cull = true;  // clip + retained-tree culling: only widgets intersecting the damage are drawn
      bench_case("bar_sprite_damage_cull_redraw", s, sr.w, sr.h, [&](int i) {
        ui.sprite_frame = i & 1;
        cairo_t* cr = cairo_create(dst);
        ui.draw_bar(cr, s, w, h, false, false, &sr);
        cairo_destroy(cr);
        cairo_surface_flush(dst);
      });
      cairo_surface_destroy(dst);
    }
    {  // panel 420x520
      int w = 420, h = 520, pw = int(std::ceil(w * s)), ph = int(std::ceil(h * s));
      cairo_surface_t* dst = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
      cairo_surface_t* cache = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
      {
        cairo_t* cr = cairo_create(cache);
        ui.draw_panel(cr, s, w, h);
        cairo_destroy(cr);
      }
      bench_case("panel_full_redraw", s, pw, ph, [&](int) {
        cairo_t* cr = cairo_create(dst);
        ui.draw_panel(cr, s, w, h);
        cairo_destroy(cr);
        cairo_surface_flush(dst);
      });
      bench_case("panel_slide_blit_cached", s, pw, ph, [&](int i) {
        cairo_t* cr = cairo_create(dst);
        blit_panel(cr, cache, s, (i * 16.6667));
        cairo_destroy(cr);
        cairo_surface_flush(dst);
      });
      int stride = cairo_image_surface_get_stride(dst);
      std::vector<uint8_t> px(size_t(stride) * ph), tmp(size_t(stride) * ph);
      cairo_surface_flush(cache);
      std::memcpy(px.data(), cairo_image_surface_get_data(cache), px.size());
      int radius = int(std::lround(8 * s));
      bench_case("panel_cpu_box_blur_3pass_r8", s, pw, ph, [&](int) { box_blur(px, tmp, pw, ph, stride, radius); });
      cairo_surface_destroy(dst);
      cairo_surface_destroy(cache);
    }
  }
  {  // full-output surface repaint (physical px, independent of scale)
    int pw = 1920, ph = 1080;
    cairo_surface_t* dst = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
    ui.set_full_height(ph);
    bench_case("fullscreen_surface_repaint", 1.0, pw, ph, [&](int) {
      cairo_t* cr = cairo_create(dst);
      ui.draw_bar(cr, 1.0, pw, 34, false, true, nullptr);
      cairo_destroy(cr);
      cairo_surface_flush(dst);
    });
    Rect sr = ui.sprite_rect_px(1.0, 34);
    bench_case("fullscreen_surface_sprite_damage_cull", 1.0, sr.w, sr.h, [&](int i) {
      ui.sprite_frame = i & 1;
      cairo_t* cr = cairo_create(dst);
      ui.draw_bar(cr, 1.0, pw, 34, false, true, &sr);
      cairo_destroy(cr);
      cairo_surface_flush(dst);
    });
    cairo_surface_destroy(dst);
  }
  return 0;
}

// ---------------------------------------------------------------------------------------------
// Wayland client
// ---------------------------------------------------------------------------------------------
struct Buffer {
  wl_buffer* wl = nullptr;
  uint8_t* data = nullptr;
  bool busy = false;
  Rect dirty;
  cairo_surface_t* cs = nullptr;
};

struct App {
  wl_display* dpy = nullptr;
  wl_registry* reg = nullptr;
  wl_compositor* comp = nullptr;
  wl_shm* shm = nullptr;
  zwlr_layer_shell_v1* ls = nullptr;
  wp_viewporter* vpm = nullptr;
  wp_fractional_scale_manager_v1* fsm = nullptr;
  wl_surface* surf = nullptr;
  zwlr_layer_surface_v1* lsurf = nullptr;
  wp_viewport* vp = nullptr;
  wp_fractional_scale_v1* fs = nullptr;
  wl_callback* frame_cb = nullptr;

  int req_w = 0, req_h = 0;  // logical size we ask for
  int lw = 0, lh = 0;        // logical size configured
  uint32_t scale120 = 120;
  int pw = 0, ph = 0, stride = 0;
  uint8_t* pool_map = nullptr;
  size_t pool_bytes = 0;
  Buffer buf[2];

  bool configured = false, redraw_pending = false, ready_printed = false, first_commit = false;
  bool continuous = false, island = false, full = false, panel = false;
  Rect pending;
  int tfd = -1;
  cairo_surface_t* panel_cache = nullptr;
  uint64_t t_start = 0;
  Ui* ui = nullptr;
};
static App* g_app = nullptr;

static double scale_of(const App* a) { return a->scale120 / 120.0; }

static void paint(App* a);

static void buf_release(void* d, wl_buffer*) {
  static_cast<Buffer*>(d)->busy = false;
  if (g_app && g_app->redraw_pending) paint(g_app);
}
static const wl_buffer_listener buffer_listener = {buf_release};

static void realloc_buffers(App* a) {
  const double s = scale_of(a);
  a->pw = int(std::lround(a->lw * s));
  a->ph = int(std::lround(a->lh * s));
  a->stride = a->pw * 4;
  const size_t bytes = size_t(a->stride) * a->ph;
  for (auto& b : a->buf) {
    if (b.cs) cairo_surface_destroy(b.cs);
    if (b.wl) wl_buffer_destroy(b.wl);
    b = Buffer{};
  }
  if (a->pool_map) munmap(a->pool_map, a->pool_bytes);
  if (a->panel_cache) {
    cairo_surface_destroy(a->panel_cache);
    a->panel_cache = nullptr;
  }
  int fd = memfd_create("pokebench", MFD_CLOEXEC);
  if (fd < 0 || ftruncate(fd, off_t(bytes * 2)) < 0) {
    std::perror("memfd");
    std::exit(3);
  }
  a->pool_bytes = bytes * 2;
  a->pool_map = static_cast<uint8_t*>(mmap(nullptr, a->pool_bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0));
  wl_shm_pool* pool = wl_shm_create_pool(a->shm, fd, int(a->pool_bytes));
  for (int i = 0; i < 2; ++i) {
    Buffer& b = a->buf[i];
    b.data = a->pool_map + size_t(i) * bytes;
    b.wl = wl_shm_pool_create_buffer(pool, int(size_t(i) * bytes), a->pw, a->ph, a->stride, WL_SHM_FORMAT_ARGB8888);
    wl_buffer_add_listener(b.wl, &buffer_listener, &b);
    b.cs = cairo_image_surface_create_for_data(b.data, CAIRO_FORMAT_ARGB32, a->pw, a->ph, a->stride);
    b.dirty = {0, 0, a->pw, a->ph};
  }
  wl_shm_pool_destroy(pool);  // memory stays alive while buffers exist
  close(fd);
  if (a->vp) wp_viewport_set_destination(a->vp, a->lw, a->lh);
  std::printf("BUF %dx%d x2 = %.2f MB (scale %.2f)\n", a->pw, a->ph, bytes * 2 / 1048576.0, s);
  std::fflush(stdout);
}

static void render(App* a, cairo_t* cr, const Rect* redraw) {
  const double s = scale_of(a);
  if (a->panel) {
    if (!a->panel_cache) {
      a->panel_cache = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, a->pw, a->ph);
      cairo_t* c2 = cairo_create(a->panel_cache);
      a->ui->draw_panel(c2, s, a->lw, a->lh);
      cairo_destroy(c2);
    }
    blit_panel(cr, a->panel_cache, s, (ns_now(CLOCK_MONOTONIC) - a->t_start) / 1e6);
  } else {
    if (a->full) a->ui->set_full_height(a->lh);
    a->ui->draw_bar(cr, s, a->lw, a->full ? 34 : a->lh, a->island, a->full, redraw);
  }
}

static void frame_done(void* d, wl_callback* cb, uint32_t);
static const wl_callback_listener frame_listener = {frame_done};

static void paint(App* a) {
  if (!a->configured || a->frame_cb) {
    a->redraw_pending = true;
    return;
  }
  Buffer* b = nullptr;
  for (auto& x : a->buf)
    if (!x.busy) {
      b = &x;
      break;
    }
  if (!b) {
    a->redraw_pending = true;
    return;
  }
  a->redraw_pending = false;
  Rect dmg = a->pending;
  a->pending = {};
  if (dmg.empty()) return;
  for (auto& x : a->buf) x.dirty = Rect::unite(x.dirty, dmg);
  Rect redraw = g_opt.no_damage ? Rect{0, 0, a->pw, a->ph} : b->dirty;
  b->dirty = {};
  cairo_t* cr = cairo_create(b->cs);
  render(a, cr, a->panel ? nullptr : &redraw);
  cairo_destroy(cr);
  cairo_surface_flush(b->cs);
  wl_surface_attach(a->surf, b->wl, 0, 0);
  wl_surface_damage_buffer(a->surf, dmg.x, dmg.y, dmg.w, dmg.h);
  a->frame_cb = wl_surface_frame(a->surf);
  wl_callback_add_listener(a->frame_cb, &frame_listener, a);
  wl_surface_commit(a->surf);
  b->busy = true;
  ++g_commits;
  if (!a->first_commit) {
    a->first_commit = true;
    std::printf("COMMIT %llu\n", (unsigned long long)ns_now(CLOCK_REALTIME));
    std::fflush(stdout);
  }
}

static void frame_done(void* d, wl_callback* cb, uint32_t) {
  App* a = static_cast<App*>(d);
  wl_callback_destroy(cb);
  a->frame_cb = nullptr;
  if (!a->ready_printed) {
    a->ready_printed = true;
    std::printf("READY %llu\n", (unsigned long long)ns_now(CLOCK_REALTIME));
    std::fflush(stdout);
  }
  if (a->continuous) a->pending = {0, 0, a->pw, a->ph};
  if (a->continuous || a->redraw_pending) paint(a);
}

static void ls_configure(void*, zwlr_layer_surface_v1* s, uint32_t serial, uint32_t w, uint32_t h) {
  App* a = g_app;
  zwlr_layer_surface_v1_ack_configure(s, serial);
  int nw = w ? int(w) : a->req_w, nh = h ? int(h) : a->req_h;
  bool changed = (nw != a->lw || nh != a->lh) || !a->buf[0].wl;
  a->lw = nw;
  a->lh = nh;
  a->configured = true;
  if (changed) {
    realloc_buffers(a);
    a->pending = {0, 0, a->pw, a->ph};
    paint(a);
  }
}
static void ls_closed(void*, zwlr_layer_surface_v1*) { std::exit(0); }
static const zwlr_layer_surface_v1_listener ls_listener = {ls_configure, ls_closed};

static void fs_preferred(void*, wp_fractional_scale_v1*, uint32_t scale) {
  App* a = g_app;
  std::printf("SCALE %u\n", scale);
  std::fflush(stdout);
  if (scale == a->scale120) return;
  a->scale120 = scale;
  if (a->configured) {
    realloc_buffers(a);
    a->pending = {0, 0, a->pw, a->ph};
    paint(a);
  }
}
static const wp_fractional_scale_v1_listener fs_listener = {fs_preferred};

static void reg_global(void*, wl_registry* r, uint32_t name, const char* iface, uint32_t ver) {
  App* a = g_app;
  if (!std::strcmp(iface, wl_compositor_interface.name))
    a->comp = static_cast<wl_compositor*>(wl_registry_bind(r, name, &wl_compositor_interface, std::min(ver, 4u)));
  else if (!std::strcmp(iface, wl_shm_interface.name))
    a->shm = static_cast<wl_shm*>(wl_registry_bind(r, name, &wl_shm_interface, 1));
  else if (!std::strcmp(iface, zwlr_layer_shell_v1_interface.name))
    a->ls = static_cast<zwlr_layer_shell_v1*>(wl_registry_bind(r, name, &zwlr_layer_shell_v1_interface, std::min(ver, 4u)));
  else if (!std::strcmp(iface, wp_viewporter_interface.name))
    a->vpm = static_cast<wp_viewporter*>(wl_registry_bind(r, name, &wp_viewporter_interface, 1));
  else if (!std::strcmp(iface, wp_fractional_scale_manager_v1_interface.name))
    a->fsm = static_cast<wp_fractional_scale_manager_v1*>(
        wl_registry_bind(r, name, &wp_fractional_scale_manager_v1_interface, 1));
}
static void reg_remove(void*, wl_registry*, uint32_t) {}
static const wl_registry_listener reg_listener = {reg_global, reg_remove};

static void sprite_tick(App* a) {
  a->ui->sprite_frame ^= 1;
  Rect r = g_opt.no_damage ? Rect{0, 0, a->pw, a->ph} : a->ui->sprite_rect_px(scale_of(a), a->full ? 34 : a->lh);
  a->pending = Rect::unite(a->pending, r);
  paint(a);
}

static int run_client() {
  App a;
  g_app = &a;
  a.t_start = ns_now(CLOCK_MONOTONIC);
  a.ui = new Ui(g_opt.text == "pango");
  a.dpy = wl_display_connect(nullptr);
  if (!a.dpy) {
    std::fprintf(stderr, "wl_display_connect failed (WAYLAND_DISPLAY=%s)\n", getenv("WAYLAND_DISPLAY") ? getenv("WAYLAND_DISPLAY") : "unset");
    return 2;
  }
  a.reg = wl_display_get_registry(a.dpy);
  wl_registry_add_listener(a.reg, &reg_listener, &a);
  wl_display_roundtrip(a.dpy);
  if (!a.comp || !a.shm || !a.ls) {
    std::fprintf(stderr, "missing globals: compositor=%d shm=%d layer-shell=%d\n", !!a.comp, !!a.shm, !!a.ls);
    return 2;
  }
  std::printf("GLOBALS viewporter=%d fractional-scale=%d\n", !!a.vpm, !!a.fsm);

  const std::string& m = g_opt.mode;
  a.island = (m == "island");
  a.full = (m == "full");
  a.panel = (m == "panel");
  uint32_t anchor = 0;
  int margin_top = 0, margin_left = 0, excl = 0;
  if (m == "bar") {
    anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    a.req_w = 0;
    a.req_h = 34;
    excl = 34;
  } else if (m == "island") {
    anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP;
    a.req_w = 640;
    a.req_h = 40;
    margin_top = 8;
  } else if (m == "panel") {
    anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
    a.req_w = 420;
    a.req_h = 520;
    margin_top = 8;
    margin_left = 8;
  } else if (m == "full") {
    anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
             ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    a.req_w = 0;
    a.req_h = 0;
    excl = -1;
  } else {
    std::fprintf(stderr, "unknown --mode %s\n", m.c_str());
    return 2;
  }
  a.continuous = a.panel && g_opt.anim_fps > 0;

  a.surf = wl_compositor_create_surface(a.comp);
  std::string ns = "pokeshell-bench-" + m;
  a.lsurf = zwlr_layer_shell_v1_get_layer_surface(a.ls, a.surf, nullptr, ZWLR_LAYER_SHELL_V1_LAYER_TOP, ns.c_str());
  zwlr_layer_surface_v1_set_size(a.lsurf, a.req_w, a.req_h);
  zwlr_layer_surface_v1_set_anchor(a.lsurf, anchor);
  zwlr_layer_surface_v1_set_exclusive_zone(a.lsurf, excl);
  zwlr_layer_surface_v1_set_margin(a.lsurf, margin_top, 0, 0, margin_left);
  zwlr_layer_surface_v1_set_keyboard_interactivity(a.lsurf, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
  zwlr_layer_surface_v1_add_listener(a.lsurf, &ls_listener, &a);
  if (a.full) {  // click-through
    wl_region* r = wl_compositor_create_region(a.comp);
    wl_surface_set_input_region(a.surf, r);
    wl_region_destroy(r);
  }
  if (a.vpm) a.vp = wp_viewporter_get_viewport(a.vpm, a.surf);
  if (a.vpm && a.fsm) {
    a.fs = wp_fractional_scale_manager_v1_get_fractional_scale(a.fsm, a.surf);
    wp_fractional_scale_v1_add_listener(a.fs, &fs_listener, &a);
  }
  wl_surface_commit(a.surf);

  if (g_opt.anim_fps > 0 && !a.panel) {
    a.tfd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    long ns_int = 1000000000L / g_opt.anim_fps;
    itimerspec its{{ns_int / 1000000000L, ns_int % 1000000000L}, {ns_int / 1000000000L, ns_int % 1000000000L}};
    timerfd_settime(a.tfd, 0, &its, nullptr);
  }

  // Signals via signalfd: the same mechanism the real daemon will use (no async-signal-safety traps).
  sigset_t sigs;
  sigemptyset(&sigs);
  sigaddset(&sigs, SIGUSR1);
  sigaddset(&sigs, SIGTERM);
  sigaddset(&sigs, SIGINT);
  sigprocmask(SIG_BLOCK, &sigs, nullptr);
  const int sfd = signalfd(-1, &sigs, SFD_CLOEXEC | SFD_NONBLOCK);

  for (;;) {
    while (wl_display_prepare_read(a.dpy) != 0) wl_display_dispatch_pending(a.dpy);
    int fr = wl_display_flush(a.dpy);
    if (fr < 0 && errno != EAGAIN) {
      std::perror("wl_display_flush");
      return 1;
    }
    pollfd fds[3];
    fds[0] = {wl_display_get_fd(a.dpy), short(POLLIN | (fr < 0 ? POLLOUT : 0)), 0};
    fds[1] = {sfd, POLLIN, 0};
    int n = 2;
    int tidx = -1;
    if (a.tfd >= 0) {
      tidx = n;
      fds[n++] = {a.tfd, POLLIN, 0};
    }
    int pr = poll(fds, nfds_t(n), -1);  // infinite timeout: idle == asleep
    if (pr < 0) {
      wl_display_cancel_read(a.dpy);
      if (errno == EINTR) continue;
      break;
    }
    if (fds[0].revents & POLLIN) {
      if (wl_display_read_events(a.dpy) < 0) break;
    } else {
      wl_display_cancel_read(a.dpy);
    }
    if (wl_display_dispatch_pending(a.dpy) < 0) break;
    if (fds[1].revents & POLLIN) {
      signalfd_siginfo si;
      while (read(sfd, &si, sizeof si) == ssize_t(sizeof si)) {
        if (si.ssi_signo == SIGUSR1) {
          std::printf("COMMITS %lu\n", g_commits);
          std::fflush(stdout);
        } else {
          return 0;  // SIGTERM / SIGINT
        }
      }
    }
    if (tidx >= 0 && (fds[tidx].revents & POLLIN)) {
      uint64_t e;
      if (read(a.tfd, &e, sizeof e) > 0) sprite_tick(&a);
    }
  }
  return 0;
}

int main(int argc, char** argv) {
  for (int i = 1; i < argc; ++i) {
    std::string k = argv[i];
    auto val = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if (k == "--mode") g_opt.mode = val();
    else if (k == "--text") g_opt.text = val();
    else if (k == "--anim-fps") g_opt.anim_fps = std::atoi(val().c_str());
    else if (k == "--iters") g_opt.iters = std::atoi(val().c_str());
    else if (k == "--bench") g_opt.bench = true;
    else if (k == "--devanagari") g_opt.devanagari = true;
    else if (k == "--no-damage") g_opt.no_damage = true;
    else {
      std::fprintf(stderr, "unknown option %s\n", k.c_str());
      return 2;
    }
  }
  return g_opt.bench ? run_bench() : run_client();
}
