// SPDX-License-Identifier: MIT
#pragma once
#include <memory>
#include <vector>

#include "modules/shell.hpp"

namespace ps {

// Volume / brightness pop-up. The surface exists only while visible; the hide timer exists only while visible.
class Osd {
 public:
  explicit Osd(Shell& sh) : sh_(sh) {}
  ~Osd() { hide(); }
  void show(const std::string& kind, float value, bool muted);
  void hide();
  bool visible() const { return surf_ != nullptr; }
  Surface* surface() { return surf_.get(); }

 private:
  Shell& sh_;
  std::unique_ptr<Surface> surf_;
  IconW* icon_ = nullptr;
  Label* pct_ = nullptr;
  struct Bar;
  Bar* bar_ = nullptr;
  EventLoop::TimerId timer_ = 0;
};

class Toasts {
 public:
  explicit Toasts(Shell& sh);
  ~Toasts();
  size_t count() const { return items_.size(); }
  Surface* surface() { return surf_.get(); }
  void rebuild();

 private:
  struct Item {
    uint32_t id;
    EventLoop::TimerId timer = 0;
  };
  void on_added();
  void remove(uint32_t id);
  Shell& sh_;
  Conns conns_;
  std::vector<Item> items_;  // newest first
  std::unique_ptr<Surface> surf_;
};

}  // namespace ps
