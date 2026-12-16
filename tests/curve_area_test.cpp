// SPDX-License-Identifier: GPL-3.0-or-later
//
// The data area of an overlaid curve (app/curve_area.h, host only): a view may draw several curves in one canvas and only the first O3M_CURVE_AXES one carries the
// axes; every curve with the same axes and ranges must then use the same inset data area, whatever the order the view drew them in (the TB-303 and the env filter draw
// their two curves in opposite orders). The reference key comes from the real pre-pass sink (app::CurveScanSink, the one ModuleUi::replay runs before the render).
#include <doctest/doctest.h>

#include <o3os/app/curve_area.h>

#include <cstdint>

using namespace o3os;
using app::CurveAxesKey;
using app::CurveScanSink;
using app::curve_axes_key_equal;
using app::curve_uses_inset;

namespace {

module::CurveCall make_call(std::uint8_t flags, std::uint8_t x_axis, float x_lo, float x_hi, std::uint8_t y_axis, float y_lo, float y_hi) noexcept {
  module::CurveCall c{};
  c.n = 2;
  c.x_axis = x_axis;
  c.y_axis = y_axis;
  c.flags = flags;
  c.color = 1;
  c.x_lo = x_lo;
  c.x_hi = x_hi;
  c.y_lo = y_lo;
  c.y_hi = y_hi;
  return c;
}

}  // namespace

TEST_CASE("curve_area: an AXES curve and an un-flagged curve with the same key both use the inset") {
  const module::CurveCall axes = make_call(O3M_CURVE_AXES, O3M_AXIS_LOG_FREQ, 20.0f, 20000.0f, O3M_AXIS_DB, -60.0f, 0.0f);
  const module::CurveCall plain = make_call(0, O3M_AXIS_LOG_FREQ, 20.0f, 20000.0f, O3M_AXIS_DB, -60.0f, 0.0f);

  SUBCASE("axes first, un-flagged second (env filter order)") {
    CurveScanSink sink;
    sink.curve(axes);
    sink.curve(plain);
    const CurveAxesKey* ref = sink.key();
    CHECK(ref != nullptr);
    CHECK(curve_uses_inset(axes, ref));
    CHECK(curve_uses_inset(plain, ref));
  }

  SUBCASE("un-flagged first, axes second (TB-303 order)") {
    CurveScanSink sink;
    sink.curve(plain);
    sink.curve(axes);
    const CurveAxesKey* ref = sink.key();
    CHECK(ref != nullptr);
    CHECK(curve_uses_inset(plain, ref));
    CHECK(curve_uses_inset(axes, ref));
  }
}

TEST_CASE("curve_area: an un-flagged curve with a different key uses the whole canvas") {
  const module::CurveCall axes = make_call(O3M_CURVE_AXES, O3M_AXIS_LOG_FREQ, 20.0f, 20000.0f, O3M_AXIS_DB, -60.0f, 0.0f);
  CurveScanSink sink;
  sink.curve(axes);
  const CurveAxesKey* ref = sink.key();
  CHECK(ref != nullptr);

  CHECK_FALSE(curve_uses_inset(make_call(0, O3M_AXIS_LINEAR, 20.0f, 20000.0f, O3M_AXIS_DB, -60.0f, 0.0f), ref));   // another x axis kind
  CHECK_FALSE(curve_uses_inset(make_call(0, O3M_AXIS_LOG_FREQ, 20.0f, 20000.0f, O3M_AXIS_LINEAR, -60.0f, 0.0f), ref));  // another y axis kind
  CHECK_FALSE(curve_uses_inset(make_call(0, O3M_AXIS_LOG_FREQ, 20.0f, 18000.0f, O3M_AXIS_DB, -60.0f, 0.0f), ref));     // another x range
  CHECK_FALSE(curve_uses_inset(make_call(0, O3M_AXIS_LOG_FREQ, 20.0f, 20000.0f, O3M_AXIS_DB, -48.0f, 0.0f), ref));    // another y range
  CHECK(curve_uses_inset(make_call(0, O3M_AXIS_LOG_FREQ, 20.0f, 20000.0f, O3M_AXIS_DB, -60.0f, 0.0f), ref));          // the same key
  CHECK(curve_uses_inset(axes, ref));                                                                             // the flag alone
}

TEST_CASE("curve_area: with no AXES curve at all the pre-pass has no key and the curve uses the whole canvas") {
  const module::CurveCall plain = make_call(0, O3M_AXIS_LINEAR, 0.0f, 1.0f, O3M_AXIS_LINEAR, 0.0f, 1.0f);
  CurveScanSink sink;
  sink.curve(plain);
  const CurveAxesKey* ref = sink.key();
  CHECK(ref == nullptr);
  CHECK_FALSE(curve_uses_inset(plain, ref));
  CHECK(curve_uses_inset(make_call(O3M_CURVE_AXES, O3M_AXIS_LINEAR, 0.0f, 1.0f, O3M_AXIS_LINEAR, 0.0f, 1.0f), ref));  // the flag alone, still
}

TEST_CASE("curve_area: a second AXES curve with the same key as the first still uses the inset") {
  const module::CurveCall axes = make_call(O3M_CURVE_AXES, O3M_AXIS_LOG_FREQ, 20.0f, 20000.0f, O3M_AXIS_DB, -60.0f, 0.0f);
  const module::CurveCall axes_again = make_call(O3M_CURVE_AXES, O3M_AXIS_LOG_FREQ, 20.0f, 20000.0f, O3M_AXIS_DB, -60.0f, 0.0f);
  const module::CurveCall plain = make_call(0, O3M_AXIS_LOG_FREQ, 20.0f, 20000.0f, O3M_AXIS_DB, -60.0f, 0.0f);
  CurveScanSink sink;
  sink.curve(axes);
  sink.curve(axes_again);
  sink.curve(plain);
  const CurveAxesKey* ref = sink.key();
  CHECK(ref != nullptr);
  if (ref == nullptr) { return; }
  CHECK(curve_axes_key_equal(axes, *ref));  // the reference stays the FIRST AXES curve's key
  CHECK(curve_uses_inset(axes, ref));
  CHECK(curve_uses_inset(axes_again, ref));
  CHECK(curve_uses_inset(plain, ref));
}
