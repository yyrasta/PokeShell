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
  // The same surface machinery serves two overlays: the Control Center and the (separate) Notification Center.
  enum class Kind { Control, Notifications };
  enum class Page { Main, Wifi, Bluetooth };
  explicit ControlCenter(Shell& sh, Kind kind = Kind::Control) : sh_(sh), kind_(kind) {}
  ~ControlCenter() { destroy(); }
  void open();
  void open_page(Page p);  // Wi-Fi / Bluetooth selector inside the Control Center
  bool escape();           // true if Esc was consumed (closed a sub-state instead of the overlay)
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
  void build_wifi_page(Box& R);
  void build_bt_page(Box& R);
  void build_notif_page(Box& R);
  void hold_net(bool on);
  void queue_rebuild();
  Shell& sh_;
  Kind kind_;
  Page page_ = Page::Main;
  bool net_held_ = false, rebuild_queued_ = false;
  int audio_open_ = 0;  // 0 none, 1 output list expanded, 2 input list expanded
  std::string pw_ssid_, pw_text_;  // inline Wi-Fi password prompt
  std::unique_ptr<Surface> surf_, catcher_;
  Conns conns_;
  bool mpris_held_ = false;
  bool closing_ = false;
};

}  // namespace ps
