// SPDX-License-Identifier: GPL-3.0-or-later
//
// The parameter rows' bars (app/param_bar.h, drawn by params_screen.cpp): the fill's edge and width, the zero tick of
// a bipolar bar and the default marker's rules, over norms clamped to [0, 1]. PANNING (-50..50) at -24 st is norm 0.26
// with its zero at 0.5, so on a 160 px bar at x=100 the fill runs from 100 + round(160 * 0.26) = 142 to the zero at 180.
#include <doctest/doctest.h>

#include <o3os/app/param_bar.h>

using namespace o3os;

TEST_CASE("param_bar: unipolar fill, out-of-range norms clamped") {
  const app::ParamBarGeometry g0 = app::param_bar_geometry(100, 160, 0.0f, false, 0.5f, 0.5f);
  CHECK(g0.fill_x == 100);
  CHECK(g0.fill_w == 0);
  CHECK(!g0.bipolar);
  CHECK(g0.zero_x == 100);

  const app::ParamBarGeometry gh = app::param_bar_geometry(100, 160, 0.5f, false, 0.0f, 0.5f);
  CHECK(gh.fill_x == 100);
  CHECK(gh.fill_w == 80);

  const app::ParamBarGeometry g1 = app::param_bar_geometry(100, 160, 1.0f, false, 0.0f, 0.5f);
  CHECK(g1.fill_x == 100);
  CHECK(g1.fill_w == 160);

  const app::ParamBarGeometry gneg = app::param_bar_geometry(100, 160, -0.5f, false, 0.0f, 0.5f);
  CHECK(gneg.fill_w == 0);
  const app::ParamBarGeometry gover = app::param_bar_geometry(100, 160, 1.5f, false, 0.0f, 0.5f);
  CHECK(gover.fill_w == 160);
}

TEST_CASE("param_bar: unipolar default marker rules") {
  // a default at 0 or 1 sits on the bar's edge: no marker; 0.5: yes
  CHECK(!app::param_bar_geometry(100, 160, 0.5f, false, 0.0f, 0.0f).has_default);
  CHECK(!app::param_bar_geometry(100, 160, 0.5f, false, 0.0f, 1.0f).has_default);
  const app::ParamBarGeometry g = app::param_bar_geometry(100, 160, 0.5f, false, 0.0f, 0.5f);
  CHECK(g.has_default);
  CHECK(g.default_x == 180);
  // the [0.03, 0.97] band is inclusive
  CHECK(app::param_bar_geometry(100, 160, 0.5f, false, 0.0f, 0.03f).has_default);
  CHECK(app::param_bar_geometry(100, 160, 0.5f, false, 0.0f, 0.97f).has_default);
  CHECK(!app::param_bar_geometry(100, 160, 0.5f, false, 0.0f, 0.02f).has_default);
  CHECK(!app::param_bar_geometry(100, 160, 0.5f, false, 0.0f, 0.98f).has_default);
  // default_x is clamped into the bar
  CHECK(app::param_bar_geometry(100, 160, 0.5f, false, 0.0f, 1.0f).default_x == 259);
  CHECK(app::param_bar_geometry(100, 160, 0.5f, false, 0.0f, 0.0f).default_x == 100);
}

TEST_CASE("param_bar: bipolar PANNING -50..50, zero at norm 0.5, w=160, x=100") {
  // -24 st: norm 0.26, the fill runs left from the zero
  const app::ParamBarGeometry g = app::param_bar_geometry(100, 160, 0.26f, true, 0.5f, 0.5f);
  CHECK(g.bipolar);
  CHECK(g.zero_x == 180);
  CHECK(g.fill_x == 142);
  CHECK(g.fill_w == 38);

  // +24 st: norm 0.74, the fill runs right of the zero
  const app::ParamBarGeometry gp = app::param_bar_geometry(100, 160, 0.74f, true, 0.5f, 0.5f);
  CHECK(gp.zero_x == 180);
  CHECK(gp.fill_x == 180);
  CHECK(gp.fill_w == 38);

  // exactly zero: no fill, the tick shows
  const app::ParamBarGeometry gz = app::param_bar_geometry(100, 160, 0.5f, true, 0.5f, 0.5f);
  CHECK(gz.fill_x == 180);
  CHECK(gz.fill_w == 0);

  // out-of-range norms clamp: the fill stops at the bar's edges
  const app::ParamBarGeometry glo = app::param_bar_geometry(100, 160, -1.0f, true, 0.5f, 0.5f);
  CHECK(glo.fill_x == 100);
  CHECK(glo.fill_w == 80);
  const app::ParamBarGeometry ghi = app::param_bar_geometry(100, 160, 2.0f, true, 0.5f, 0.5f);
  CHECK(ghi.fill_x == 180);
  CHECK(ghi.fill_w == 80);

  // the zero itself is clamped into the bar
  CHECK(app::param_bar_geometry(100, 160, 0.5f, true, 1.0f, 0.5f).zero_x == 259);
  CHECK(app::param_bar_geometry(100, 160, 0.5f, true, 0.0f, 0.5f).zero_x == 100);
}

TEST_CASE("param_bar: bipolar default marker rules") {
  // a default at the zero: no marker (the tick is already there)
  CHECK(!app::param_bar_geometry(100, 160, 0.26f, true, 0.5f, 0.5f).has_default);
  // a default away from the zero by more than 0.03: yes
  const app::ParamBarGeometry g = app::param_bar_geometry(100, 160, 0.26f, true, 0.5f, 0.8f);
  CHECK(g.has_default);
  CHECK(g.default_x == 228);  // 100 + round(160 * 0.8)
  const app::ParamBarGeometry gl = app::param_bar_geometry(100, 160, 0.26f, true, 0.5f, 0.2f);
  CHECK(gl.has_default);
  CHECK(gl.default_x == 132);  // 100 + round(160 * 0.2)
  CHECK(app::param_bar_geometry(100, 160, 0.26f, true, 0.5f, 0.54f).has_default);
  CHECK(!app::param_bar_geometry(100, 160, 0.26f, true, 0.5f, 0.52f).has_default);
}

TEST_CASE("param_bar: enum segments") {
  // count 2 on a 160 px bar at x=100: {100,79} then {180,80}, the last takes the rounding remainder
  const app::EnumSegment s20 = app::enum_segment(100, 160, 2u, 0u);
  CHECK(s20.x == 100);
  CHECK(s20.w == 79);
  const app::EnumSegment s21 = app::enum_segment(100, 160, 2u, 1u);
  CHECK(s21.x == 180);
  CHECK(s21.w == 80);

  // counts 3, 12 and 16: every segment inside [100, 260), ascending, no overlap, the last ends at 260
  const unsigned counts[] = {3u, 12u, 16u};
  for (const unsigned count : counts) {
    int prev_end = 100;
    for (unsigned k = 0; k < count; ++k) {
      const app::EnumSegment s = app::enum_segment(100, 160, count, k);
      CHECK(s.x >= 100);
      CHECK(s.x + s.w <= 260);
      CHECK(s.x >= prev_end);  // ascending, no overlap (the segments sit one pixel apart)
      CHECK(s.w >= 1);
      prev_end = s.x + s.w;
    }
    const app::EnumSegment last = app::enum_segment(100, 160, count, count - 1u);
    CHECK(last.x + last.w == 260);
  }

  // an out-of-range index clamps to the last segment
  const app::EnumSegment cl = app::enum_segment(100, 160, 3u, 99u);
  const app::EnumSegment l2 = app::enum_segment(100, 160, 3u, 2u);
  CHECK(cl.x == l2.x);
  CHECK(cl.w == l2.w);

  // count 0 behaves as 1: the whole bar
  const app::EnumSegment z = app::enum_segment(100, 160, 0u, 0u);
  CHECK(z.x == 100);
  CHECK(z.w == 160);
}

TEST_CASE("param_bar: a two- or three-way choice is a switch: a slot of `count` cells and a knob in the current one") {
  const app::SwitchGeometry off = app::switch_geometry(100, 160, 2u, 0u);
  CHECK(off.track_x == 100);
  CHECK(off.track_w == 32);
  CHECK(off.knob_x == 102);
  CHECK(off.knob_w == 12);
  const app::SwitchGeometry on = app::switch_geometry(100, 160, 2u, 1u);
  CHECK(on.track_w == 32);
  CHECK(on.knob_x == 118);  // the second cell, inset 2
  // three positions: the knob always inside the slot, never touching its ends
  for (unsigned k = 0; k < 3u; ++k) {
    const app::SwitchGeometry g = app::switch_geometry(100, 160, 3u, k);
    CHECK(g.track_w == 48);
    CHECK(g.knob_x >= g.track_x + 2);
    CHECK(g.knob_x + g.knob_w <= g.track_x + g.track_w - 2);
  }
  // an index past the end clamps to the last cell; a narrow bar shrinks the cells to fit
  CHECK(app::switch_geometry(100, 160, 2u, 9u).knob_x == on.knob_x);
  const app::SwitchGeometry narrow = app::switch_geometry(100, 20, 2u, 1u);
  CHECK(narrow.track_w <= 20);
  CHECK(narrow.knob_w >= 1);
}
