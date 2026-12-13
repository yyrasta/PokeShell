// SPDX-License-Identifier: MIT
#pragma once
#include <memory>

#include "modules/shell.hpp"

namespace ps {

// Where popups (control centre, toasts) sit, derived from the active layout so they never overlap the bars.
struct PopupPlacement {
  uint32_t anchor;
  int margin[4];
};
PopupPlacement popup_placement(const Layout& l);

class ControlCenter {
 public:
  explicit ControlCenter(Shell& sh) : sh_(sh) {}
  ~ControlCenter() { destroy(); }
  void open();
  void close();    // animated
  void destroy();  // immediate
  void toggle() { is_open() ? close() : open(); }
  bool is_open() const { return surf_ != nullptr && !closing_; }
  bool has_catcher() const { return catcher_ != nullptr; }
  Surface* surface() { return surf_.get(); }

 private:
  void build();
  void rebuild();
  void update_blur();
  std::unique_ptr<Box> build_root();
  Shell& sh_;
  std::unique_ptr<Surface> surf_, catcher_;
  Conns conns_;
  bool mpris_held_ = false;
  bool closing_ = false;
};

}  // namespace ps
