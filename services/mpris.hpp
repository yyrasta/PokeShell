// SPDX-License-Identifier: MIT
// Now-playing state from any MPRIS player on the session bus. Event driven: it re-reads only when a player appears,
// disappears or changes a property. Nothing runs (not even the bus connection) until a widget calls need(true).
#pragma once
#include <string>
#include <vector>

#include "core/signal.hpp"
#include "services/bus.hpp"

namespace ps {

class Mpris {
 public:
  explicit Mpris(EventLoop& loop) : loop_(loop) {}
  ~Mpris();
  void need(bool on);  // reference counted; the bus connection lives while at least one widget needs it

  bool active() const { return !player_.empty(); }
  bool playing() const { return playing_; }
  const std::string& title() const { return title_; }
  const std::string& artist() const { return artist_; }
  const std::string& player_name() const { return identity_; }
  void play_pause();
  void next();
  void previous();
  Signal changed;

  void refresh();

 private:
  void start();
  void stop();
  void call(const char* member);
  EventLoop& loop_;
  Bus bus_;
  std::vector<sd_bus_slot*> slots_;
  int users_ = 0;
  std::string player_, identity_, title_, artist_;
  bool playing_ = false;
};

}  // namespace ps
