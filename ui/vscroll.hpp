// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>

#include <cairo/cairo.h>

#include "ui/widget.hpp"

namespace ps {

// Vertical scroll viewport: lays its children out at their natural height, shifted by `scroll`, and clips drawing to
// its own rect. Hit-testing is clipped for free because Widget::hit() requires the parent's rect to contain the point.
struct VScroll : Box {
  float scroll = 0, view_h = 300;
  using Box::Box;
  Size measure(Painter& p) override {
    Size m = Box::measure(p);
    return {m.w, view_h};
  }
  void layout(Rect r) override {
    const float ch = Box::measure(null_painter()).h;
    scroll = std::clamp(scroll, 0.f, std::max(0.f, ch - r.h));
    Box::layout({r.x, r.y - scroll, r.w, std::max(ch, r.h)});
    rect = r;
  }
  void draw(Painter& p) override {
    if (!visible || !rect.intersects(p.clip)) return;
    cairo_save(p.cr);
    cairo_rectangle(p.cr, rect.x, rect.y, rect.w, rect.h);
    cairo_clip(p.cr);
    draw_self(p);
    for (auto& k : kids) k->draw(p);
    cairo_restore(p.cr);
  }
  bool pointer(const PtrEvent& e) override {
    if (e.type != PtrEvent::Scroll) return false;
    scroll = std::max(0.f, scroll + (e.scroll > 0 ? 48.f : -48.f));
    relayout();
    invalidate();
    return true;
  }
};

}  // namespace ps
