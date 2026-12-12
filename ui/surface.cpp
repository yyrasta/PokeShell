// SPDX-License-Identifier: MIT
#include "ui/surface.hpp"

#include <sys/mman.h>
#include <unistd.h>

#include <cmath>
#include <cstring>

#include "ext-background-effect-v1-client-protocol.h"
#include "ext-session-lock-v1-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "single-pixel-buffer-v1-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

namespace ps {

struct SurfaceCb {
  static void configure(void* d, zwlr_layer_surface_v1* s, uint32_t serial, uint32_t w, uint32_t h) {
    auto* sf = static_cast<Surface*>(d);
    zwlr_layer_surface_v1_ack_configure(s, serial);
    sf->apply_configure(w ? int(w) : sf->req_w_, h ? int(h) : sf->req_h_);
  }
  static void lock_configure(void* d, ext_session_lock_surface_v1* s, uint32_t serial, uint32_t w, uint32_t h) {
    auto* sf = static_cast<Surface*>(d);
    ext_session_lock_surface_v1_ack_configure(s, serial);
    sf->apply_configure(int(w), int(h));
  }
  static void closed(void* d, zwlr_layer_surface_v1*) {
    auto* sf = static_cast<Surface*>(d);
    auto cb = sf->on_closed;
    sf->destroy();
    if (cb) cb();
  }
  static void pref_scale(void* d, wp_fractional_scale_v1*, uint32_t scale) { static_cast<Surface*>(d)->update_scale(scale); }
  static void frame_done(void* d, wl_callback* cb, uint32_t) {
    auto* sf = static_cast<Surface*>(d);
    wl_callback_destroy(cb);
    sf->frame_cb_ = nullptr;
    if (sf->redraw_waiting_) sf->schedule_paint();
  }
  static void buf_release(void* d, wl_buffer*) {
    auto* b = static_cast<Surface::Buf*>(d);
    b->busy = false;
  }
  static void sf_enter(void* d, wl_surface*, wl_output* out) {
    auto* sf = static_cast<Surface*>(d);
    if (sf->dpy.fractional) return;  // fractional scale event is authoritative
    if (Output* o = sf->dpy.output_of(out)) sf->update_scale(uint32_t(o->scale) * 120);
  }
  static void sf_leave(void*, wl_surface*, wl_output*) {}
};

static const ext_session_lock_surface_v1_listener kLockSurfListener = {SurfaceCb::lock_configure};
static const zwlr_layer_surface_v1_listener kLsListener = {SurfaceCb::configure, SurfaceCb::closed};
static const wp_fractional_scale_v1_listener kFsListener = {SurfaceCb::pref_scale};
static const wl_callback_listener kFrameListener = {SurfaceCb::frame_done};
static const wl_buffer_listener kBufListener = {SurfaceCb::buf_release};
static const wl_surface_listener kSurfListener = {SurfaceCb::sf_enter, SurfaceCb::sf_leave, nullptr, nullptr};

void Surface::apply_configure(int nw, int nh) {
  bool changed = nw != lw_ || nh != lh_ || !buf_[0].wl;
  lw_ = nw;
  lh_ = nh;
  bool first = !configured_;
  configured_ = true;
  if (spec_.pixel_catcher) {
    if (vp_) wp_viewport_set_destination(vp_, nw, nh);
    if (!buf_[0].wl) {
    wl_buffer* b = wp_single_pixel_buffer_manager_v1_create_u32_rgba_buffer(dpy.single_pixel, 0, 0, 0, spec_.catcher_alpha);
    wl_surface_attach(surf_, b, 0, 0);
    wl_surface_damage_buffer(surf_, 0, 0, 1, 1);
    wl_surface_commit(surf_);
    buf_[0].wl = b;  // marks "attached"; destroyed with the surface
    dpy.flush();
    }
    return;
  }
  if (changed) {
    realloc_buffers();
    layout_now();
    damage_all();
  }
  if (first && on_mapped) on_mapped();
}

Surface::~Surface() { destroy(); }

bool Surface::create(const SurfaceSpec& spec) {
  if (alive()) destroy();
  spec_ = spec;
  *alive_ = true;
  if (spec_.fit_w || spec_.fit_h) {
    if (!root_) return false;
    Size m = root_->measure(null_painter());
    if (spec_.fit_w) spec_.w = int(std::ceil(m.w));
    if (spec_.fit_h) spec_.h = int(std::ceil(m.h));
  }
  req_w_ = spec_.w;
  req_h_ = spec_.h;
  surf_ = wl_compositor_create_surface(dpy.compositor);
  dpy.register_surface(surf_, this);
  wl_surface_add_listener(surf_, &kSurfListener, this);
  lsurf_ = zwlr_layer_shell_v1_get_layer_surface(dpy.layer_shell, surf_, spec_.output ? spec_.output->wl : nullptr, spec_.layer,
                                                 spec_.ns.c_str());
  zwlr_layer_surface_v1_set_size(lsurf_, uint32_t(spec_.w), uint32_t(spec_.h));
  zwlr_layer_surface_v1_set_anchor(lsurf_, spec_.anchor);
  zwlr_layer_surface_v1_set_exclusive_zone(lsurf_, spec_.exclusive);
  zwlr_layer_surface_v1_set_margin(lsurf_, spec_.margin[0], spec_.margin[1], spec_.margin[2], spec_.margin[3]);
  zwlr_layer_surface_v1_set_keyboard_interactivity(lsurf_, uint32_t(spec_.keyboard));
  zwlr_layer_surface_v1_add_listener(lsurf_, &kLsListener, this);
  if (dpy.viewporter) vp_ = wp_viewporter_get_viewport(dpy.viewporter, surf_);
  if (dpy.viewporter && dpy.fractional) {
    fs_ = wp_fractional_scale_manager_v1_get_fractional_scale(dpy.fractional, surf_);
    wp_fractional_scale_v1_add_listener(fs_, &kFsListener, this);
  }
  if (spec_.output && !dpy.fractional) scale120_ = uint32_t(spec_.output->scale) * 120;
  if (spec_.pixel_catcher && !dpy.single_pixel) {
    destroy();
    return false;
  }
  if (root_) root_->attach(this);
  wl_surface_commit(surf_);
  dpy.flush();
  return true;
}

bool Surface::create_lock(ext_session_lock_v1* lock, Output* out) {
  if (alive()) destroy();
  spec_ = SurfaceSpec{};
  spec_.output = out;
  *alive_ = true;
  surf_ = wl_compositor_create_surface(dpy.compositor);
  dpy.register_surface(surf_, this);
  wl_surface_add_listener(surf_, &kSurfListener, this);
  lock_surf_ = ext_session_lock_v1_get_lock_surface(lock, surf_, out->wl);
  ext_session_lock_surface_v1_add_listener(lock_surf_, &kLockSurfListener, this);
  // Lock surfaces use plain integer buffer scaling: the simplest, best-tested path for a security-critical surface.
  scale120_ = uint32_t(std::max(1, out->scale)) * 120;
  if (root_) root_->attach(this);
  // No initial commit: a lock surface must never be committed with a null buffer (protocol error).
  // The compositor sends configure on its own; the first commit carries the buffer after ack_configure.
  dpy.flush();
  return true;
}

void Surface::destroy() {
  *alive_ = false;
  hover_ = press_ = nullptr;
  if (bg_) ext_background_effect_surface_v1_destroy(bg_);
  bg_ = nullptr;
  if (frame_cb_) wl_callback_destroy(frame_cb_);
  frame_cb_ = nullptr;
  if (fs_) wp_fractional_scale_v1_destroy(fs_);
  fs_ = nullptr;
  if (vp_) wp_viewport_destroy(vp_);
  vp_ = nullptr;
  if (lsurf_) zwlr_layer_surface_v1_destroy(lsurf_);
  lsurf_ = nullptr;
  if (lock_surf_) ext_session_lock_surface_v1_destroy(lock_surf_);
  lock_surf_ = nullptr;
  if (surf_) {
    dpy.unregister_surface(surf_);
    wl_surface_destroy(surf_);
  }
  surf_ = nullptr;
  for (auto& b : buf_) {
    if (b.cs) cairo_surface_destroy(b.cs);
    if (b.wl) wl_buffer_destroy(b.wl);
    b = Buf{};
  }
  if (pool_map_) munmap(pool_map_, pool_bytes_);
  pool_map_ = nullptr;
  configured_ = false;
  lw_ = lh_ = pw_ = ph_ = 0;
  pending_ = {};
  paint_scheduled_ = false;
  dpy.flush();
}

void Surface::set_root(std::unique_ptr<Widget> w) {
  hover_ = press_ = nullptr;
  root_ = std::move(w);
  if (root_) root_->attach(this);
  if (configured_) {
    request_layout();
    damage_all();
  }
}

void Surface::forget(Widget* w) {
  // Called before a subtree is destroyed: drop interaction pointers that point into it.
  auto inside = [&](Widget* x) {
    for (Widget* p = x; p; p = p->parent)
      if (p == w) return true;
    return false;
  };
  if (hover_ && inside(hover_)) hover_ = nullptr;
  if (press_ && inside(press_)) press_ = nullptr;
}

void Surface::update_scale(uint32_t s120) {
  if (s120 == scale120_ || s120 == 0) return;
  scale120_ = s120;
  if (configured_ && !spec_.pixel_catcher) {
    realloc_buffers();
    damage_all();
  }
}

void Surface::realloc_buffers() {
  const double s = scale();
  pw_ = std::max(1, int(std::lround(lw_ * s)));
  ph_ = std::max(1, int(std::lround(lh_ * s)));
  const int stride = pw_ * 4;
  const size_t bytes = size_t(stride) * ph_;
  for (auto& b : buf_) {
    if (b.cs) cairo_surface_destroy(b.cs);
    if (b.wl) wl_buffer_destroy(b.wl);
    b = Buf{};
  }
  if (pool_map_) munmap(pool_map_, pool_bytes_);
  int fd = memfd_create("pokeshell-shm", MFD_CLOEXEC);
  if (fd < 0 || ftruncate(fd, off_t(bytes * 2)) < 0) {
    LOGE("surface", "memfd/ftruncate failed");
    if (fd >= 0) close(fd);
    return;
  }
  pool_bytes_ = bytes * 2;
  pool_map_ = static_cast<uint8_t*>(mmap(nullptr, pool_bytes_, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0));
  wl_shm_pool* pool = wl_shm_create_pool(dpy.shm, fd, int(pool_bytes_));
  for (int i = 0; i < 2; ++i) {
    Buf& b = buf_[i];
    b.data = pool_map_ + size_t(i) * bytes;
    b.wl = wl_shm_pool_create_buffer(pool, int(size_t(i) * bytes), pw_, ph_, stride, WL_SHM_FORMAT_ARGB8888);
    wl_buffer_add_listener(b.wl, &kBufListener, &b);
    b.cs = cairo_image_surface_create_for_data(b.data, CAIRO_FORMAT_ARGB32, pw_, ph_, stride);
    b.dirty = {0, 0, float(pw_), float(ph_)};
  }
  wl_shm_pool_destroy(pool);
  close(fd);
  if (vp_) wp_viewport_set_destination(vp_, lw_, lh_);
  else wl_surface_set_buffer_scale(surf_, int(std::lround(s)));
}

void Surface::request_layout() {
  if (layout_pending_ || !configured_) return;
  layout_pending_ = true;
  dpy.loop.defer([this, alive = alive_] {
    if (!*alive) return;
    layout_pending_ = false;
    layout_now();
    damage_all();
  });
}

void Surface::apply_size_request() {
  if (!(spec_.fit_w || spec_.fit_h) || !root_ || !lsurf_) return;
  Size m = root_->measure(null_painter());
  int nw = spec_.fit_w ? int(std::ceil(m.w)) : req_w_;
  int nh = spec_.fit_h ? int(std::ceil(m.h)) : req_h_;
  if (nw != req_w_ || nh != req_h_) {
    req_w_ = nw;
    req_h_ = nh;
    zwlr_layer_surface_v1_set_size(lsurf_, uint32_t(nw), uint32_t(nh));
    wl_surface_commit(surf_);  // compositor answers with configure; buffers follow
    dpy.flush();
  }
}

void Surface::layout_now() {
  if (!root_ || !configured_) return;
  apply_size_request();
  root_->layout({0, 0, float(lw_), float(lh_)});
}

void Surface::damage(Rect r) {
  if (!configured_ || r.empty() || spec_.pixel_catcher) return;
  pending_ = Rect::unite(pending_, r);
  schedule_paint();
}
void Surface::damage_all() { damage({0, 0, float(lw_), float(lh_)}); }

void Surface::schedule_paint() {
  if (paint_scheduled_) return;
  paint_scheduled_ = true;
  dpy.loop.defer([this, alive = alive_] {
    if (!*alive) return;
    paint_scheduled_ = false;
    paint();
    dpy.flush();
  });
}

void Surface::paint() {
  if (!configured_ || !root_ || !buf_[0].wl) return;
  if (frame_cb_) {  // previous frame not yet presented: coalesce
    redraw_waiting_ = true;
    return;
  }
  Buf* b = !buf_[0].busy ? &buf_[0] : (!buf_[1].busy ? &buf_[1] : nullptr);
  if (!b) {
    redraw_waiting_ = true;
    dpy.loop.add_timer(8, 0, [this, alive = alive_] {
      if (*alive) schedule_paint();
    });
    return;
  }
  redraw_waiting_ = false;
  if (pending_.empty()) return;
  const double s = scale();
  // device-space damage (integers, expanded by 1px for antialiasing)
  Rect dd{std::floor(pending_.x * float(s)) - 1, std::floor(pending_.y * float(s)) - 1, std::ceil(pending_.w * float(s)) + 2,
          std::ceil(pending_.h * float(s)) + 2};
  float x0 = std::max(0.f, dd.x), y0 = std::max(0.f, dd.y);
  float x1 = std::min(float(pw_), dd.x + dd.w), y1 = std::min(float(ph_), dd.y + dd.h);
  dd = {x0, y0, x1 - x0, y1 - y0};
  pending_ = {};
  if (dd.empty()) return;
  for (auto& x : buf_) x.dirty = Rect::unite(x.dirty, dd);  // buffer-age: each buffer remembers what it missed
  Rect redraw = b->dirty;
  b->dirty = {};
  cairo_t* cr = cairo_create(b->cs);
  cairo_rectangle(cr, redraw.x, redraw.y, redraw.w, redraw.h);
  cairo_clip(cr);
  cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
  cairo_paint(cr);
  cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
  cairo_scale(cr, s, s);
  Rect clip{float(redraw.x / s), float(redraw.y / s), float(redraw.w / s), float(redraw.h / s)};
  Painter p(cr, s, *theme_, clip);
  const bool fx = fx_alpha_ < 0.999f || fx_dy_ != 0.f;
  if (fx) cairo_push_group(cr);
  root_->draw(p);
  if (fx) {  // open/close animation: render the whole tree into a group, then composite with alpha + vertical offset
    cairo_pattern_t* pat = cairo_pop_group(cr);
    cairo_matrix_t m;
    cairo_matrix_init_translate(&m, 0, -double(fx_dy_) * s);
    cairo_pattern_set_matrix(pat, &m);
    cairo_identity_matrix(cr);
    cairo_set_source(cr, pat);
    cairo_paint_with_alpha(cr, std::clamp(fx_alpha_, 0.f, 1.f));
    cairo_pattern_destroy(pat);
  }
  cairo_destroy(cr);
  cairo_surface_flush(b->cs);
  wl_surface_attach(surf_, b->wl, 0, 0);
  wl_surface_damage_buffer(surf_, int(dd.x), int(dd.y), int(dd.w), int(dd.h));
  frame_cb_ = wl_surface_frame(surf_);
  wl_callback_add_listener(frame_cb_, &kFrameListener, this);
  wl_surface_commit(surf_);
  b->busy = true;
  ++commits;
}

void Surface::set_fx(float alpha, float dy) {
  if (alpha == fx_alpha_ && dy == fx_dy_) return;
  fx_alpha_ = alpha;
  fx_dy_ = dy;
  damage_all();
}

void Surface::set_margin(int t, int r, int b, int l) {
  if (!lsurf_) return;
  spec_.margin[0] = t, spec_.margin[1] = r, spec_.margin[2] = b, spec_.margin[3] = l;
  zwlr_layer_surface_v1_set_margin(lsurf_, t, r, b, l);
  wl_surface_commit(surf_);
  dpy.flush();
}
void Surface::set_keyboard_mode(int m) {
  if (!lsurf_) return;
  spec_.keyboard = m;
  zwlr_layer_surface_v1_set_keyboard_interactivity(lsurf_, uint32_t(m));
  wl_surface_commit(surf_);
  dpy.flush();
}

void Surface::set_input_regions(const std::vector<Rect>& rects) {
  if (!surf_) return;
  wl_region* reg = wl_compositor_create_region(dpy.compositor);
  for (auto& r : rects) wl_region_add(reg, int(std::floor(r.x)), int(std::floor(r.y)), int(std::ceil(r.w)), int(std::ceil(r.h)));
  wl_surface_set_input_region(surf_, reg);
  wl_region_destroy(reg);
}
void Surface::set_input_none() { set_input_regions({}); }

void Surface::set_blur_rounded(const Rect& r, float radius) {
  if (!surf_ || !dpy.bg_effect || !dpy.blur_supported) return;
  if (!bg_) bg_ = ext_background_effect_manager_v1_get_background_effect(dpy.bg_effect, surf_);
  wl_region* reg = wl_compositor_create_region(dpy.compositor);
  const int rad = int(std::min<float>(radius, std::min(r.w, r.h) / 2));
  const int x = int(r.x), y = int(r.y), w = int(r.w), h = int(r.h);
  // The protocol takes a region (rectangles). Approximate rounded corners with 1px-tall strips so blur does not
  // spill outside a pill's curved edge.
  for (int i = 0; i < rad; ++i) {
    double dy = rad - i - 0.5;
    int inset = int(std::ceil(rad - std::sqrt(std::max(0.0, double(rad) * rad - dy * dy))));
    wl_region_add(reg, x + inset, y + i, w - 2 * inset, 1);
    wl_region_add(reg, x + inset, y + h - 1 - i, w - 2 * inset, 1);
  }
  if (h - 2 * rad > 0) wl_region_add(reg, x, y + rad, w, h - 2 * rad);
  ext_background_effect_surface_v1_set_blur_region(bg_, reg);
  wl_region_destroy(reg);
}
void Surface::clear_blur() {
  if (bg_) ext_background_effect_surface_v1_set_blur_region(bg_, nullptr);
}

// ---- input --------------------------------------------------------------------------------------------------------
void Surface::pointer_left() {
  if (spec_.pixel_catcher) return;
  if (hover_) {
    hover_->hovered = false;
    hover_->hover_changed();
    hover_ = nullptr;
  }
}

void Surface::handle_pointer(const PtrEvent& e) {
  if (on_raw_pointer) on_raw_pointer(e);
  if (!root_ || spec_.pixel_catcher) return;
  Widget* target = (e.type == PtrEvent::Press || e.type == PtrEvent::Release || e.type == PtrEvent::Motion) && press_ ? press_ : root_->hit(e.x, e.y);
  if (e.type == PtrEvent::Motion || e.type == PtrEvent::Enter) {
    Widget* h = root_->hit(e.x, e.y);
    if (h != hover_) {
      if (hover_) {
        hover_->hovered = false;
        hover_->hover_changed();
      }
      hover_ = h;
      Widget* w = h;
      // hover state propagates up to the first interactive ancestor so Buttons light up when over their label
      for (; w; w = w->parent)
        if (w->cursor != Cursor::Default || dynamic_cast<Button*>(w)) break;
      hover_ = w ? w : h;
      if (hover_) {
        hover_->hovered = true;
        hover_->hover_changed();
      }
      dpy.set_cursor(hover_ ? hover_->cursor : Cursor::Default);
    }
  }
  if (!target) return;
  if (e.type == PtrEvent::Press) press_ = nullptr;
  for (Widget* w = target; w; w = w->parent) {
    if (e.type == PtrEvent::Press) {
      w->pressed = true;
    }
    if (w->pointer(e)) {
      if (e.type == PtrEvent::Press) press_ = w;
      if (e.type == PtrEvent::Release) {
        w->pressed = false;
        w->hover_changed();
        press_ = nullptr;
      }
      return;
    }
    if (e.type == PtrEvent::Press) w->pressed = false;
  }
  if (e.type == PtrEvent::Release) press_ = nullptr;
}

void Surface::handle_key(const KeyEvent& e) {
  if (on_key && on_key(e)) return;
  // deliver to first widget that accepts keys: depth-first
  std::function<bool(Widget*)> go = [&](Widget* w) {
    if (w->key(e)) return true;
    for (auto& k : w->kids)
      if (go(k.get())) return true;
    return false;
  };
  if (root_) go(root_.get());
}

}  // namespace ps
