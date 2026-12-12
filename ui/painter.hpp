// SPDX-License-Identifier: MIT
#pragma once
#include <cairo/cairo.h>
#include <pango/pango.h>

#include <string>
#include <unordered_map>

#include "core/config.hpp"
#include "core/util.hpp"

namespace ps {

enum class Icon {
  None, Search, WifiOn, WifiOff, Ethernet, VolumeHigh, VolumeLow, VolumeMute, Battery, BatteryCharging, Brightness,
  Bell, BellOff, Power, Lock, Moon, Settings, Grid, Close, Check, Palette, Layout, Image, Play, Pause, Next, Prev,
  Restart, Logout, Suspend, Chevron,
  Star, Clock, Globe, Code, Doc, Gamepad, Bluetooth, BluetoothOff, Folder, Sliders, Home
};

struct TextStyle {
  float size = 13;   // logical px
  int weight = 500;  // 400 / 500 / 600 / 700
  bool tabular = false;
  bool operator==(const TextStyle& o) const { return size == o.size && weight == o.weight && tabular == o.tabular; }
};

class Sprite;

// Everything a widget needs to draw. clip is in logical px (the damaged area); widgets skip work outside it.
class Painter {
 public:
  Painter(cairo_t* cr, double scale, const Theme& th, Rect clip) : cr(cr), scale(scale), theme(th), clip(clip) {}
  cairo_t* cr;
  double scale;
  const Theme& theme;
  Rect clip;

  void rrect_path(const Rect& r, float radius);
  void fill_rrect(const Rect& r, float radius, Color c);
  void stroke_rrect(const Rect& r, float radius, Color c, float w = 1);
  void shadow(const Rect& r, float radius, float spread, float alpha);
  // glass card: shadow + translucent fill + top sheen + hairline border (all params come from Tokens)
  void card(const Rect& r, float radius, Color bg, float border_alpha, float shadow_spread, float shadow_alpha);
  void text(const std::string& s, const TextStyle& st, float x, float y, Color c, float max_w = -1);
  void text_centered(const std::string& s, const TextStyle& st, const Rect& box, Color c);
  void icon(Icon id, const Rect& box, Color c, int level = 100);
  // 3x5 pixel digits at an integer device-pixel multiple (crisp at any fractional scale).
  void pixel_number(int n, float cx, float cy, float logical_px, Color c);
  void sprite(const Sprite& s, int frame, float x, float y, float logical_size);
};

Size measure_text(const std::string& s, const TextStyle& st);
void text_init(const std::string& family, const std::vector<std::string>& font_files);
void text_set_family(const std::string& family);
void text_set_scale(float k);  // global font scale 0.8..1.4
void text_cache_clear();

}  // namespace ps
