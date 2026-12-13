// SPDX-License-Identifier: MIT
// The design system: every spacing, radius, type size, icon size, duration and component dimension lives here.
// Modules read tokens from `Shell::ds`; nothing else in the code base should contain a styling literal.
// Tokens are derived from the active Theme plus the user's Config (font/anim/size scales, radius, opacity).
#pragma once
#include "core/scale.hpp"
#include <algorithm>
#include <cmath>

#include "core/config.hpp"
#include "ui/painter.hpp"

namespace ps {

struct Tokens {
  // ---- spacing scale (4px base, multiplied by the theme's `unit` / 4) ----------------------------------------------
  float sp1 = 4, sp2 = 8, sp3 = 12, sp4 = 16, sp5 = 24, sp6 = 32;

  // ---- corner radii ------------------------------------------------------------------------------------------------
  float r_xs = 6, r_sm = 10, r_md = 14, r_lg = 20, r_pill = 999;

  // ---- typography (sizes are pre-scale; Painter applies the user's font_scale) -----------------------------------
  TextStyle caption{11, 500}, label{12, 600}, body{13, 500}, body_b{13, 600}, title{15, 600}, head{19, 600}, display{34, 300};

  // ---- icons -------------------------------------------------------------------------------------------------------
  float ic_sm = 14, ic_md = 16, ic_lg = 20, ic_app = 36, ic_app_lg = 44;

  // ---- motion ------------------------------------------------------------------------------------------------------
  float anim_speed = 1;  // 0 disables animation entirely
  int dur_fast = 120, dur_base = 200, dur_slow = 320;
  int dur(int base_ms) const { return anim_speed <= 0.01f ? 0 : int(float(base_ms) / anim_speed); }

  // ---- surfaces ----------------------------------------------------------------------------------------------------
  bool shadows = true;
  float shadow_pad = 20;      // transparent room around floating cards: shadow falloff + slide animation travel
  float shadow_spread = 14;
  float shadow_alpha = 0.50f;
  float border_alpha = 0.10f; // hairline on glass
  float hover_alpha = 0.08f, press_alpha = 0.14f, dim_alpha = 0.60f;

  // ---- component dimensions ----------------------------------------------------------------------------------------
  float bar_scale = 1;
  float panel_w = 392;
  float launcher_w = 880, launcher_h = 560;
  float osd_w = 260;
  float toast_w = 360;
  float card_h = 64;          // control-center tile height
  float row_h = 40;
  float slider_h = 8, knob_r = 8;
};

inline float clampf(float v, float a, float b) { return std::min(std::max(v, a), b); }

inline Tokens make_tokens(const Theme& th, const Config& c) {
  Tokens t;
  const float u = std::max(2.f, th.unit) / 4.f;
  t.sp1 *= u, t.sp2 *= u, t.sp3 *= u, t.sp4 *= u, t.sp5 *= u, t.sp6 *= u;
  t.r_md = th.radius;
  t.r_sm = th.radius_small;
  t.r_xs = std::max(3.f, th.radius_small * 0.6f);
  t.r_lg = th.radius * 1.45f;
  t.anim_speed = clampf(c.anim_speed, 0.f, 3.f);
  t.shadows = c.shadows;
  if (!c.shadows) t.shadow_pad = 6;
  t.bar_scale = scale_clamp(c.bar_scale, kBarScaleRange);
  const float ps = scale_clamp(c.panel_scale, kPanelScaleRange);
  t.panel_w *= ps, t.launcher_w *= ps, t.launcher_h *= ps, t.osd_w *= ps, t.toast_w *= ps;
  return t;
}

// ---- easing ----------------------------------------------------------------------------------------------------------
inline float ease_out_cubic(float t) { t = 1 - t; return 1 - t * t * t; }
inline float ease_in_cubic(float t) { return t * t * t; }
inline float ease_in_out_cubic(float t) { return t < 0.5f ? 4 * t * t * t : 1 - std::pow(-2 * t + 2, 3.f) / 2; }
inline float ease_out_quint(float t) { t = 1 - t; return 1 - t * t * t * t * t; }

}  // namespace ps
