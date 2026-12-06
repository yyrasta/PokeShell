// SPDX-License-Identifier: MIT
#pragma once
#include <memory>

#include "modules/shell.hpp"

namespace ps {

class Launcher {
 public:
  explicit Launcher(Shell& sh) : sh_(sh) {}
  ~Launcher() { close(); }
  void open();
  void close();
  bool is_open() const { return card_ != nullptr; }
  void toggle() { is_open() ? close() : open(); }
  void set_query(const std::string& q);  // IPC / tests
  Surface* card_surface() { return card_.get(); }
  size_t result_count() const { return results_.size(); }
  void launch_selected();
  void move_selection(int d);

 private:
  void rebuild_rows();
  Shell& sh_;
  std::unique_ptr<Surface> card_, catcher_;
  TextField* field_ = nullptr;
  Box* list_ = nullptr;
  Label* hint_ = nullptr;
  std::vector<size_t> results_;
  std::string query_;
  int sel_ = 0;
  bool shell_cmd_ = false;
};

}  // namespace ps
