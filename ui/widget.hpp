// SPDX-License-Identifier: MIT
// Small retained widget tree. Layout is a one-pass measure/arrange; drawing culls by damage rectangle (benchmarked in
// Phase 1: culling cuts a sprite-only update from 3-4x to ~1x of the sprite's own cost).
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/util.hpp"
#include "ui/painter.hpp"

namespace ps {

class Surface;
Painter& null_painter();
enum class Cursor { Default, Pointer, Text };

struct PtrEvent {
  enum Type { Enter, Leave, Motion, Press, Release, Scroll } type = Motion;
  float x = 0, y = 0;
  uint32_t button = 0;  // linux BTN_*: 0x110 left, 0x111 right
  float scroll = 0;     // +down
};
constexpr uint32_t BTN_LEFT = 0x110, BTN_RIGHT = 0x111;

struct KeyEvent {
  uint32_t sym = 0;
  std::string utf8;
  bool ctrl = false, alt = false, shift = false;
};

class Widget {
 public:
  virtual ~Widget() = default;
  Rect rect;
  Widget* parent = nullptr;
  Surface* surface = nullptr;
  std::vector<std::unique_ptr<Widget>> kids;
  bool visible = true;
  float flex = 0;  // share of leftover main-axis space inside a Box
  bool hovered = false, pressed = false;
  Cursor cursor = Cursor::Default;

  template <class T>
  T* add(std::unique_ptr<T> w) {
    T* raw = w.get();
    adopt(std::move(w));
    return raw;
  }
  void adopt(std::unique_ptr<Widget> w);
  void clear_kids();
  void attach(Surface* s);  // recursive

  virtual Size measure(Painter& p);
  virtual void layout(Rect r) { rect = r; }
  virtual void draw(Painter& p);  // draw_self + kids
  virtual void draw_self(Painter&) {}
  virtual bool pointer(const PtrEvent&) { return false; }  // true = consumed
  virtual bool key(const KeyEvent&) { return false; }
  virtual void hover_changed() {}

  void invalidate();
  void relayout();
  Widget* hit(float x, float y);
};

class Spacer : public Widget {
 public:
  explicit Spacer(float fixed = 0, float flex_ = 0) : fixed_(fixed) { flex = flex_; }
  Size measure(Painter&) override { return {fixed_, fixed_}; }

 private:
  float fixed_;
};

class Box : public Widget {
 public:
  explicit Box(bool horizontal = true, float spacing = 0) : horizontal(horizontal), spacing(spacing) {}
  bool horizontal;
  float spacing;
  float pad_l = 0, pad_t = 0, pad_r = 0, pad_b = 0;
  Color bg{0, 0, 0, 0};
  Color border{0, 0, 0, 0};
  float border_w = 1;
  float radius = 0;
  bool stretch = false;  // cross-axis: fill instead of centre
  bool cross_start = false;   // cross-axis: align to start instead of centre
  bool center_main = false;   // main-axis: centre the content when nothing flexes
  float min_w = 0, min_h = 0; // lower bound for measure()
  bool glass = false;         // draw as a floating glass card (shadow + sheen), see Painter::card
  float shadow_spread = 0, shadow_alpha = 0, border_alpha = 0;
  void set_pad(float all) { pad_l = pad_t = pad_r = pad_b = all; }
  void set_pad(float h, float v) {
    pad_l = pad_r = h;
    pad_t = pad_b = v;
  }
  Size measure(Painter& p) override;
  void layout(Rect r) override;
  void draw_self(Painter& p) override;
};

class Label : public Widget {
 public:
  Label(std::string t, TextStyle st, Color c) : style(st), color(c), text_(std::move(t)) {}
  TextStyle style;
  Color color;
  float max_w = -1;
  bool center = false;
  const std::string& text() const { return text_; }
  void set_text(const std::string& t);
  void set_color(Color c) {
    if (c.r != color.r || c.g != color.g || c.b != color.b || c.a != color.a) {
      color = c;
      invalidate();
    }
  }
  Size measure(Painter& p) override;
  void draw_self(Painter& p) override;

 private:
  std::string text_;
};

class IconW : public Widget {
 public:
  IconW(Icon i, float size, Color c) : icon(i), size(size), color(c) {}
  Icon icon;
  float size;
  Color color;
  int level = 100;
  void set(Icon i, int lvl = 100) {
    if (i != icon || lvl != level) {
      icon = i;
      level = lvl;
      invalidate();
    }
  }
  void set_color(Color c) {
    color = c;
    invalidate();
  }
  Size measure(Painter&) override { return {size, size}; }
  void draw_self(Painter& p) override { p.icon(icon, rect, color, level); }
};

class Button : public Box {
 public:
  explicit Button(bool horizontal = true, float spacing = 0) : Box(horizontal, spacing) { cursor = Cursor::Pointer; }
  std::function<void()> on_click;
  std::function<void()> on_right;
  Color hover_bg{1, 1, 1, 0.08f};
  Color active_bg{0, 0, 0, 0};  // drawn when `active`
  bool active = false;
  void set_active(bool a) {
    if (a != active) {
      active = a;
      invalidate();
    }
  }
  void draw_self(Painter& p) override;
  bool pointer(const PtrEvent& e) override;
  void hover_changed() override { invalidate(); }
};

class Slider : public Widget {
 public:
  std::function<void(float v, bool final)> on_change;
  float value = 0;  // 0..1
  Color track{1, 1, 1, 0.15f}, fill{1, 0.5f, 0.2f, 1}, knob{1, 1, 1, 1};
  float height = 6, knob_r = 7, min_w = 120;
  bool dragging = false;
  Slider() { cursor = Cursor::Pointer; }
  void set_value(float v) {
    v = std::clamp(v, 0.f, 1.f);
    if (!dragging && v != value) {
      value = v;
      invalidate();
    }
  }
  Size measure(Painter&) override { return {min_w, knob_r * 2 + 4}; }
  void draw_self(Painter& p) override;
  bool pointer(const PtrEvent& e) override;
};

class Toggle : public Widget {
 public:
  std::function<void(bool)> on_toggle;
  bool on = false;
  Color off_c{1, 1, 1, 0.20f}, on_c{1, 0.5f, 0.2f, 1}, knob{1, 1, 1, 1};
  Toggle() { cursor = Cursor::Pointer; }
  void set(bool v) {
    if (v != on) {
      on = v;
      invalidate();
    }
  }
  Size measure(Painter&) override { return {38, 22}; }
  void draw_self(Painter& p) override;
  bool pointer(const PtrEvent& e) override;
};

class SpriteW : public Widget {
 public:
  const class Sprite* sprite = nullptr;
  int frame = 0;
  float size = 24;
  void set(const class Sprite* s, int f) {
    if (s != sprite || f != frame) {
      sprite = s;
      frame = f;
      invalidate();
    }
  }
  Size measure(Painter&) override { return {size, size}; }
  void draw_self(Painter& p) override;
};

// Single-line text input (launcher). Pure view: the owner reads text() on change.
class TextField : public Widget {
 public:
  std::function<void(const std::string&)> on_change;
  std::function<void()> on_submit;
  std::string placeholder;
  Color color{1, 1, 1, 1}, dim{1, 1, 1, 0.5f}, caret{1, 0.5f, 0.2f, 1};
  TextStyle style{16, 500};
  const std::string& text() const { return text_; }
  void set_text(const std::string& t) {
    text_ = t;
    invalidate();
  }
  bool password = false;  // draw bullets instead of the text
  float width = 200;  // natural width; the owner can shrink it when the field sits in a narrow column
  Size measure(Painter&) override { return {width, style.size + 8}; }
  void draw_self(Painter& p) override;
  bool key(const KeyEvent& e) override;
  bool caret_on = true;

 private:
  std::string text_;
};

}  // namespace ps
