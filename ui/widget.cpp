// SPDX-License-Identifier: MIT
#include "ui/widget.hpp"

#include <xkbcommon/xkbcommon-keysyms.h>

#include <cmath>

#include "ui/sprites.hpp"
#include "ui/surface.hpp"

namespace ps {

// measure() never draws; text metrics come from the global Pango context. This painter exists only to satisfy the API.
Painter& null_painter() {
  static cairo_surface_t* cs = cairo_image_surface_create(CAIRO_FORMAT_A8, 1, 1);
  static cairo_t* cr = cairo_create(cs);
  static Theme th;
  static Painter p(cr, 1.0, th, Rect{});
  return p;
}

void Widget::adopt(std::unique_ptr<Widget> w) {
  w->parent = this;
  w->attach(surface);
  kids.push_back(std::move(w));
}
void Widget::clear_kids() {
  if (surface) surface->forget(this);
  kids.clear();
}
void Widget::attach(Surface* s) {
  surface = s;
  for (auto& k : kids) k->attach(s);
}
void Widget::invalidate() {
  if (surface) surface->damage(rect);
}
void Widget::relayout() {
  if (surface) surface->request_layout();
}
Size Widget::measure(Painter& p) {
  Size s;
  for (auto& k : kids)
    if (k->visible) {
      Size m = k->measure(p);
      s.w = std::max(s.w, m.w);
      s.h = std::max(s.h, m.h);
    }
  return s;
}
void Widget::draw(Painter& p) {
  if (!visible || !rect.intersects(p.clip)) return;
  draw_self(p);
  for (auto& k : kids) k->draw(p);
}
Widget* Widget::hit(float x, float y) {
  if (!visible || !rect.contains(x, y)) return nullptr;
  for (auto it = kids.rbegin(); it != kids.rend(); ++it)
    if (Widget* h = (*it)->hit(x, y)) return h;
  return this;
}

// ---- Box ----------------------------------------------------------------------------------------------------------
Size Box::measure(Painter& p) {
  float main = 0, cross = 0;
  int n = 0;
  for (auto& k : kids) {
    if (!k->visible) continue;
    Size m = k->measure(p);
    float km = horizontal ? m.w : m.h, kc = horizontal ? m.h : m.w;
    main += km;
    cross = std::max(cross, kc);
    ++n;
  }
  if (n > 1) main += spacing * float(n - 1);
  Size s = horizontal ? Size{main + pad_l + pad_r, cross + pad_t + pad_b} : Size{cross + pad_l + pad_r, main + pad_t + pad_b};
  s.w = std::max(s.w, min_w);
  s.h = std::max(s.h, min_h);
  return s;
}

void Box::layout(Rect r) {
  rect = r;
  Painter& p = null_painter();
  const float inner_w = r.w - pad_l - pad_r, inner_h = r.h - pad_t - pad_b;
  const float main_avail = horizontal ? inner_w : inner_h, cross_avail = horizontal ? inner_h : inner_w;
  std::vector<Size> sizes;
  std::vector<Widget*> vis;
  float used = 0, flex_sum = 0;
  for (auto& k : kids) {
    if (!k->visible) continue;
    vis.push_back(k.get());
    sizes.push_back(k->measure(p));
    used += horizontal ? sizes.back().w : sizes.back().h;
    flex_sum += k->flex;
  }
  if (vis.size() > 1) used += spacing * float(vis.size() - 1);
  float leftover = std::max(0.f, main_avail - used);
  float pos = (horizontal ? r.x + pad_l : r.y + pad_t);
  if (center_main && flex_sum == 0) pos += leftover / 2;
  for (size_t i = 0; i < vis.size(); ++i) {
    float m = horizontal ? sizes[i].w : sizes[i].h, c = horizontal ? sizes[i].h : sizes[i].w;
    if (flex_sum > 0 && vis[i]->flex > 0) m += leftover * vis[i]->flex / flex_sum;
    float cs = stretch ? cross_avail : std::min(c, cross_avail);
    float cpos = (horizontal ? r.y + pad_t : r.x + pad_l) + (cross_start ? 0.f : (cross_avail - cs) / 2);
    Rect kr = horizontal ? Rect{pos, cpos, m, cs} : Rect{cpos, pos, cs, m};
    vis[i]->layout(kr);
    pos += m + spacing;
  }
}

void Box::draw_self(Painter& p) {
  if (glass) {
    p.card(rect, radius, bg, border_alpha, shadow_spread, shadow_alpha);
    return;
  }
  p.fill_rrect(rect, radius, bg);
  if (border.a > 0 && border_w > 0) p.stroke_rrect(rect, radius, border, border_w);
}

// ---- Label --------------------------------------------------------------------------------------------------------
void Label::set_text(const std::string& t) {
  if (t == text_) return;
  Size before = measure_text(text_, style);
  text_ = t;
  Size after = measure_text(text_, style);
  if (before.w != after.w || before.h != after.h) relayout();
  invalidate();
}
Size Label::measure(Painter&) {
  Size s = measure_text(text_, style);
  if (max_w > 0 && s.w > max_w) s.w = max_w;
  return s;
}
void Label::draw_self(Painter& p) {
  float tw = measure_text(text_, style).w;
  float x = rect.x;
  if (center && tw < rect.w) x = rect.x + (rect.w - tw) / 2;
  p.text(text_, style, x, rect.y + (rect.h - measure_text(text_, style).h) / 2, color, tw > rect.w ? rect.w : -1);
}

// ---- Button -------------------------------------------------------------------------------------------------------
void Button::draw_self(Painter& p) {
  Box::draw_self(p);
  if (active) p.fill_rrect(rect, radius, active_bg);
  else if (hovered) p.fill_rrect(rect, radius, pressed ? hover_bg.with_alpha(hover_bg.a * 1.8f) : hover_bg);
}
bool Button::pointer(const PtrEvent& e) {
  if (e.type == PtrEvent::Release && rect.contains(e.x, e.y)) {
    if (e.button == BTN_LEFT && on_click) on_click();
    else if (e.button == BTN_RIGHT && on_right) on_right();
    return true;
  }
  return e.type == PtrEvent::Press;
}

// ---- Slider / Toggle ----------------------------------------------------------------------------------------------
void Slider::draw_self(Painter& p) {
  float x0 = rect.x + knob_r, x1 = rect.x + rect.w - knob_r, cy = rect.y + rect.h / 2;
  p.fill_rrect({rect.x + knob_r, cy - height / 2, rect.w - 2 * knob_r, height}, height / 2, track);
  float vx = x0 + (x1 - x0) * value;
  p.fill_rrect({x0, cy - height / 2, std::max(height, vx - x0), height}, height / 2, fill);
  p.fill_rrect({vx - knob_r, cy - knob_r, knob_r * 2, knob_r * 2}, knob_r, knob);
}
bool Slider::pointer(const PtrEvent& e) {
  auto from_x = [&](float x) { return std::clamp((x - rect.x - knob_r) / std::max(1.f, rect.w - 2 * knob_r), 0.f, 1.f); };
  if (e.type == PtrEvent::Press && e.button == BTN_LEFT) {
    dragging = true;
    value = from_x(e.x);
    invalidate();
    if (on_change) on_change(value, false);
    return true;
  }
  if (e.type == PtrEvent::Motion && dragging) {
    value = from_x(e.x);
    invalidate();
    if (on_change) on_change(value, false);
    return true;
  }
  if (e.type == PtrEvent::Release && dragging) {
    dragging = false;
    if (on_change) on_change(value, true);
    return true;
  }
  if (e.type == PtrEvent::Scroll) {
    value = std::clamp(value - e.scroll * 0.02f, 0.f, 1.f);
    invalidate();
    if (on_change) on_change(value, true);
    return true;
  }
  return false;
}
void Toggle::draw_self(Painter& p) {
  p.fill_rrect(rect, rect.h / 2, on ? on_c : off_c);
  float r = rect.h / 2 - 3, cx = on ? rect.x + rect.w - rect.h / 2 : rect.x + rect.h / 2;
  p.fill_rrect({cx - r, rect.y + rect.h / 2 - r, 2 * r, 2 * r}, r, knob);
}
bool Toggle::pointer(const PtrEvent& e) {
  if (e.type == PtrEvent::Release && e.button == BTN_LEFT && rect.contains(e.x, e.y)) {
    on = !on;
    invalidate();
    if (on_toggle) on_toggle(on);
    return true;
  }
  return e.type == PtrEvent::Press;
}

void SpriteW::draw_self(Painter& p) {
  if (!sprite || !sprite->valid()) return;
  // Painter snaps to an integer pixel multiple, so the drawn size can differ from `size`; centre the real extent.
  const int k = std::max(1, int(std::floor(double(size) * p.scale / sprite->frame_h + 0.5)));
  const float dh = float(k * sprite->frame_h) / float(p.scale), dw = float(k * sprite->frame_w) / float(p.scale);
  p.sprite(*sprite, frame, rect.x + (rect.w - dw) / 2, rect.y + (rect.h - dh) / 2, size);
}

// ---- TextField ----------------------------------------------------------------------------------------------------
static void pop_utf8(std::string& s) {
  while (!s.empty() && (uint8_t(s.back()) & 0xC0) == 0x80) s.pop_back();
  if (!s.empty()) s.pop_back();
}
bool TextField::key(const KeyEvent& e) {
  if (e.sym == XKB_KEY_BackSpace) {
    if (e.ctrl) text_.clear();
    else pop_utf8(text_);
  } else if (e.sym == XKB_KEY_u && e.ctrl) {
    text_.clear();
  } else if (e.sym == XKB_KEY_Return || e.sym == XKB_KEY_KP_Enter) {
    if (on_submit) on_submit();
    return true;
  } else if (!e.utf8.empty() && !e.ctrl && !e.alt && uint8_t(e.utf8[0]) >= 0x20 && e.utf8[0] != 0x7f) {
    text_ += e.utf8;
  } else {
    return false;
  }
  invalidate();
  if (on_change) on_change(text_);
  return true;
}
void TextField::draw_self(Painter& p) {
  const std::string shown_pw = password ? [&] {
    std::string o;
    for (unsigned char ch : text_)
      if ((ch & 0xC0) != 0x80) o += "\xE2\x80\xA2";  // one bullet per code point
    return o;
  }() : std::string();
  const std::string& text_ = password ? shown_pw : this->text_;
  float cy = rect.y + rect.h / 2;
  Size m = measure_text(text_.empty() ? placeholder : text_, style);
  float ty = cy - m.h / 2;
  if (text_.empty()) {
    p.text(placeholder, style, rect.x, ty, dim, rect.w);
    p.fill_rrect({rect.x, cy - style.size * 0.6f, 2, style.size * 1.2f}, 1, caret);
  } else {
    p.text(text_, style, rect.x, ty, color, rect.w - 4);
    float cx = rect.x + std::min(m.w + 1, rect.w - 4);
    p.fill_rrect({cx, cy - style.size * 0.6f, 2, style.size * 1.2f}, 1, caret);
  }
}

}  // namespace ps
