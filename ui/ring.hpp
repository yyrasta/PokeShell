// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <cmath>
#include <functional>
#include <string>

#include <cairo/cairo.h>

#include "ui/widget.hpp"

namespace ps {

struct RingW : Widget {
  float value = 0, d = 28;  // value 0..1 (what is drawn)
  bool show_text = true;     // percentage inside the ring
  std::string label;         // caption under the number (big gauges only)
  float thickness = 0;       // 0 = automatic
  std::function<void(float)> on_value;  // called with the drawn value on every tween step
  Color fg, track, text;
  Size measure(Painter&) override { return {d, d}; }
  void draw_self(Painter& p) override {
    const float sw = thickness > 0 ? thickness : std::max(3.f, d * 0.13f), r = (d - sw) / 2, cx = rect.x + d / 2, cy = rect.y + d / 2;
    cairo_t* cr = p.cr;
    cairo_save(cr);
    cairo_new_path(cr);  // arcs join the current point with a line; start from a clean path
    cairo_set_line_width(cr, sw);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_source_rgba(cr, track.r, track.g, track.b, track.a);
    cairo_arc(cr, cx, cy, r, 0, 2 * M_PI);
    cairo_stroke(cr);
    if (value > 0.004f) {
      cairo_set_source_rgba(cr, fg.r, fg.g, fg.b, fg.a);
      cairo_new_path(cr);
      cairo_arc(cr, cx, cy, r, -M_PI / 2, -M_PI / 2 + 2 * M_PI * std::min(1.f, value));
      cairo_stroke(cr);
    }
    cairo_restore(cr);
    if (!show_text) return;
    const std::string v = std::to_string(int(value * 100 + 0.5f)) + (label.empty() ? "" : "%");
    const TextStyle st{label.empty() ? d * 0.30f : d * 0.24f, 700, true};
    Size m = measure_text(v, st);
    if (label.empty()) {
      p.text(v, st, cx - m.w / 2, cy - m.h / 2, text, d);
    } else {
      const TextStyle cs{d * 0.13f, 500, false};
      Size cm = measure_text(label, cs);
      p.text(v, st, cx - m.w / 2, cy - (m.h + cm.h) / 2, text, d);
      p.text(label, cs, cx - cm.w / 2, cy - (m.h + cm.h) / 2 + m.h, text.with_alpha(0.6f), d);
    }
  }
};

}  // namespace ps
