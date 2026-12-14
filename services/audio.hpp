// SPDX-License-Identifier: MIT
// Default-sink volume/mute via libpulse (works with PipeWire's pipewire-pulse and PulseAudio). libpulse's threaded
// mainloop runs one helper thread that sleeps in poll(); it only posts to an eventfd, all state lives on the main
// thread. Deviation from L2 ("one thread"), documented in the README: libpulse has no single-threaded fd API that
// does not require a custom mainloop vtable.
#pragma once
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "core/loop.hpp"
#include "core/signal.hpp"

namespace ps {

struct AudioDevice {
  std::string name, desc;
  bool is_default = false;
};

class Audio {
 public:
  explicit Audio(EventLoop& loop) : loop_(loop) {}
  ~Audio();
  bool start();
  bool available() const { return ready_; }
  float volume() const { return volume_; }  // 0..1 (can exceed 1.0 when boosted)
  bool muted() const { return muted_; }
  void set_volume(float v);
  void toggle_mute();
  // ---- input (default source) + device selection
  float in_volume() const { return in_volume_; }
  bool in_muted() const { return in_muted_; }
  bool has_input() const { return have_in_; }
  void set_in_volume(float v);
  void toggle_in_mute();
  const std::vector<AudioDevice>& sinks() const { return sinks_; }
  const std::vector<AudioDevice>& sources() const { return sources_; }
  void set_default_sink(const std::string& name);
  void set_default_source(const std::string& name);
  Signal changed;   // any state change
  Signal user_changed;  // change that happened because of this shell (drives OSD); external changes also OSD via `changed`

 private:
  struct Impl;
  void drain();
  EventLoop& loop_;
  Impl* impl_ = nullptr;
  bool ready_ = false;
  float volume_ = 0;
  bool muted_ = false;
  float in_volume_ = 0;
  bool in_muted_ = false, have_in_ = false;
  std::vector<AudioDevice> sinks_, sources_;
  Fd efd_;
};

}  // namespace ps
