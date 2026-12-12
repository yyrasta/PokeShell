// SPDX-License-Identifier: MIT
#include "services/compositor.hpp"

#include <cstdlib>

#include "services/hypr.hpp"
#include "services/niri.hpp"

namespace ps {

std::unique_ptr<Compositor> make_compositor(EventLoop& loop, const std::string& pref) {
  auto env = [](const char* n) { const char* v = std::getenv(n); return v && *v; };
  if (pref == "niri" || (pref != "hyprland" && env("NIRI_SOCKET"))) return std::make_unique<Niri>(loop);
  return std::make_unique<Hypr>(loop);
}

}  // namespace ps
