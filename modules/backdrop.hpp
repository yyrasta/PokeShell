// SPDX-License-Identifier: MIT
// Backdrop: the current wallpaper, blurred + dimmed (+ optional accent tint), shown behind whichever overlay is open.
// The processed image is cached (small, at 1/4 resolution when blurred) and only rebuilt when the wallpaper, theme or
// the Appearance settings change. The full-screen surface exists only while an overlay is open: nothing at idle, and
// no per-frame blur work, ever.
#pragma once
#include <cairo/cairo.h>

#include <memory>
#include <string>

namespace ps {
class Shell;
class Surface;

class Backdrop {
 public:
  explicit Backdrop(Shell& sh) : sh_(sh) {}
  ~Backdrop();
  void show();   // idempotent; cancels a fade-out in progress
  void hide();   // fades out, then destroys the surface
  bool visible() const { return surf_ != nullptr && !hiding_; }
  bool has_surface() const { return surf_ != nullptr; }
  void invalidate();  // wallpaper / theme / settings changed: drop the cache (and repaint if shown)

 private:
  std::string cache_key() const;
  void ensure_cache();
  Shell& sh_;
  std::unique_ptr<Surface> surf_;
  bool hiding_ = false;
  uint64_t gen_ = 0;
  cairo_surface_t* img_ = nullptr;  // processed, ready to paint scaled to the output
  std::string key_;
  friend struct BackdropW;
};

}  // namespace ps
