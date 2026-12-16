// SPDX-License-Identifier: GPL-3.0-or-later
//
// The x grid of the native sampler's filter curve (app/filter_grid.h, used by params_screen.cpp draw_filter): the cutoff
// must sit exactly on one of the points and the points must crowd round it, where the old uniform-in-log grid (a step of
// about 1.15, 0.2 octave) left the cutoff between two points - up to ~1.7 dB off on the resonance peak and a shifting peak
// position. First run against the stub in the header (the old uniform grid) to see these fail, then against the real grid.
#include <doctest/doctest.h>

#include <o3os/app/filter_grid.h>

#include <cmath>

using namespace o3os;

namespace {

constexpr float kLo = 20.0f;
constexpr float kHi = 16000.0f;
constexpr unsigned kMaxN = 128;

}  // namespace

TEST_CASE("filter_grid: endpoints, exact cutoff point, non-decreasing, finite") {
  const float fcs[5] = {20.0f, 100.0f, 1000.0f, 14500.0f, 16000.0f};
  const unsigned ns[2] = {48, 97};
  float f[kMaxN];
  for (float fc : fcs) {
    for (unsigned n : ns) {
      app::filter_grid(f, n, fc, kLo, kHi);
      CHECK(f[0] == kLo);
      CHECK(f[n - 1] == kHi);
      CHECK(f[n / 2] == fc);  // the cutoff is on the middle point exactly
      bool has_fc = false;
      for (unsigned i = 0; i < n; ++i) {
        CHECK(std::isfinite(f[i]));
        if (f[i] == fc) {
          has_fc = true;
        }
        if (i + 1 < n) {
          CHECK(f[i + 1] >= f[i]);
        }
      }
      CHECK(has_fc);
    }
  }
}

TEST_CASE("filter_grid: the points crowd round the cutoff") {
  const unsigned n = 48;
  float f[kMaxN];
  app::filter_grid(f, n, 1000.0f, kLo, kHi);
  const unsigned m = n / 2;
  float max_ratio = 1.0f;
  for (unsigned i = m - 2; i < m + 3; ++i) {  // the six points around fc: f[m-2] .. f[m+3]
    const float ratio = f[i + 1] / f[i];
    if (ratio > max_ratio) {
      max_ratio = ratio;
    }
  }
  CHECK(max_ratio < 1.06f);  // the old uniform grid stepped 1.15
}

TEST_CASE("filter_grid: the cutoff is on a point where the old uniform grid misses it") {
  const unsigned n = 48;
  const float fc = 1000.0f;
  float f[kMaxN];
  app::filter_grid(f, n, fc, kLo, kHi);
  // The old grid of draw_filter: 20 * (16000/20)^(i/(n-1)), uniform in log frequency.
  for (unsigned i = 0; i < n; ++i) {
    const double f_old = 20.0 * std::pow(16000.0 / 20.0, static_cast<double>(i) / static_cast<double>(n - 1));
    CHECK(std::fabs(f_old - 1000.0) > 0.01);  // no old point within 0.01 Hz of the cutoff
  }
  CHECK(f[n / 2] == fc);  // the new grid has one exactly
}
