// SPDX-License-Identifier: MIT
#include "ui/painter.hpp"
#include "core/scale.hpp"

#include <fontconfig/fontconfig.h>
#include <pango/pangocairo.h>

#include <cmath>
#include <list>

#include "ui/sprites.hpp"

namespace ps {
namespace {

PangoContext* g_ctx = nullptr;
std::string g_family = "Inter";
cairo_surface_t* g_measure_surface = nullptr;
cairo_t* g_measure_cr = nullptr;

struct Cached {
  PangoLayout* layout;
  int w, h;  // logical px
};
std::unordered_map<std::string, Cached> g_cache;
float g_scale = 1.f;  // user font scale

void set_src(cairo_t* cr, Color c) { cairo_set_source_rgba(cr, c.r, c.g, c.b, c.a); }

PangoLayout* get_layout(const std::string& s, const TextStyle& st, int& w, int& h, float max_w) {
  char key[80];
  std::snprintf(key, sizeof key, "%.2f|%.2f|%d|%d|%.0f|", st.size, g_scale, st.weight, st.tabular, max_w);
  std::string k = std::string(key) + s;
  auto it = g_cache.find(k);
  if (it != g_cache.end()) {
    w = it->second.w;
    h = it->second.h;
    return it->second.layout;
  }
  if (g_cache.size() > 256) text_cache_clear();
  PangoLayout* l = pango_layout_new(g_ctx);
  PangoFontDescription* fd = pango_font_description_new();
  pango_font_description_set_family(fd, g_family.c_str());
  pango_font_description_set_absolute_size(fd, st.size * g_scale * PANGO_SCALE);
  pango_font_description_set_weight(fd, PangoWeight(st.weight));
  pango_layout_set_font_description(l, fd);
  pango_font_description_free(fd);
  if (st.tabular) {
    PangoAttrList* al = pango_attr_list_new();
    pango_attr_list_insert(al, pango_attr_font_features_new("tnum"));
    pango_layout_set_attributes(l, al);
    pango_attr_list_unref(al);
  }
  pango_layout_set_text(l, s.c_str(), -1);
  pango_layout_set_single_paragraph_mode(l, TRUE);
  if (max_w > 0) {
    pango_layout_set_width(l, int(max_w * PANGO_SCALE));
    pango_layout_set_ellipsize(l, PANGO_ELLIPSIZE_END);
  }
  PangoRectangle ink, logical;
  pango_layout_get_extents(l, &ink, &logical);
  w = int(std::ceil(double(logical.width) / PANGO_SCALE));
  h = int(std::ceil(double(logical.height) / PANGO_SCALE));
  g_cache[k] = {l, w, h};
  return l;
}

}  // namespace

void text_cache_clear() {
  for (auto& [k, c] : g_cache) g_object_unref(c.layout);
  g_cache.clear();
}

void text_init(const std::string& family, const std::vector<std::string>& font_files) {
  g_family = family;
  FcConfig* fc = FcConfigGetCurrent();
  for (auto& f : font_files) FcConfigAppFontAddFile(fc, reinterpret_cast<const FcChar8*>(f.c_str()));
  PangoFontMap* fm = pango_cairo_font_map_get_default();
  g_ctx = pango_font_map_create_context(fm);
  cairo_font_options_t* fo = cairo_font_options_create();
  cairo_font_options_set_antialias(fo, CAIRO_ANTIALIAS_GRAY);  // LCD AA is wrong on translucent surfaces
  cairo_font_options_set_hint_style(fo, CAIRO_HINT_STYLE_NONE);
  cairo_font_options_set_hint_metrics(fo, CAIRO_HINT_METRICS_OFF);  // measure at 1x == layout at any scale
  pango_cairo_context_set_font_options(g_ctx, fo);
  cairo_font_options_destroy(fo);
  pango_cairo_context_set_resolution(g_ctx, 72.0);  // 1 pt == 1 px so sizes are logical px
  g_measure_surface = cairo_image_surface_create(CAIRO_FORMAT_A8, 1, 1);
  g_measure_cr = cairo_create(g_measure_surface);
}
void text_set_scale(float k) {
  k = scale_clamp(k, kFontScaleRange);
  if (k == g_scale) return;
  g_scale = k;
  text_cache_clear();
}
void text_set_family(const std::string& family) {
  if (family == g_family) return;
  g_family = family;
  text_cache_clear();
}

Size measure_text(const std::string& s, const TextStyle& st) {
  int w, h;
  get_layout(s, st, w, h, -1);
  return {float(w), float(h)};
}

void Painter::rrect_path(const Rect& r, float radius) {
  double rad = std::min<double>(radius, std::min(r.w, r.h) / 2.0);
  cairo_new_sub_path(cr);
  if (rad <= 0.01) {
    cairo_rectangle(cr, r.x, r.y, r.w, r.h);
    return;
  }
  cairo_arc(cr, r.x + r.w - rad, r.y + rad, rad, -M_PI / 2, 0);
  cairo_arc(cr, r.x + r.w - rad, r.y + r.h - rad, rad, 0, M_PI / 2);
  cairo_arc(cr, r.x + rad, r.y + r.h - rad, rad, M_PI / 2, M_PI);
  cairo_arc(cr, r.x + rad, r.y + rad, rad, M_PI, 1.5 * M_PI);
  cairo_close_path(cr);
}
void Painter::fill_rrect(const Rect& r, float radius, Color c) {
  if (c.a <= 0.002f) return;
  rrect_path(r, radius);
  set_src(cr, c);
  cairo_fill(cr);
}
void Painter::stroke_rrect(const Rect& r, float radius, Color c, float w) {
  if (c.a <= 0.002f || w <= 0) return;
  Rect in{r.x + w / 2, r.y + w / 2, r.w - w, r.h - w};
  rrect_path(in, std::max(0.f, radius - w / 2));
  set_src(cr, c);
  cairo_set_line_width(cr, w);
  cairo_stroke(cr);
}
void Painter::shadow(const Rect& r, float radius, float spread, float alpha) {
  // Cheap layered shadow (no blur kernel): expanding translucent rounded rects with a gentle downward bias. Eight
  // layers keep the falloff smooth enough that no banding shows on dark backgrounds, at a few fills per frame.
  const int n = 8;
  for (int i = n; i >= 1; --i) {
    float k = float(i) / float(n);
    float e = spread * k;
    Rect q{r.x - e, r.y - e + spread * 0.40f, r.w + 2 * e, r.h + 2 * e};
    float a = alpha * 0.085f * (1.f - k * 0.55f);
    fill_rrect(q, radius + e, Color{0.02f, 0.015f, 0.05f, a});
  }
}

void Painter::card(const Rect& r, float radius, Color bg, float border_alpha, float shadow_spread, float shadow_alpha) {
  if (shadow_spread > 0.5f) shadow(r, radius, shadow_spread, shadow_alpha);
  fill_rrect(r, radius, bg);
  // glass sheen: a faint light-to-clear vertical gradient so panels read as a surface, not a flat slab
  cairo_save(cr);
  rrect_path(r, radius);
  cairo_clip(cr);
  cairo_pattern_t* g = cairo_pattern_create_linear(0, r.y, 0, r.y + std::min(r.h, 90.f));
  cairo_pattern_add_color_stop_rgba(g, 0, 1, 1, 1, 0.045);
  cairo_pattern_add_color_stop_rgba(g, 1, 1, 1, 1, 0.0);
  cairo_set_source(cr, g);
  cairo_paint(cr);
  cairo_pattern_destroy(g);
  cairo_restore(cr);
  if (border_alpha > 0) stroke_rrect(Rect{r.x + 0.5f, r.y + 0.5f, r.w - 1, r.h - 1}, std::max(0.f, radius - 0.5f), Color{1, 1, 1, border_alpha}, 1);
}

void Painter::text(const std::string& s, const TextStyle& st, float x, float y, Color c, float max_w) {
  if (s.empty()) return;
  int w, h;
  PangoLayout* l = get_layout(s, st, w, h, max_w);
  cairo_save(cr);
  cairo_move_to(cr, x, y);
  set_src(cr, c);
  pango_cairo_update_context(cr, g_ctx);
  pango_cairo_update_layout(cr, l);
  pango_cairo_show_layout(cr, l);
  cairo_restore(cr);
}
void Painter::text_centered(const std::string& s, const TextStyle& st, const Rect& box, Color c) {
  Size m = measure_text(s, st);
  float w = std::min(m.w, box.w);
  text(s, st, box.x + (box.w - w) / 2, box.y + (box.h - m.h) / 2, c, m.w > box.w ? box.w : -1);
}

// ---- vector icons: stroke-based, drawn in a 16x16 design grid scaled into `box` ---------------------------------
void Painter::icon(Icon id, const Rect& box, Color c, int level) {
  if (id == Icon::None) return;
  cairo_save(cr);
  float s = std::min(box.w, box.h);
  cairo_translate(cr, box.x + (box.w - s) / 2, box.y + (box.h - s) / 2);
  cairo_scale(cr, s / 16.0, s / 16.0);
  set_src(cr, c);
  cairo_set_line_width(cr, 1.5);
  cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
  cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
  auto line = [&](double x0, double y0, double x1, double y1) {
    cairo_move_to(cr, x0, y0);
    cairo_line_to(cr, x1, y1);
    cairo_stroke(cr);
  };
  auto arc = [&](double x, double y, double r, double a0, double a1) {
    cairo_new_sub_path(cr);
    cairo_arc(cr, x, y, r, a0, a1);
    cairo_stroke(cr);
  };
  switch (id) {
    case Icon::Star: {
      for (int i = 0; i < 10; ++i) {
        double a = -M_PI / 2 + i * M_PI / 5, r = (i % 2) ? 3.3 : 7;
        (i ? cairo_line_to : cairo_move_to)(cr, 8 + std::cos(a) * r, 8.4 + std::sin(a) * r);
      }
      cairo_close_path(cr);
      cairo_stroke(cr);
      break;
    }
    case Icon::Clock:
      arc(8, 8, 6, 0, 2 * M_PI);
      line(8, 4.6, 8, 8);
      line(8, 8, 10.6, 9.6);
      break;
    case Icon::Globe:
      arc(8, 8, 6, 0, 2 * M_PI);
      line(2, 8, 14, 8);
      cairo_save(cr);
      cairo_translate(cr, 8, 8);
      cairo_scale(cr, 0.45, 1);
      arc(0, 0, 6, 0, 2 * M_PI);
      cairo_restore(cr);
      break;
    case Icon::Code:
      line(5.5, 4.5, 2, 8);
      line(2, 8, 5.5, 11.5);
      line(10.5, 4.5, 14, 8);
      line(14, 8, 10.5, 11.5);
      line(9, 3.5, 7, 12.5);
      break;
    case Icon::Doc:
      cairo_move_to(cr, 3.5, 2);
      cairo_line_to(cr, 9.5, 2);
      cairo_line_to(cr, 12.5, 5);
      cairo_line_to(cr, 12.5, 14);
      cairo_line_to(cr, 3.5, 14);
      cairo_close_path(cr);
      cairo_stroke(cr);
      line(6, 8, 10, 8);
      line(6, 10.8, 10, 10.8);
      break;
    case Icon::Gamepad:
      cairo_new_sub_path(cr);
      cairo_move_to(cr, 4.5, 5);
      cairo_line_to(cr, 11.5, 5);
      cairo_curve_to(cr, 14.5, 5, 15, 12, 13, 12);
      cairo_curve_to(cr, 11.5, 12, 11, 10.5, 10, 10.5);
      cairo_line_to(cr, 6, 10.5);
      cairo_curve_to(cr, 5, 10.5, 4.5, 12, 3, 12);
      cairo_curve_to(cr, 1, 12, 1.5, 5, 4.5, 5);
      cairo_close_path(cr);
      cairo_stroke(cr);
      line(5, 6.8, 5, 9);
      line(3.9, 7.9, 6.1, 7.9);
      cairo_arc(cr, 10.6, 7.3, 0.7, 0, 2 * M_PI);
      cairo_fill(cr);
      break;
    case Icon::Bluetooth:
    case Icon::BluetoothOff:
      cairo_move_to(cr, 4, 5);
      cairo_line_to(cr, 11.5, 11);
      cairo_line_to(cr, 8, 14);
      cairo_line_to(cr, 8, 2);
      cairo_line_to(cr, 11.5, 5);
      cairo_line_to(cr, 4, 11);
      cairo_stroke(cr);
      if (id == Icon::BluetoothOff) line(2.5, 2.5, 13.5, 13.5);
      break;
    case Icon::Folder:
      cairo_move_to(cr, 2, 4.5);
      cairo_line_to(cr, 6.2, 4.5);
      cairo_line_to(cr, 7.6, 6);
      cairo_line_to(cr, 14, 6);
      cairo_line_to(cr, 14, 12.5);
      cairo_line_to(cr, 2, 12.5);
      cairo_close_path(cr);
      cairo_stroke(cr);
      break;
    case Icon::Sliders:
      line(2.5, 4.5, 13.5, 4.5);
      line(2.5, 8, 13.5, 8);
      line(2.5, 11.5, 13.5, 11.5);
      cairo_arc(cr, 10, 4.5, 1.6, 0, 2 * M_PI); cairo_fill(cr);
      cairo_arc(cr, 5.5, 8, 1.6, 0, 2 * M_PI); cairo_fill(cr);
      cairo_arc(cr, 9, 11.5, 1.6, 0, 2 * M_PI); cairo_fill(cr);
      break;
    case Icon::Home:
      cairo_move_to(cr, 2, 8);
      cairo_line_to(cr, 8, 2.5);
      cairo_line_to(cr, 14, 8);
      cairo_stroke(cr);
      cairo_move_to(cr, 3.8, 7);
      cairo_line_to(cr, 3.8, 13.5);
      cairo_line_to(cr, 12.2, 13.5);
      cairo_line_to(cr, 12.2, 7);
      cairo_stroke(cr);
      break;
    case Icon::Search:
      arc(7, 7, 4.5, 0, 2 * M_PI);
      line(10.4, 10.4, 14, 14);
      break;
    case Icon::WifiOn:
    case Icon::WifiOff: {
      const double a0 = -M_PI * 0.80, a1 = -M_PI * 0.20;
      arc(8, 13, 11, a0, a1);
      arc(8, 13, 7.2, a0, a1);
      arc(8, 13, 3.4, a0, a1);
      cairo_arc(cr, 8, 13, 0.9, 0, 2 * M_PI);
      cairo_fill(cr);
      if (id == Icon::WifiOff) line(2.5, 2.5, 13.5, 13.5);
      break;
    }
    case Icon::Ethernet:
      cairo_rectangle(cr, 3, 3, 10, 7);
      cairo_stroke(cr);
      line(8, 10, 8, 13);
      line(4, 13, 12, 13);
      break;
    case Icon::VolumeHigh:
    case Icon::VolumeLow:
    case Icon::VolumeMute:
      cairo_move_to(cr, 2, 6);
      cairo_line_to(cr, 5, 6);
      cairo_line_to(cr, 8.5, 3);
      cairo_line_to(cr, 8.5, 13);
      cairo_line_to(cr, 5, 10);
      cairo_line_to(cr, 2, 10);
      cairo_close_path(cr);
      cairo_fill_preserve(cr);
      cairo_stroke(cr);
      if (id == Icon::VolumeMute) {
        line(11, 6, 14.5, 10);
        line(14.5, 6, 11, 10);
      } else {
        arc(8.5, 8, 3.6, -0.9, 0.9);
        if (id == Icon::VolumeHigh) arc(8.5, 8, 6.2, -0.8, 0.8);
      }
      break;
    case Icon::Battery:
    case Icon::BatteryCharging: {
      Rect body{1.5f, 4.5f, 11.f, 7.f};
      rrect_path(body, 1.8f);
      cairo_stroke(cr);
      line(14, 7, 14, 9);
      double fill = std::clamp(level, 0, 100) / 100.0 * 8.0;
      if (fill > 0.4) {
        Rect f{3.f, 6.f, float(fill), 4.f};
        rrect_path(f, 0.8f);
        cairo_fill(cr);
      }
      if (id == Icon::BatteryCharging) {
        cairo_set_source_rgba(cr, 0.05, 0.05, 0.05, 0.9);
        cairo_move_to(cr, 8.4, 4.8);
        cairo_line_to(cr, 5.6, 8.3);
        cairo_line_to(cr, 7.7, 8.3);
        cairo_line_to(cr, 6.9, 11.2);
        cairo_line_to(cr, 10.3, 7.4);
        cairo_line_to(cr, 8.0, 7.4);
        cairo_close_path(cr);
        cairo_fill(cr);
      }
      break;
    }
    case Icon::Brightness:
      arc(8, 8, 3, 0, 2 * M_PI);
      for (int i = 0; i < 8; ++i) {
        double a = i * M_PI / 4;
        line(8 + 5.2 * std::cos(a), 8 + 5.2 * std::sin(a), 8 + 6.8 * std::cos(a), 8 + 6.8 * std::sin(a));
      }
      break;
    case Icon::Bell:
    case Icon::BellOff:
      cairo_move_to(cr, 3.5, 11);
      cairo_curve_to(cr, 4.5, 10, 4.5, 8.5, 4.5, 7);
      cairo_curve_to(cr, 4.5, 4.5, 6, 3.5, 8, 3.5);
      cairo_curve_to(cr, 10, 3.5, 11.5, 4.5, 11.5, 7);
      cairo_curve_to(cr, 11.5, 8.5, 11.5, 10, 12.5, 11);
      cairo_close_path(cr);
      cairo_stroke(cr);
      arc(8, 12.5, 1.4, 0.2, M_PI - 0.2);
      if (id == Icon::BellOff) line(2.5, 2.5, 13.5, 13.5);
      break;
    case Icon::Power:
      arc(8, 8.6, 5, -M_PI * 0.30, M_PI * 1.30);
      line(8, 2, 8, 7.5);
      break;
    case Icon::Lock:
      rrect_path({3.f, 7.f, 10.f, 7.f}, 1.8f);
      cairo_stroke(cr);
      arc(8, 7, 3, M_PI, 2 * M_PI);
      break;
    case Icon::Moon:
      cairo_new_sub_path(cr);
      cairo_arc(cr, 8, 8, 5.5, 0.9, 2 * M_PI - 0.9 + 0.0);
      cairo_arc_negative(cr, 10.2, 6.2, 4.6, 2 * M_PI - 0.4, 0.2);
      cairo_close_path(cr);
      cairo_stroke(cr);
      break;
    case Icon::Settings:
      arc(8, 8, 2.4, 0, 2 * M_PI);
      for (int i = 0; i < 6; ++i) {
        double a = i * M_PI / 3 + M_PI / 6;
        line(8 + 4.4 * std::cos(a), 8 + 4.4 * std::sin(a), 8 + 6.4 * std::cos(a), 8 + 6.4 * std::sin(a));
      }
      arc(8, 8, 4.6, 0, 2 * M_PI);
      break;
    case Icon::Grid:
      for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 2; ++j) {
          rrect_path({2.5f + 6.f * float(i), 2.5f + 6.f * float(j), 4.5f, 4.5f}, 1.2f);
          cairo_fill(cr);
        }
      break;
    case Icon::Close:
      line(4, 4, 12, 12);
      line(12, 4, 4, 12);
      break;
    case Icon::Check:
      cairo_move_to(cr, 3.5, 8.5);
      cairo_line_to(cr, 6.8, 11.5);
      cairo_line_to(cr, 12.5, 4.8);
      cairo_stroke(cr);
      break;
    case Icon::Palette:
      arc(8, 8, 6, 0, 2 * M_PI);
      for (int i = 0; i < 3; ++i) {
        cairo_arc(cr, 8 + 3.2 * std::cos(i * 2.1 + 3.6), 8 + 3.2 * std::sin(i * 2.1 + 3.6), 0.95, 0, 2 * M_PI);
        cairo_fill(cr);
      }
      break;
    case Icon::Layout:
      rrect_path({2.f, 3.f, 12.f, 10.f}, 2.f);
      cairo_stroke(cr);
      line(2, 6.5, 14, 6.5);
      line(6.5, 6.5, 6.5, 13);
      break;
    case Icon::Image:
      rrect_path({2.f, 3.f, 12.f, 10.f}, 2.f);
      cairo_stroke(cr);
      cairo_move_to(cr, 2.5, 11.5);
      cairo_line_to(cr, 6, 8);
      cairo_line_to(cr, 9, 11);
      cairo_line_to(cr, 11, 9);
      cairo_line_to(cr, 13.5, 11.5);
      cairo_stroke(cr);
      break;
    case Icon::Play:
      cairo_move_to(cr, 5, 3);
      cairo_line_to(cr, 13, 8);
      cairo_line_to(cr, 5, 13);
      cairo_close_path(cr);
      cairo_fill(cr);
      break;
    case Icon::Pause:
      cairo_rectangle(cr, 4, 3, 3, 10);
      cairo_rectangle(cr, 9, 3, 3, 10);
      cairo_fill(cr);
      break;
    case Icon::Next:
    case Icon::Prev: {
      if (id == Icon::Prev) {
        cairo_translate(cr, 16, 0);
        cairo_scale(cr, -1, 1);
      }
      cairo_move_to(cr, 3, 3.5);
      cairo_line_to(cr, 10.5, 8);
      cairo_line_to(cr, 3, 12.5);
      cairo_close_path(cr);
      cairo_fill(cr);
      line(12.5, 3.5, 12.5, 12.5);
      break;
    }
    case Icon::Restart:
      arc(8, 8, 5, -M_PI * 0.2, M_PI * 1.55);
      cairo_move_to(cr, 8.2, 1.8);
      cairo_line_to(cr, 11.2, 3.4);
      cairo_line_to(cr, 8.2, 5.4);
      cairo_stroke(cr);
      break;
    case Icon::Logout:
      cairo_move_to(cr, 7, 3);
      cairo_line_to(cr, 3, 3);
      cairo_line_to(cr, 3, 13);
      cairo_line_to(cr, 7, 13);
      cairo_stroke(cr);
      line(6.5, 8, 13.5, 8);
      line(10.5, 5, 13.5, 8);
      line(10.5, 11, 13.5, 8);
      break;
    case Icon::Suspend:
      arc(8, 8, 5.5, 0, 2 * M_PI);
      line(8, 5, 8, 8.4);
      line(8, 8.4, 10.4, 9.8);
      break;
    case Icon::Chevron:
      cairo_move_to(cr, 6, 3.5);
      cairo_line_to(cr, 10.5, 8);
      cairo_line_to(cr, 6, 12.5);
      cairo_stroke(cr);
      break;
    case Icon::None: break;
  }
  cairo_restore(cr);
}

// 3x5 digit bitmaps, rows top→bottom, 3 bits each.
static const uint8_t kDigits[10][5] = {{7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7}, {5, 5, 7, 1, 1},
                                       {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 1, 2, 2}, {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7}};
void Painter::pixel_number(int n, float cx, float cy, float logical_px, Color c) {
  std::string ds = std::to_string(std::clamp(n, 0, 99));
  // pixel size = integer number of device pixels, never fractional
  double px = std::max(1.0, std::floor(logical_px * scale + 0.5)) / scale;
  const double gap = px;
  double total_w = ds.size() * 3 * px + (ds.size() - 1) * gap, h = 5 * px;
  double x0 = std::round((cx - total_w / 2) * scale) / scale, y0 = std::round((cy - h / 2) * scale) / scale;
  set_src(cr, c);
  for (size_t k = 0; k < ds.size(); ++k)
    for (int row = 0; row < 5; ++row)
      for (int col = 0; col < 3; ++col)
        if (kDigits[ds[k] - '0'][row] & (4 >> col))
          cairo_rectangle(cr, x0 + k * (3 * px + gap) + col * px, y0 + row * px, px, px);
  cairo_fill(cr);
}

void Painter::sprite(const Sprite& s, int frame, float x, float y, float logical_size) {
  if (!s.valid()) return;
  int k = std::max(1, int(std::floor(logical_size * scale / s.frame_h + 0.5)));  // integer device-px multiple
  double dev = double(k) / scale;                                                 // logical size of one sprite pixel
  cairo_save(cr);
  cairo_translate(cr, std::round(x * scale) / scale, std::round(y * scale) / scale);
  cairo_scale(cr, dev, dev);
  cairo_set_source_surface(cr, s.surface, -double(frame % s.frames) * s.frame_w, 0);
  cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
  cairo_rectangle(cr, 0, 0, s.frame_w, s.frame_h);
  cairo_fill(cr);
  cairo_restore(cr);
}

}  // namespace ps
