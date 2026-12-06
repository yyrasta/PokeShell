// SPDX-License-Identifier: MIT
// Default-sink volume/mute via libpulse (works with PipeWire's pipewire-pulse and PulseAudio). libpulse's threaded
// mainloop runs one helper thread that sleeps in poll(); it only posts to an eventfd, all state lives on the main
// thread. Deviation from L2 ("one thread"), documented in the README: libpulse has no single-threaded fd API that
// does not require a custom mainloop vtable.
#pragma once
#include <atomic>
#include <mutex>
#include <string>

#include "core/loop.hpp"
#include "core/signal.hpp"

namespace ps {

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
  Fd efd_;
};

}  // namespace ps
