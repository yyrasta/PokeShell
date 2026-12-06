// SPDX-License-Identifier: MIT
// Pluggable sprite packs: <data>/assets/sprites/<pack>/pack.toml + one PNG strip per creature (frames side by side).
#pragma once
#include <cairo/cairo.h>

#include <string>
#include <vector>

#include "core/config.hpp"

namespace ps {

class Sprite {
 public:
  std::string name;
  cairo_surface_t* surface = nullptr;
  int frame_w = 0, frame_h = 0, frames = 1;
  bool valid() const { return surface && frame_w > 0; }
};

class SpritePack {
 public:
  ~SpritePack();
  bool load(const Paths& paths, const std::string& pack);
  const Sprite* get(size_t index) const { return creatures_.empty() ? nullptr : &creatures_[index % creatures_.size()]; }
  size_t size() const { return creatures_.size(); }
  const std::string& name() const { return name_; }
  void clear();

 private:
  std::string name_;
  std::vector<Sprite> creatures_;
};

}  // namespace ps
