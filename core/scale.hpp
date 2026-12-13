// SPDX-License-Identifier: MIT
// Percent <-> multiplier mapping for the UI size settings. The Settings app shows 0..100 %, where 50 % is the normal
// size (multiplier 1.0). The ends are real, safe multipliers, so 0 % is the smallest usable size, never zero.
#pragma once
#include <algorithm>
#include <cmath>

namespace ps {

struct ScaleRange {
  float lo, hi;  // multiplier at 0 % and at 100 %
};
inline constexpr ScaleRange kBarScaleRange{0.7f, 1.6f};
inline constexpr ScaleRange kPanelScaleRange{0.7f, 1.5f};
inline constexpr ScaleRange kFontScaleRange{0.7f, 1.6f};

inline float scale_clamp(float s, ScaleRange r) {
  if (!std::isfinite(s)) return 1.f;
  return std::clamp(s, r.lo, r.hi);
}
inline float scale_from_pct(float pct, ScaleRange r) {
  pct = std::clamp(pct, 0.f, 100.f);
  return pct <= 50.f ? r.lo + (1.f - r.lo) * (pct / 50.f) : 1.f + (r.hi - 1.f) * ((pct - 50.f) / 50.f);
}
inline float pct_from_scale(float s, ScaleRange r) {
  s = scale_clamp(s, r);
  return s <= 1.f ? 50.f * (s - r.lo) / (1.f - r.lo) : 50.f + 50.f * (s - 1.f) / (r.hi - 1.f);
}

}  // namespace ps
