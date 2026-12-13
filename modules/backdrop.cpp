// SPDX-License-Identifier: MIT
#include "modules/backdrop.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "modules/shell.hpp"
#include "modules/wallpaper.hpp"
#include "ui/surface.hpp"
#include "ui/widget.hpp"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

namespace ps {

namespace {
// Separable box blur on premultiplied ARGB32 (3 passes ~ gaussian). Runs once per cache build, never per frame.
void box_blur(cairo_surface_t* s, int radius) {
  if (radius < 1) return;
  cairo_surface_flush(s);
  const int w = cairo_image_surface_get_width(s), h = cairo_image_surface_get_height(s);
  const int stride = cairo_image_surface_get_stride(s);
  uint8_t* d = cairo_image_surface_get_data(s);
  std::vector<uint8_t> tmp(size_t(std::max(w, h)) * 4);
  auto pass = [&](bool horiz) {
    const int n = horiz ? w : h, lines = horiz ? h : w;
    const int r = std::min(radius, std::max(1, n / 2 - 1));
    for (int l = 0; l < lines; ++l) {
      auto px = [&](int i) { return horiz ? d + size_t(l) * stride + size_t(i) * 4 : d + size_t(i) * stride + size_t(l) * 4; };
      int sum[4] = {0, 0, 0, 0};
      for (int i = -r; i <= r; ++i) {
        const uint8_t* p = px(std::clamp(i, 0, n - 1));
        for (int c = 0; c < 4; ++c) sum[c] += p[c];
      }
      const int div = 2 * r + 1;
      for (int i = 0; i < n; ++i) {
        for (int c = 0; c < 4; ++c) tmp[size_t(i) * 4 + c] = uint8_t(sum[c] / div);
        const uint8_t* add = px(std::min(i + r + 1, n - 1));
        const uint8_t* sub = px(std::max(i - r, 0));
        for (int c = 0; c < 4; ++c) sum[c] += add[c] - sub[c];
      }
      for (int i = 0; i < n; ++i) std::memcpy(px(i), &tmp[size_t(i) * 4], 4);
    }
  };
  for (int k = 0; k < 3; ++k) pass(true), pass(false);
  cairo_surface_mark_dirty(s);
}
}  // namespace

struct BackdropW : Widget {
  Backdrop* b = nullptr;
  Size measure(Painter&) override { return {0, 0}; }
  void draw_self(Painter& p) override {
    if (!b || !b->img_) return;
    const double iw = cairo_image_surface_get_width(b->img_), ih = cairo_image_surface_get_height(b->img_);
    cairo_save(p.cr);
    cairo_scale(p.cr, rect.w / iw, rect.h / ih);
    cairo_set_source_surface(p.cr, b->img_, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(p.cr), CAIRO_FILTER_BILINEAR);
    cairo_set_operator(p.cr, CAIRO_OPERATOR_SOURCE);
    cairo_paint(p.cr);
    cairo_restore(p.cr);
  }
};

Backdrop::~Backdrop() {
  if (img_) cairo_surface_destroy(img_);
}

std::string Backdrop::cache_key() const {
  const Config& c = sh_.cfg;
  std::string wp = !c.wallpaper.empty() ? c.wallpaper : sh_.theme.wallpaper;
  Output* o = sh_.dpy.outputs.empty() ? nullptr : sh_.dpy.outputs.front().get();
  char b[160];
  std::snprintf(b, sizeof b, "|%d|%d|%d|%d|%d|%d|%.3f%.3f%.3f", c.backdrop_blur, c.backdrop_dim, c.backdrop_tint, c.wallpaper_enabled ? 1 : 0,
                o ? o->logical_w() : 0, o ? o->px_h / std::max(1, o->scale) : 0, double(sh_.theme.accent.r), double(sh_.theme.accent.g),
                double(sh_.theme.accent.b));
  return wp + b;
}

void Backdrop::invalidate() {
  key_.clear();
  if (img_) cairo_surface_destroy(img_), img_ = nullptr;
  if (surf_ && !hiding_) {
    ensure_cache();
    surf_->damage_all();
  }
}

void Backdrop::ensure_cache() {
  const std::string key = cache_key();
  if (img_ && key == key_) return;
  if (img_) cairo_surface_destroy(img_), img_ = nullptr;
  key_ = key;
  Output* o = sh_.dpy.outputs.empty() ? nullptr : sh_.dpy.outputs.front().get();
  const int lw = o ? std::max(320, o->logical_w()) : 1280, lh = o ? std::max(200, o->px_h / std::max(1, o->scale)) : 720;
  const Config& c = sh_.cfg;
  const int blur = std::clamp(c.backdrop_blur, 0, 100), dim = std::clamp(c.backdrop_dim, 0, 100), tint = std::clamp(c.backdrop_tint, 0, 100);
  const int div = blur > 0 ? 4 : 1;  // blurred output is low-frequency anyway; the GPU upscales it for free
  const int w = std::max(1, lw / div), h = std::max(1, lh / div);
  img_ = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
  cairo_t* cr = cairo_create(img_);
  bool drew = false;
  if (c.wallpaper_enabled) {
    std::string path = !c.wallpaper.empty() ? expand_home(c.wallpaper) : sh_.theme.wallpaper;
    if (cairo_surface_t* src = path.empty() ? nullptr : load_image(path)) {
      const double iw = cairo_image_surface_get_width(src), ih = cairo_image_surface_get_height(src);
      const double k = std::max(w / iw, h / ih);  // "cover", same as the wallpaper layer
      cairo_translate(cr, (w - iw * k) / 2, (h - ih * k) / 2);
      cairo_scale(cr, k, k);
      cairo_set_source_surface(cr, src, 0, 0);
      cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BILINEAR);
      cairo_paint(cr);
      cairo_identity_matrix(cr);
      cairo_surface_destroy(src);  // the full-size decode is transient
      drew = true;
    } else {
      const Theme& th = sh_.theme;
      cairo_pattern_t* g = cairo_pattern_create_linear(0, 0, 0, h);
      Color a = th.surface.mix(th.bg, 0.5f), bcol = th.accent.mix(th.surface, 0.85f);
      cairo_pattern_add_color_stop_rgb(g, 0, a.r, a.g, a.b);
      cairo_pattern_add_color_stop_rgb(g, 1, bcol.r, bcol.g, bcol.b);
      cairo_set_source(cr, g);
      cairo_paint(cr);
      cairo_pattern_destroy(g);
      drew = true;
    }
  }
  cairo_destroy(cr);
  if (drew && blur > 0) box_blur(img_, int(std::lround(blur / 100.0 * 24 / (4.0 / div))));  // 0..24 px at 1/4 res (~96 px real)
  cr = cairo_create(img_);
  if (drew && tint > 0) {
    const Color& a = sh_.theme.accent;
    cairo_set_source_rgba(cr, a.r, a.g, a.b, tint / 100.0 * 0.45);
    cairo_paint(cr);
  }
  if (dim > 0) {
    cairo_set_source_rgba(cr, 0.03, 0.05, 0.06, dim / 100.0 * 0.85);  // charcoal, not pure black
    cairo_paint(cr);
  }
  cairo_destroy(cr);
  cairo_surface_flush(img_);
}

void Backdrop::show() {
  if (surf_ && hiding_) {  // re-opened during the fade-out: keep the same surface
    sh_.unfade(surf_.get());
    hiding_ = false;
    ++gen_;
    ensure_cache();
    surf_->damage_all();
    sh_.fade(surf_.get(), true);
    return;
  }
  if (surf_) return;
  ensure_cache();
  Output* out = sh_.dpy.outputs.empty() ? nullptr : sh_.dpy.outputs.front().get();
  surf_ = std::make_unique<Surface>(sh_.dpy, &sh_.theme);
  auto root = std::make_unique<BackdropW>();
  root->b = this;
  surf_->set_root(std::move(root));
  SurfaceSpec s;
  s.ns = "pokeshell-backdrop";
  s.layer = ZWLR_LAYER_SHELL_V1_LAYER_TOP;
  s.anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
             ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
  s.exclusive = -1;  // cover the bar too; do not push other surfaces around
  s.output = out;
  surf_->on_raw_pointer = [this](const PtrEvent& e) {
    if (e.type == PtrEvent::Press && !hiding_) sh_.loop.defer([this] { sh_.close_active_overlay(); });
  };
  surf_->create(s);
  sh_.fade(surf_.get(), true);
}

void Backdrop::hide() {
  if (!surf_ || hiding_) return;
  hiding_ = true;
  const uint64_t g = ++gen_;
  sh_.fade(surf_.get(), false, [this, g] {
    sh_.loop.defer([this, g] {
      if (g != gen_ || !hiding_) return;  // shown again meanwhile
      sh_.unfade(surf_.get());
      surf_.reset();
      hiding_ = false;
    });
  });
}

}  // namespace ps
