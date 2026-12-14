// SPDX-License-Identifier: MIT
// CPU / RAM usage ring: real /proc data, sampled every 2 s, eased between samples. Used by the bar modules (small, with a
// percentage beside it) and by the Control Center header (big gauges). Timers die with the widget.
#pragma once
#include <memory>

#include "ui/widget.hpp"

namespace ps {
class Shell;
std::unique_ptr<Widget> make_usage_ring(Shell& sh, bool cpu, float diameter, bool big);
}  // namespace ps
