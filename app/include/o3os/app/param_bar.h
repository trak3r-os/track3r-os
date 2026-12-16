// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The parameter rows' bars on the Instrument Params screen (params_screen.cpp): where the fill runs, where a bipolar
// bar's zero tick sits and whether a default marker shows. Pure geometry over normalised positions (each norm clamped
// to [0, 1]), no heap, no libm. A unipolar bar fills from its left edge; a bipolar one (a descriptor with min < 0 < max,
// PANNING / TUNE / FINE TUNE) fills from its zero either way, so a negative value is visibly "some of the left half",
// not a quarter of the whole. The default marker shows where the descriptor's reset value sits, except at the very
// ends of a unipolar bar (a default of min or max would sit on the edge) and at the zero of a bipolar one (the tick is
// already there).

#include <cstdint>

namespace o3os::app {

struct ParamBarGeometry {
  int fill_x;       // the fill panel's left edge
  int fill_w;       // the fill panel's width (0 when a bipolar value sits exactly on its zero)
  bool bipolar;     // the bar runs both ways from its zero
  int zero_x;       // the zero tick's x (bipolar only; the bar's left edge when unipolar)
  bool has_default; // a default marker belongs on the bar
  int default_x;    // the default marker's x
};

inline float param_bar_clamp01(float n) noexcept {
  if (!(n > 0.0f)) {
    return 0.0f;  // also NaN
  }
  return n < 1.0f ? n : 1.0f;
}

// round(w * n) for a clamped n: static_cast<int>(w * n + 0.5f).
inline int param_bar_round(int w, float n) noexcept {
  return static_cast<int>(static_cast<float>(w) * n + 0.5f);
}

inline ParamBarGeometry param_bar_geometry(int x, int w, float norm_value, bool bipolar, float norm_zero, float norm_default) noexcept {
  const float nv = param_bar_clamp01(norm_value);
  const float nz = param_bar_clamp01(norm_zero);
  const float nd = param_bar_clamp01(norm_default);
  const int hi = x + (w > 0 ? w - 1 : 0);  // the rightmost pixel of the bar
  ParamBarGeometry g{};
  g.bipolar = bipolar;
  if (bipolar) {
    int z = x + param_bar_round(w, nz);
    if (z < x) {
      z = x;
    }
    if (z > hi) {
      z = hi;
    }
    const int v = x + param_bar_round(w, nv);
    g.zero_x = z;
    g.fill_x = v < z ? v : z;
    const int fw = v - z;
    g.fill_w = fw < 0 ? -fw : fw;
    const float dd = nd - nz;  // a default other than the zero
    g.has_default = dd > 0.03f || dd < -0.03f;
  } else {
    g.zero_x = x;
    g.fill_x = x;
    g.fill_w = param_bar_round(w, nv);
    g.has_default = nd >= 0.03f && nd <= 0.97f;
  }
  int dx = x + param_bar_round(w, nd);
  if (dx < x) {
    dx = x;
  }
  if (dx > hi) {
    dx = hi;
  }
  g.default_x = dx;
  return g;
}

struct EnumSegment {
  int x;
  int w;
};

// Segment `index` of `count` (1..16) in a bar of `w` px at `x`: equal segments one pixel apart, the last takes the rounding remainder so the right edge of the bar is
// filled; `index` is clamped to the last segment.
inline EnumSegment enum_segment(int x, int w, unsigned count, unsigned index) noexcept {
  if (count == 0u) {
    count = 1u;
  }
  if (index >= count) {
    index = count - 1u;
  }
  const int n = static_cast<int>(count);
  int seg = (w - (n - 1)) / n;
  if (seg < 1) {
    seg = 1;
  }
  const int sx = x + static_cast<int>(index) * (seg + 1);
  const int sw = index + 1u == count ? x + w - sx : seg;
  return {sx, sw < 1 ? 1 : sw};
}

// A two- or three-way choice (OFF/ON, 6581/8580, a three-way mode) is a switch, not a range: a short track of `count` cells of `cell` px at the bar's left edge and a knob in the
// cell of the current option (inset 2 px, so the knob reads as a part moving in a slot). The slot never exceeds the bar. `index` is clamped to the last cell.
struct SwitchGeometry {
  int track_x;
  int track_w;
  int knob_x;
  int knob_w;
};

inline SwitchGeometry switch_geometry(int x, int w, unsigned count, unsigned index, int cell = 16) noexcept {
  if (count < 2u) {
    count = 2u;
  }
  if (index >= count) {
    index = count - 1u;
  }
  const int n = static_cast<int>(count);
  int c = cell;
  if (c * n > w) {
    c = w / n;
  }
  if (c < 4) {
    c = 4;
  }
  const int kx = x + static_cast<int>(index) * c;
  return {x, c * n, kx + 2, c - 4};
}

}  // namespace o3os::app
