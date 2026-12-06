// SPDX-License-Identifier: MIT
#pragma once
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/loop.hpp"
#include "ui/widget.hpp"

struct zwlr_layer_shell_v1;
struct wp_viewporter;
struct wp_fractional_scale_manager_v1;
struct wp_single_pixel_buffer_manager_v1;
struct wp_cursor_shape_manager_v1;
struct wp_cursor_shape_device_v1;
struct ext_background_effect_manager_v1;
struct ext_session_lock_manager_v1;

namespace ps {

class Surface;

struct Output {
  wl_output* wl = nullptr;
  uint32_t global_name = 0;
  std::string name, description;
  int scale = 1;
  int px_w = 0, px_h = 0;  // current mode
  bool done = false;
  int logical_w() const { return scale > 0 ? px_w / scale : px_w; }
};

class Display {
 public:
  explicit Display(EventLoop& loop) : loop(loop) {}
  ~Display();
  bool connect();  // false => no compositor
  void flush();
  EventLoop& loop;
  wl_display* dpy = nullptr;
  wl_registry* registry = nullptr;
  wl_compositor* compositor = nullptr;
  wl_shm* shm = nullptr;
  wl_seat* seat = nullptr;
  zwlr_layer_shell_v1* layer_shell = nullptr;
  wp_viewporter* viewporter = nullptr;
  wp_fractional_scale_manager_v1* fractional = nullptr;
  wp_single_pixel_buffer_manager_v1* single_pixel = nullptr;
  wp_cursor_shape_manager_v1* cursor_shape = nullptr;
  ext_background_effect_manager_v1* bg_effect = nullptr;
  ext_session_lock_manager_v1* session_lock = nullptr;
  bool blur_supported = false;

  std::vector<std::unique_ptr<Output>> outputs;
  std::function<void(Output&)> on_output_added;
  std::function<void(Output&)> on_output_removed;
  Output* output_by_name(const std::string& n);
  Output* output_of(wl_output* wl);

  // surface registry (wl_surface -> Surface) for input routing
  void register_surface(wl_surface* s, Surface* surf) { surfaces_[s] = surf; }
  void unregister_surface(wl_surface* s);
  Surface* pointer_focus = nullptr;
  Surface* kb_focus = nullptr;
  uint32_t last_serial = 0;  // serial for cursor-shape / activation
  void set_cursor(Cursor c);

  // clipboard-less, selection-less: only what the shell needs. Test hooks inject synthetic input.
  void inject_pointer(Surface* s, const PtrEvent& e);
  void inject_key(Surface* s, const KeyEvent& e);

 private:
  friend struct SeatHandlers;
  void read_ready();
  static void reg_global(void*, wl_registry*, uint32_t, const char*, uint32_t);
  static void reg_remove(void*, wl_registry*, uint32_t);
  void setup_seat_caps(uint32_t caps);
  void on_key(uint32_t keycode, bool pressed);
  void start_repeat(uint32_t keycode);
  void stop_repeat();

  std::unordered_map<wl_surface*, Surface*> surfaces_;
  wl_pointer* pointer_ = nullptr;
  wl_keyboard* keyboard_ = nullptr;
  wp_cursor_shape_device_v1* shape_dev_ = nullptr;
  xkb_context* xkb_ctx_ = nullptr;
  xkb_keymap* keymap_ = nullptr;
  xkb_state* xkb_state_ = nullptr;
  float px_ = 0, py_ = 0;
  Cursor cur_ = Cursor::Default;
  int repeat_rate_ = 25, repeat_delay_ = 400;
  uint32_t repeat_key_ = 0;
  EventLoop::TimerId repeat_timer_ = 0, repeat_first_ = 0;
  bool write_watch_ = false;
  bool ready_ = false;
};

}  // namespace ps
