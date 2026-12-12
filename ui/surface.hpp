// SPDX-License-Identifier: MIT
#pragma once
#include <cairo/cairo.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ui/display.hpp"
#include "ui/widget.hpp"

struct zwlr_layer_surface_v1;
struct ext_session_lock_v1;
struct ext_session_lock_surface_v1;
struct wp_viewport;
struct wp_fractional_scale_v1;
struct ext_background_effect_surface_v1;
struct wl_callback;

namespace ps {

struct SurfaceSpec {
  std::string ns = "pokeshell";
  uint32_t layer = 2;    // ZWLR_LAYER_SHELL_V1_LAYER_TOP
  uint32_t anchor = 0;   // ZWLR_LAYER_SURFACE_V1_ANCHOR_* bits
  int w = 0, h = 0;      // logical; 0 = let the compositor decide along that axis
  int margin[4] = {0, 0, 0, 0};  // top right bottom left
  int exclusive = 0;
  int keyboard = 0;      // 0 none, 1 exclusive, 2 on-demand
  Output* output = nullptr;
  bool fit_w = false, fit_h = false;  // size follows the root widget's measured size
  bool pixel_catcher = false;         // input-catching surface (single-pixel buffer, no widgets)
  uint32_t catcher_alpha = 1;         // 0..0xffffffff black; ~0x30000000 gives a soft dim
};

class Surface {
 public:
  Surface(Display& d, const Theme* theme) : dpy(d), theme_(theme) {}
  ~Surface();
  Surface(const Surface&) = delete;
  Surface& operator=(const Surface&) = delete;

  bool create(const SurfaceSpec& spec);
  // ext-session-lock-v1 role: full-output surface owned by the lock object (used only by the lock process)
  bool create_lock(ext_session_lock_v1* lock, Output* out);
  void destroy();
  bool alive() const { return lsurf_ != nullptr || lock_surf_ != nullptr; }
  bool mapped() const { return configured_; }

  void set_root(std::unique_ptr<Widget> w);
  Widget* root() { return root_.get(); }
  void damage(Rect logical);
  void damage_all();
  void request_layout();
  void layout_now();
  void set_margin(int t, int r, int b, int l);
  // Animation hook: composite the whole tree with `alpha` and shifted down by `dy` logical px (used by Animator).
  void set_fx(float alpha, float dy);
  void set_keyboard_mode(int m);
  void set_input_regions(const std::vector<Rect>& rects);  // empty vector with `none` => click-through
  void set_input_none();
  void set_blur_rounded(const Rect& r, float radius);
  void clear_blur();

  double scale() const { return scale120_ / 120.0; }
  int lw() const { return lw_; }
  int lh() const { return lh_; }
  Output* output() const { return spec_.output; }
  const SurfaceSpec& spec() const { return spec_; }
  const Theme& theme() const { return *theme_; }
  void forget(Widget* w);

  // events from Display
  void handle_pointer(const PtrEvent& e);
  void handle_key(const KeyEvent& e);
  void pointer_left();

  std::function<void()> on_closed;
  std::function<bool(const KeyEvent&)> on_key;
  std::function<void(const PtrEvent&)> on_raw_pointer;  // catcher surfaces
  std::function<void()> on_mapped;
  Display& dpy;
  uint64_t commits = 0;

 private:
  struct Buf {
    wl_buffer* wl = nullptr;
    uint8_t* data = nullptr;
    cairo_surface_t* cs = nullptr;
    bool busy = false;
    Rect dirty;  // device px
  };
  friend struct SurfaceCb;
  void realloc_buffers();
  void paint();
  void schedule_paint();
  void apply_size_request();
  void update_scale(uint32_t scale120);

  const Theme* theme_;
  SurfaceSpec spec_;
  wl_surface* surf_ = nullptr;
  zwlr_layer_surface_v1* lsurf_ = nullptr;
  ext_session_lock_surface_v1* lock_surf_ = nullptr;
  void apply_configure(int w, int h);
  wp_viewport* vp_ = nullptr;
  wp_fractional_scale_v1* fs_ = nullptr;
  ext_background_effect_surface_v1* bg_ = nullptr;
  wl_callback* frame_cb_ = nullptr;
  std::unique_ptr<Widget> root_;
  Widget *hover_ = nullptr, *press_ = nullptr;

  int lw_ = 0, lh_ = 0;
  uint32_t scale120_ = 120;
  int pw_ = 0, ph_ = 0;
  uint8_t* pool_map_ = nullptr;
  size_t pool_bytes_ = 0;
  Buf buf_[2];
  Rect pending_;  // logical
  bool configured_ = false, layout_pending_ = false, paint_scheduled_ = false, redraw_waiting_ = false;
  int req_w_ = 0, req_h_ = 0;
  float fx_alpha_ = 1, fx_dy_ = 0;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace ps
