// SPDX-License-Identifier: MIT
#include "ui/display.hpp"

#include <sys/mman.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

#include "cursor-shape-v1-client-protocol.h"
#include "ext-background-effect-v1-client-protocol.h"
#include "ext-session-lock-v1-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "single-pixel-buffer-v1-client-protocol.h"
#include "ui/surface.hpp"
#include "viewporter-client-protocol.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

namespace ps {

// ---- outputs ------------------------------------------------------------------------------------------------------
namespace {
void out_geometry(void*, wl_output*, int, int, int, int, int, const char*, const char*, int) {}
void out_mode(void* d, wl_output*, uint32_t flags, int w, int h, int) {
  if (flags & WL_OUTPUT_MODE_CURRENT) {
    auto* o = static_cast<Output*>(d);
    o->px_w = w;
    o->px_h = h;
  }
}
void out_done(void* d, wl_output*) { static_cast<Output*>(d)->done = true; }
void out_scale(void* d, wl_output*, int s) { static_cast<Output*>(d)->scale = s; }
void out_name(void* d, wl_output*, const char* n) { static_cast<Output*>(d)->name = n; }
void out_desc(void* d, wl_output*, const char* n) { static_cast<Output*>(d)->description = n; }
const wl_output_listener kOutListener = {out_geometry, out_mode, out_done, out_scale, out_name, out_desc};
}  // namespace

Output* Display::output_by_name(const std::string& n) {
  for (auto& o : outputs)
    if (o->name == n) return o.get();
  return nullptr;
}
Output* Display::output_of(wl_output* wl) {
  for (auto& o : outputs)
    if (o->wl == wl) return o.get();
  return nullptr;
}

// ---- registry -----------------------------------------------------------------------------------------------------
namespace {
void bg_caps(void* d, ext_background_effect_manager_v1*, uint32_t caps) {
  static_cast<Display*>(d)->blur_supported = caps & EXT_BACKGROUND_EFFECT_MANAGER_V1_CAPABILITY_BLUR;
}
const ext_background_effect_manager_v1_listener kBgListener = {bg_caps};
}  // namespace

static void attach_seat_listener(Display* d);

void Display::reg_global(void* data, wl_registry* r, uint32_t name, const char* iface, uint32_t ver) {
  auto* d = static_cast<Display*>(data);
  auto is = [&](const wl_interface& i) { return !std::strcmp(iface, i.name); };
  if (is(wl_compositor_interface)) d->compositor = (wl_compositor*)wl_registry_bind(r, name, &wl_compositor_interface, std::min(ver, 5u));
  else if (is(wl_shm_interface)) d->shm = (wl_shm*)wl_registry_bind(r, name, &wl_shm_interface, 1);
  else if (is(wl_seat_interface)) {
    d->seat = (wl_seat*)wl_registry_bind(r, name, &wl_seat_interface, std::min(ver, 5u));
    // The listener MUST be attached at bind time: a compositor with real input devices sends `capabilities`
    // immediately, and libwayland silently drops events for proxies that have no listener yet.
    attach_seat_listener(d);
  }
  else if (is(zwlr_layer_shell_v1_interface)) d->layer_shell = (zwlr_layer_shell_v1*)wl_registry_bind(r, name, &zwlr_layer_shell_v1_interface, std::min(ver, 4u));
  else if (is(wp_viewporter_interface)) d->viewporter = (wp_viewporter*)wl_registry_bind(r, name, &wp_viewporter_interface, 1);
  else if (is(wp_fractional_scale_manager_v1_interface)) d->fractional = (wp_fractional_scale_manager_v1*)wl_registry_bind(r, name, &wp_fractional_scale_manager_v1_interface, 1);
  else if (is(wp_single_pixel_buffer_manager_v1_interface)) d->single_pixel = (wp_single_pixel_buffer_manager_v1*)wl_registry_bind(r, name, &wp_single_pixel_buffer_manager_v1_interface, 1);
  else if (is(wp_cursor_shape_manager_v1_interface)) d->cursor_shape = (wp_cursor_shape_manager_v1*)wl_registry_bind(r, name, &wp_cursor_shape_manager_v1_interface, 1);
  else if (is(ext_session_lock_manager_v1_interface)) d->session_lock = (ext_session_lock_manager_v1*)wl_registry_bind(r, name, &ext_session_lock_manager_v1_interface, 1);
  else if (is(ext_background_effect_manager_v1_interface)) {
    d->bg_effect = (ext_background_effect_manager_v1*)wl_registry_bind(r, name, &ext_background_effect_manager_v1_interface, 1);
    ext_background_effect_manager_v1_add_listener(d->bg_effect, &kBgListener, d);
  } else if (is(wl_output_interface)) {
    auto o = std::make_unique<Output>();
    o->global_name = name;
    o->wl = (wl_output*)wl_registry_bind(r, name, &wl_output_interface, std::min(ver, 4u));
    wl_output_add_listener(o->wl, &kOutListener, o.get());
    Output* raw = o.get();
    d->outputs.push_back(std::move(o));
    if (d->ready_) d->loop.defer([d, raw] {  // name/mode arrive after bind; run after the roundtrip
        for (auto& x : d->outputs)
          if (x.get() == raw && d->on_output_added) {
            d->on_output_added(*raw);
            break;
          }
      });
  }
}
void Display::reg_remove(void* data, wl_registry*, uint32_t name) {
  auto* d = static_cast<Display*>(data);
  for (auto it = d->outputs.begin(); it != d->outputs.end(); ++it)
    if ((*it)->global_name == name) {
      std::unique_ptr<Output> gone = std::move(*it);
      d->outputs.erase(it);
      if (d->on_output_removed) d->on_output_removed(*gone);
      wl_output_release(gone->wl);
      return;
    }
}

// ---- seat ---------------------------------------------------------------------------------------------------------
struct SeatHandlers {
  static Display* D(void* d) { return static_cast<Display*>(d); }
  static void caps(void* d, wl_seat*, uint32_t c) { D(d)->setup_seat_caps(c); }
  static void seat_name(void*, wl_seat*, const char*) {}
  static void p_enter(void* d, wl_pointer*, uint32_t serial, wl_surface* s, wl_fixed_t x, wl_fixed_t y) {
    auto* dp = D(d);
    dp->last_serial = serial;
    auto it = dp->surfaces_.find(s);
    dp->pointer_focus = it == dp->surfaces_.end() ? nullptr : it->second;
    dp->px_ = float(wl_fixed_to_double(x));
    dp->py_ = float(wl_fixed_to_double(y));
    dp->cur_ = Cursor(-1);  // force re-send of shape
    if (dp->pointer_focus) dp->pointer_focus->handle_pointer({PtrEvent::Enter, dp->px_, dp->py_, 0, 0});
  }
  static void p_leave(void* d, wl_pointer*, uint32_t, wl_surface*) {
    auto* dp = D(d);
    if (dp->pointer_focus) dp->pointer_focus->pointer_left();
    dp->pointer_focus = nullptr;
  }
  static void p_motion(void* d, wl_pointer*, uint32_t, wl_fixed_t x, wl_fixed_t y) {
    auto* dp = D(d);
    dp->px_ = float(wl_fixed_to_double(x));
    dp->py_ = float(wl_fixed_to_double(y));
    if (dp->pointer_focus) dp->pointer_focus->handle_pointer({PtrEvent::Motion, dp->px_, dp->py_, 0, 0});
  }
  static void p_button(void* d, wl_pointer*, uint32_t serial, uint32_t, uint32_t button, uint32_t state) {
    auto* dp = D(d);
    dp->last_serial = serial;
    if (dp->pointer_focus)
      dp->pointer_focus->handle_pointer({state == WL_POINTER_BUTTON_STATE_PRESSED ? PtrEvent::Press : PtrEvent::Release, dp->px_, dp->py_, button, 0});
  }
  static void p_axis(void* d, wl_pointer*, uint32_t, uint32_t axis, wl_fixed_t v) {
    auto* dp = D(d);
    if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL && dp->pointer_focus) {
      double val = wl_fixed_to_double(v);
      dp->pointer_focus->handle_pointer({PtrEvent::Scroll, dp->px_, dp->py_, 0, val > 0 ? 1.f : -1.f});
    }
  }
  static void p_frame(void*, wl_pointer*) {}
  static void p_axis_src(void*, wl_pointer*, uint32_t) {}
  static void p_axis_stop(void*, wl_pointer*, uint32_t, uint32_t) {}
  static void p_axis_disc(void*, wl_pointer*, uint32_t, int32_t) {}

  static void k_keymap(void* d, wl_keyboard*, uint32_t fmt, int fd, uint32_t size) {
    auto* dp = D(d);
    if (fmt != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) {
      close(fd);
      return;
    }
    void* map = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (map == MAP_FAILED) return;
    if (dp->xkb_state_) xkb_state_unref(dp->xkb_state_);
    if (dp->keymap_) xkb_keymap_unref(dp->keymap_);
    dp->keymap_ = xkb_keymap_new_from_string(dp->xkb_ctx_, static_cast<const char*>(map), XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
    munmap(map, size);
    dp->xkb_state_ = dp->keymap_ ? xkb_state_new(dp->keymap_) : nullptr;
  }
  static void k_enter(void* d, wl_keyboard*, uint32_t serial, wl_surface* s, wl_array*) {
    auto* dp = D(d);
    dp->last_serial = serial;
    auto it = dp->surfaces_.find(s);
    dp->kb_focus = it == dp->surfaces_.end() ? nullptr : it->second;
  }
  static void k_leave(void* d, wl_keyboard*, uint32_t, wl_surface*) {
    D(d)->kb_focus = nullptr;
    D(d)->stop_repeat();
  }
  static void k_key(void* d, wl_keyboard*, uint32_t serial, uint32_t, uint32_t key, uint32_t state) {
    auto* dp = D(d);
    dp->last_serial = serial;
    dp->on_key(key + 8, state == WL_KEYBOARD_KEY_STATE_PRESSED);
  }
  static void k_mods(void* d, wl_keyboard*, uint32_t, uint32_t dep, uint32_t lat, uint32_t lock, uint32_t grp) {
    if (D(d)->xkb_state_) xkb_state_update_mask(D(d)->xkb_state_, dep, lat, lock, 0, 0, grp);
  }
  static void k_repeat(void* d, wl_keyboard*, int32_t rate, int32_t delay) {
    D(d)->repeat_rate_ = rate;
    D(d)->repeat_delay_ = delay;
  }
};

static void attach_seat_listener(Display* d) {
  static const wl_seat_listener sl = {SeatHandlers::caps, SeatHandlers::seat_name};
  wl_seat_add_listener(d->seat, &sl, d);
}

void Display::setup_seat_caps(uint32_t caps) {
  static const wl_pointer_listener pl = [] {
    wl_pointer_listener l{};
    l.enter = SeatHandlers::p_enter;
    l.leave = SeatHandlers::p_leave;
    l.motion = SeatHandlers::p_motion;
    l.button = SeatHandlers::p_button;
    l.axis = SeatHandlers::p_axis;
    l.frame = SeatHandlers::p_frame;
    l.axis_source = SeatHandlers::p_axis_src;
    l.axis_stop = SeatHandlers::p_axis_stop;
    l.axis_discrete = SeatHandlers::p_axis_disc;
    return l;
  }();
  static const wl_keyboard_listener kl = {SeatHandlers::k_keymap, SeatHandlers::k_enter, SeatHandlers::k_leave, SeatHandlers::k_key,
                                          SeatHandlers::k_mods, SeatHandlers::k_repeat};
  if ((caps & WL_SEAT_CAPABILITY_POINTER) && !pointer_) {
    pointer_ = wl_seat_get_pointer(seat);
    wl_pointer_add_listener(pointer_, &pl, this);
    if (cursor_shape) shape_dev_ = wp_cursor_shape_manager_v1_get_pointer(cursor_shape, pointer_);
  }
  if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !keyboard_) {
    keyboard_ = wl_seat_get_keyboard(seat);
    wl_keyboard_add_listener(keyboard_, &kl, this);
  }
}

void Display::set_cursor(Cursor c) {
  if (c == cur_ || !shape_dev_) return;
  cur_ = c;
  uint32_t shape = c == Cursor::Pointer ? WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER
                   : c == Cursor::Text  ? WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT
                                        : WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT;
  wp_cursor_shape_device_v1_set_shape(shape_dev_, last_serial, shape);
}

void Display::on_key(uint32_t keycode, bool pressed) {
  if (!xkb_state_ || !kb_focus) return;
  xkb_keysym_t sym = xkb_state_key_get_one_sym(xkb_state_, keycode);
  KeyEvent e;
  e.sym = sym;
  char buf[16];
  int n = xkb_state_key_get_utf8(xkb_state_, keycode, buf, sizeof buf);
  if (n > 0) e.utf8.assign(buf, size_t(n));
  e.ctrl = xkb_state_mod_name_is_active(xkb_state_, XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) > 0;
  e.alt = xkb_state_mod_name_is_active(xkb_state_, XKB_MOD_NAME_ALT, XKB_STATE_MODS_EFFECTIVE) > 0;
  e.shift = xkb_state_mod_name_is_active(xkb_state_, XKB_MOD_NAME_SHIFT, XKB_STATE_MODS_EFFECTIVE) > 0;
  if (pressed) {
    kb_focus->handle_key(e);
    if (keymap_ && xkb_keymap_key_repeats(keymap_, keycode)) start_repeat(keycode);
  } else if (keycode == repeat_key_) {
    stop_repeat();
  }
}
void Display::start_repeat(uint32_t keycode) {
  stop_repeat();
  repeat_key_ = keycode;
  if (repeat_rate_ <= 0) return;
  // These timers exist only while a key is physically held (never while idle).
  repeat_first_ = loop.add_timer(uint64_t(repeat_delay_), 0, [this, keycode] {
    repeat_first_ = 0;
    repeat_timer_ = loop.add_timer(uint64_t(1000 / repeat_rate_), uint64_t(1000 / repeat_rate_), [this, keycode] {
      if (!xkb_state_ || !kb_focus) return stop_repeat();
      xkb_keysym_t sym = xkb_state_key_get_one_sym(xkb_state_, keycode);
      KeyEvent e;
      e.sym = sym;
      char buf[16];
      int n = xkb_state_key_get_utf8(xkb_state_, keycode, buf, sizeof buf);
      if (n > 0) e.utf8.assign(buf, size_t(n));
      e.ctrl = xkb_state_mod_name_is_active(xkb_state_, XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) > 0;
      kb_focus->handle_key(e);
      flush();
    }, 5);
  }, 5);
}
void Display::stop_repeat() {
  if (repeat_first_) loop.cancel_timer(repeat_first_);
  if (repeat_timer_) loop.cancel_timer(repeat_timer_);
  repeat_first_ = repeat_timer_ = 0;
  repeat_key_ = 0;
}

void Display::inject_pointer(Surface* s, const PtrEvent& e) {
  s->handle_pointer(e);
}
void Display::inject_key(Surface* s, const KeyEvent& e) { s->handle_key(e); }

void Display::unregister_surface(wl_surface* s) {
  auto it = surfaces_.find(s);
  if (it == surfaces_.end()) return;
  if (pointer_focus == it->second) pointer_focus = nullptr;
  if (kb_focus == it->second) kb_focus = nullptr;
  surfaces_.erase(it);
}

// ---- connection ---------------------------------------------------------------------------------------------------
bool Display::connect() {
  dpy = wl_display_connect(nullptr);
  if (!dpy) return false;
  xkb_ctx_ = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
  static const wl_registry_listener rl = {reg_global, reg_remove};
  registry = wl_display_get_registry(dpy);
  wl_registry_add_listener(registry, &rl, this);
  wl_display_roundtrip(dpy);
  wl_display_roundtrip(dpy);  // outputs / seat caps
  if (seat) wl_display_roundtrip(dpy);
  if (!compositor || !shm || !layer_shell) {
    LOGE("wayland", "compositor lacks required globals (compositor=%d shm=%d wlr-layer-shell=%d)", !!compositor, !!shm, !!layer_shell);
    return false;
  }
  ready_ = true;
  loop.add_fd(wl_display_get_fd(dpy), EPOLLIN, [this](uint32_t ev) {
    if (ev & (EPOLLERR | EPOLLHUP)) {
      if (wl_display_prepare_read(dpy) == 0) wl_display_read_events(dpy);
      wl_display_dispatch_pending(dpy);
      int err = wl_display_get_error(dpy);
      const wl_interface* ifc = nullptr;
      uint32_t id = 0;
      uint32_t code = wl_display_get_protocol_error(dpy, &ifc, &id);
      if (code) LOGE("wayland", "protocol error: interface=%s id=%u code=%u", ifc ? ifc->name : "?", id, code);
      LOGE("wayland", "compositor connection lost (errno=%d)", err);
      loop.quit(1);
      return;
    }
    if (ev & EPOLLOUT) flush();
    if (ev & EPOLLIN) read_ready();
  });
  return true;
}

void Display::read_ready() {
  if (wl_display_dispatch(dpy) < 0) {
    LOGE("wayland", "dispatch failed: %s", std::strerror(errno));
    loop.quit(1);
    return;
  }
  flush();
}

void Display::flush() {
  if (!dpy) return;
  int r = wl_display_flush(dpy);
  if (r < 0 && errno == EAGAIN) {
    if (!write_watch_) {
      write_watch_ = true;
      loop.mod_fd(wl_display_get_fd(dpy), EPOLLIN | EPOLLOUT);
    }
  } else if (write_watch_) {
    write_watch_ = false;
    loop.mod_fd(wl_display_get_fd(dpy), EPOLLIN);
  }
}

Display::~Display() {
  if (xkb_state_) xkb_state_unref(xkb_state_);
  if (keymap_) xkb_keymap_unref(keymap_);
  if (xkb_ctx_) xkb_context_unref(xkb_ctx_);
  if (dpy) {
    loop.remove_fd(wl_display_get_fd(dpy));
    wl_display_disconnect(dpy);
  }
}

}  // namespace ps
