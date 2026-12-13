// SPDX-License-Identifier: MIT
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "modules/shell.hpp"

namespace ps {

// Application launcher: translucent glass card with a category sidebar, a search field and an icon grid.
// Home = favourites (dock_pinned) + recents (usage), All/<category> = alphabetical, typing searches everything.
class Launcher {
 public:
  explicit Launcher(Shell& sh) : sh_(sh) {}
  ~Launcher() { destroy(); }
  void open();
  void close();  // animated
  void dismiss() { if (card_) destroy(); }  // immediate, used by the overlay manager
  bool is_open() const { return card_ != nullptr && !closing_; }
  bool has_catcher() const { return catcher_ != nullptr; }
  void toggle() { is_open() ? close() : open(); }
  void set_query(const std::string& q);  // IPC / tests
  Surface* card_surface() { return card_.get(); }
  size_t result_count() const { return items_.size(); }
  void launch_selected();
  void move_selection(int d);  // +-1 horizontal, +-cols vertical is done by move_grid
  void move_grid(int dx, int dy);
  void set_category(int c);

 private:
  struct Row {
    bool header = false;
    std::string text;
    int first = 0, count = 0;
  };
  void destroy();
  void rebuild_items();
  void rebuild_grid();
  void rebuild_sidebar();
  int row_of(int item) const;
  void ensure_visible();
  Shell& sh_;
  std::unique_ptr<Surface> card_, catcher_;
  class TextField* field_ = nullptr;
  Box *grid_ = nullptr, *side_ = nullptr;
  Label* footer_ = nullptr;
  std::vector<size_t> items_;
  std::vector<Row> rows_;
  std::string query_;
  int sel_ = 0, row0_ = 0, cat_ = 0;
  bool shell_cmd_ = false, closing_ = false;
  int cols_ = 5;
};

}  // namespace ps
