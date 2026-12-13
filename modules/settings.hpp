// SPDX-License-Identifier: MIT
#pragma once
#include <memory>

#include "modules/shell.hpp"

namespace ps {

// The settings app: a floating window with pages that edit Config live and persist to state.toml, so the user never
// has to touch C++ or a config file. Everything it writes goes through Shell::settings_changed().
class Settings {
 public:
  explicit Settings(Shell& sh) : sh_(sh) {}
  ~Settings() { destroy(); }
  void open(int page = -1);
  void close();  // animated
  void toggle() { is_open() ? close() : open(); }
  bool is_open() const { return surf_ != nullptr && !closing_; }
  void refresh();  // rebuild the widget tree after a theme/token change
  Surface* surface() { return surf_.get(); }
  void set_page(int p);
  void set_query(const std::string& q) { query_ = q; refresh(); }

 private:
  void destroy();
  std::unique_ptr<Box> build_root();
  Shell& sh_;
  std::unique_ptr<Surface> surf_;
  int page_ = 0;
  std::string query_;          // global search text
  std::string niri_msg_;       // last result of a niri config change (shown at the top of the niri pages)
  bool niri_err_ = false;
  TextField* search_ = nullptr;
  bool closing_ = false;
};

}  // namespace ps
