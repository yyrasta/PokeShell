// SPDX-License-Identifier: MIT
#include "modules/usage_ring.hpp"

#include <algorithm>
#include <cstdio>
#include <functional>

#include "core/util.hpp"
#include "modules/shell.hpp"
#include "services/sysinfo.hpp"
#include "ui/ring.hpp"

namespace ps {

namespace {
// Child widget whose destructor runs `fn`: lets a module release timers when its tree goes away.
struct DestroyGuard : Widget {
  std::function<void()> f;
  ~DestroyGuard() override {
    if (f) f();
  }
};
}  // namespace

std::unique_ptr<Widget> make_usage_ring(Shell& sh, bool cpu, float d, bool big) {
  const Theme& th = sh.theme;
  auto ring = std::make_unique<RingW>();
  ring->d = d;
  ring->fg = cpu ? th.accent : th.accent.mix(th.ok, 0.35f);
  ring->track = th.text.with_alpha(0.14f);
  ring->text = th.text;
  ring->show_text = big;
  if (big) ring->label = cpu ? "CPU" : "RAM";
  ring->thickness = big ? 6 : 0;
  RingW* rp = ring.get();

  std::unique_ptr<Widget> out;
  Label* side = nullptr;
  {
    auto box = std::make_unique<Box>(true, 5);
    box->adopt(std::move(ring));
    if (!big) {
      auto l = std::make_unique<Label>("0%", TextStyle{12, 600, true}, th.text);
      side = l.get();
      box->adopt(std::move(l));
    }
    out = std::move(box);
  }
  if (side) rp->on_value = [side](float v) { side->set_text(std::to_string(int(v * 100 + 0.5f)) + "%"); };

  struct S {
    unsigned long long idle = 0, total = 0;
    float from = 0, target = 0;
    uint64_t tw = 0;
  };
  auto st = std::make_shared<S>();
  Animator* an = &sh.anim;
  auto sample = [rp, st, cpu, an] {
    float target = st->target;
    if (cpu) {
      std::string t;
      if (read_file("/proc/stat", t)) {
        unsigned long long u, n, s, i, io, irq, sirq, stl;
        if (std::sscanf(t.c_str(), "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &u, &n, &s, &i, &io, &irq, &sirq, &stl) == 8) {
          const unsigned long long idle = i + io, total = u + n + s + i + io + irq + sirq + stl;
          if (st->total && total > st->total) target = 1.f - float(idle - st->idle) / float(total - st->total);
          st->idle = idle;
          st->total = total;
        }
      }
    } else {
      target = float(SysInfo::mem_percent()) / 100.f;
    }
    target = std::clamp(target, 0.f, 1.f);
    if (std::abs(target - rp->value) < 0.005f) return;
    if (st->tw) an->cancel(st->tw);
    st->from = rp->value;
    st->target = target;
    st->tw = an->run(350, ease_out_cubic, [rp, st](float t) {
      rp->value = st->from + (st->target - st->from) * t;
      if (rp->on_value) rp->on_value(rp->value);
      rp->invalidate();
    });
  };
  sample();
  auto id = sh.loop.add_timer(2000, 2000, sample, 500);
  EventLoop* lp = &sh.loop;
  auto g = std::make_unique<DestroyGuard>();
  g->f = [lp, id, st, an] {
    lp->cancel_timer(id);
    if (st->tw) an->cancel(st->tw);
  };
  static_cast<Box&>(*out).adopt(std::move(g));
  return out;
}

}  // namespace ps
