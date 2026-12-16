// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The data area of a curve (host only, no ABI change). A view may overlay several curves in one canvas (the TB-303 draws its envelope over the resonance sweep, the
// env filter the other way round): the first curve carrying O3M_CURVE_AXES sets the plot's axes, and every curve with the SAME axes and ranges must be mapped into the
// same data area (the canvas inset by O3M_CURVE_MARGIN_*), whatever the order the view drew them in - otherwise an un-flagged curve is scaled to the whole canvas and
// spills over the axis labels. This header is the pure decision, so a unit test can call it without rendering.

#include <o3os/module/view.h>

#include <cstdint>

namespace o3os::app {

// The axes identity of a curve call: the two axis kinds and the four range ends. Two calls with equal keys share one data area.
struct CurveAxesKey {
  std::uint8_t x_axis;
  std::uint8_t y_axis;
  float x_lo;
  float x_hi;
  float y_lo;
  float y_hi;
};

// The call's key (only meaningful for a call with O3M_CURVE_AXES).
inline CurveAxesKey curve_axes_key(const module::CurveCall& c) noexcept {
  return CurveAxesKey{c.x_axis, c.y_axis, c.x_lo, c.x_hi, c.y_lo, c.y_hi};
}

// Whether the call's axes and ranges are exactly `key`'s.
inline bool curve_axes_key_equal(const module::CurveCall& c, const CurveAxesKey& key) noexcept {
  return c.x_axis == key.x_axis && c.y_axis == key.y_axis && c.x_lo == key.x_lo && c.x_hi == key.x_hi && c.y_lo == key.y_lo && c.y_hi == key.y_hi;
}

// Whether the call draws into the data area (the canvas inset by O3M_CURVE_MARGIN_*, true) or the whole canvas (false): a call with O3M_CURVE_AXES always does;
// a call without the flag does when `ref` - the first AXES curve of the same replay, null when the view drew none - has the same key. A call with neither keeps the
// whole canvas.
inline bool curve_uses_inset(const module::CurveCall& c, const CurveAxesKey* ref) noexcept {
  if ((c.flags & O3M_CURVE_AXES) != 0u) {
    return true;
  }
  return ref != nullptr && curve_axes_key_equal(c, *ref);
}

// The pre-pass of ModuleUi::replay(): walks the record once and remembers the FIRST curve carrying O3M_CURVE_AXES (its key), so the real replay can give every curve
// with the same key the same inset data area whatever order the view drew them in. Draws nothing.
class CurveScanSink final : public module::ViewSink {
 public:
  void fill(int, int, int, int, std::uint8_t) noexcept override {}
  void text(int, int, const char*, std::uint8_t, std::uint8_t) noexcept override {}
  void polyline(const std::int16_t*, std::uint32_t, std::uint8_t) noexcept override {}
  void curve(const module::CurveCall& c) noexcept override {
    if (!have_ && (c.flags & O3M_CURVE_AXES) != 0u) {
      key_ = curve_axes_key(c);
      have_ = true;
    }
  }
  const CurveAxesKey* key() const noexcept { return have_ ? &key_ : nullptr; }

 private:
  CurveAxesKey key_{};
  bool have_ = false;
};

}  // namespace o3os::app
