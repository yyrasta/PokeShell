// SPDX-License-Identifier: MIT
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "modules/shell.hpp"

namespace ps {

// Three-section container: start | centre | end along the bar's main axis, centre truly centred on the bar.
class BarRoot : public Widget {
 public:
  bool vertical = false;
  bool pill = false;
  float pad = 8, cross_pad = 4, gap = 10, radius = 0;
  Color bg, border;
  Widget *start = nullptr, *center = nullptr, *end = nullptr;
  Size measure(Painter& p) override;
  void layout(Rect r) override;
  void draw_self(Painter& p) override;
};

struct ModuleCtx {
  Shell& sh;
  Conns& conns;
  bool vertical;
  std::string output;
};
std::unique_ptr<Widget> make_module(const std::string& name, ModuleCtx& c);

class BarManager {
 public:
  explicit BarManager(Shell& sh) : sh_(sh) {}
  ~BarManager();
  void build();                // one bar set per output
  void add_output(Output& o);
  void remove_output(Output& o);
  void clear();
  size_t surface_count() const { return bars_.size(); }
  Surface* find(const std::string& id, const std::string& output = "");
  std::vector<Surface*> surfaces();

 private:
  struct Instance {
    std::string id, output;
    Output* out = nullptr;
    Conns conns;
    std::unique_ptr<Surface> surf;
    BarSpec spec;
    BarRoot* root = nullptr;
  };
  void make(Output& o, const BarSpec& spec);
  Shell& sh_;
  std::vector<std::unique_ptr<Instance>> bars_;
};

}  // namespace ps
