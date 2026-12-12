// SPDX-License-Identifier: MIT
// Tween runner. One 16 ms timer exists ONLY while at least one tween is running, so an idle shell never wakes up.
#pragma once
#include <cstdint>
#include <functional>
#include <vector>

#include "core/loop.hpp"
#include "core/util.hpp"

namespace ps {

class Animator {
 public:
  using Step = std::function<void(float)>;  // receives eased progress 0..1
  explicit Animator(EventLoop& l) : loop_(l) {}
  ~Animator() { stop_timer(); }
  Animator(const Animator&) = delete;
  Animator& operator=(const Animator&) = delete;

  // dur_ms == 0 completes immediately (animations disabled).
  uint64_t run(int dur_ms, float (*ease)(float), Step step, std::function<void()> done = {}) {
    const uint64_t id = ++next_;
    if (dur_ms <= 0) {
      step(1.f);
      if (done) done();
      return id;
    }
    items_.push_back({id, mono_ms(), dur_ms, ease, std::move(step), std::move(done)});
    step_item(items_.back(), 0.f);
    if (!timer_) timer_ = loop_.add_timer(16, 16, [this] { tick(); }, 2);
    return id;
  }
  void cancel(uint64_t id) {  // no callbacks fire
    std::erase_if(items_, [&](const Item& i) { return i.id == id; });
    if (items_.empty()) stop_timer();
  }
  bool active() const { return !items_.empty(); }

 private:
  struct Item {
    uint64_t id, start;
    int dur;
    float (*ease)(float);
    Step step;
    std::function<void()> done;
  };
  static void step_item(Item& i, float t) { i.step(i.ease ? i.ease(t) : t); }
  void tick() {
    const uint64_t now = mono_ms();
    std::vector<std::function<void()>> finished;
    for (size_t k = 0; k < items_.size();) {
      Item& i = items_[k];
      float t = float(now - i.start) / float(i.dur);
      if (t >= 1.f) {
        i.step(1.f);
        if (i.done) finished.push_back(std::move(i.done));
        items_.erase(items_.begin() + long(k));
      } else {
        step_item(i, t);
        ++k;
      }
    }
    if (items_.empty()) stop_timer();
    for (auto& f : finished) f();
  }
  void stop_timer() {
    if (timer_) loop_.cancel_timer(timer_);
    timer_ = 0;
  }
  EventLoop& loop_;
  std::vector<Item> items_;
  uint64_t next_ = 0;
  uint64_t timer_ = 0;
};

}  // namespace ps
