// SPDX-License-Identifier: MIT
// Wallpaper: one background layer surface per output. The pixel buffer exists only long enough for the compositor to
// take it (released + unmapped as soon as wl_buffer.release arrives), so a 1080p wallpaper costs ~0 RSS at idle.
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "modules/shell.hpp"

struct zwlr_layer_surface_v1;
struct wp_viewport;
struct wp_fractional_scale_v1;

namespace ps {

class WallpaperManager {
 public:
  explicit WallpaperManager(Shell& sh);
  ~WallpaperManager();
  void build();
  void clear();
  void add_output(Output& o);
  void remove_output(Output& o);
  size_t count() const { return items_.size(); }
  struct Item;

 private:
  Shell& sh_;
  std::vector<std::unique_ptr<Item>> items_;
};

// Loads PNG (cairo) or JPEG/others (stb) into an ARGB32 cairo surface. nullptr on failure.
cairo_surface_t* load_image(const std::string& path);

}  // namespace ps
