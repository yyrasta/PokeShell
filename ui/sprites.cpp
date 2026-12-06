// SPDX-License-Identifier: MIT
#include "ui/sprites.hpp"

#include <toml++/toml.hpp>

namespace ps {

SpritePack::~SpritePack() { clear(); }
void SpritePack::clear() {
  for (auto& c : creatures_)
    if (c.surface) cairo_surface_destroy(c.surface);
  creatures_.clear();
}

bool SpritePack::load(const Paths& paths, const std::string& pack) {
  clear();
  name_ = pack;
  std::string manifest = paths.find("assets/sprites/" + pack + "/pack.toml"), txt;
  if (manifest.empty() || !read_file(manifest, txt)) {
    LOGW("sprites", "pack '%s' not found; creature art disabled", pack.c_str());
    return false;
  }
  std::string dir = manifest.substr(0, manifest.rfind('/'));
  toml::table t;
  try {
    t = toml::parse(txt);
  } catch (const toml::parse_error& e) {
    LOGW("sprites", "%s: %s", manifest.c_str(), std::string(e.description()).c_str());
    return false;
  }
  if (auto* arr = t["creature"].as_array()) {
    for (auto& e : *arr) {
      auto* c = e.as_table();
      if (!c) continue;
      Sprite s;
      s.name = (*c)["name"].value_or(std::string("creature"));
      std::string file = (*c)["file"].value_or(std::string());
      s.frames = std::max(1, int((*c)["frames"].value_or(1)));
      s.surface = cairo_image_surface_create_from_png((dir + "/" + file).c_str());
      if (cairo_surface_status(s.surface) != CAIRO_STATUS_SUCCESS) {
        LOGW("sprites", "cannot load %s/%s", dir.c_str(), file.c_str());
        cairo_surface_destroy(s.surface);
        continue;
      }
      s.frame_w = cairo_image_surface_get_width(s.surface) / s.frames;
      s.frame_h = cairo_image_surface_get_height(s.surface);
      creatures_.push_back(std::move(s));
    }
  }
  return !creatures_.empty();
}

}  // namespace ps
