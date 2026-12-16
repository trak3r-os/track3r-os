// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The x positions of the native sampler's filter curve (params_screen.cpp draw_filter, the FILTER page): n ascending
// frequencies from lo to hi with the cutoff fc exactly on the middle point (index n/2) and the points crowded round it,
// so the resonance peak is drawn at its true height and position (the old uniform-in-log grid left the cutoff between two
// points, up to ~1.7 dB low at Q 5). Pure, allocation-free, no libm - a unit test calls it without rendering
// (tests/filter_grid_test.cpp).

#include <o3os/core/fast_math.h>

namespace o3os::app {

// f[0] == lo, f[n-1] == hi, f[n/2] == fc exactly, crowded round fc: left of it fc * 2^(log2(lo/fc) * a^1.6) with
// a = (m-i)/m running 1 -> 0, right of it fc * 2^(log2(hi/fc) * a^1.6) with a = (i-m)/(n-1-m) running 0 -> 1 (m = n/2),
// where a^1.6 = a <= 0 ? 0 : exp2_fast(1.6 * log2_fast(a)). fc is first clamped into [lo, hi]; f[0], f[n-1] and f[m]
// are set exactly at the end.
inline void filter_grid(float* f, unsigned n, float fc, float lo, float hi) noexcept {
  if (n < 2u) {
    return;
  }
  const float c = fc < lo ? lo : (fc > hi ? hi : fc);
  const unsigned m = n / 2;
  const float l_lo = core::log2_fast(lo / c);
  const float l_hi = core::log2_fast(hi / c);
  for (unsigned i = 0; i < m; ++i) {
    const float a = static_cast<float>(m - i) / static_cast<float>(m);
    const float e = a <= 0.0f ? 0.0f : core::exp2_fast(1.6f * core::log2_fast(a));
    f[i] = c * core::exp2_fast(l_lo * e);
  }
  for (unsigned i = m + 1; i < n; ++i) {
    const float a = static_cast<float>(i - m) / static_cast<float>(n - 1 - m);
    const float e = a <= 0.0f ? 0.0f : core::exp2_fast(1.6f * core::log2_fast(a));
    f[i] = c * core::exp2_fast(l_hi * e);
  }
  f[0] = lo;
  f[n - 1] = hi;
  f[m] = c;
}

}  // namespace o3os::app
