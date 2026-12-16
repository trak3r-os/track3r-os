// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Instrument Params page's graph block (app/params_layout.h): columns side by side, no overlap, inside the region,
// the right edges aligned, and nothing drawn for no views or a region too small.
#include <doctest/doctest.h>

#include <o3os/app/params_layout.h>

using namespace o3os;

namespace {
bool inside(const ui::Rect& a, const ui::Rect& o) {
  return a.x >= o.x && a.y >= o.y && a.x + a.w <= o.x + o.w && a.y + a.h <= o.y + o.h;
}
bool apart(const ui::Rect& a, const ui::Rect& b) {
  return a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y;
}
}  // namespace

TEST_CASE("params_layout: graph_top clears the rows and the card") {
  CHECK(app::graph_top(248, 180, 8) == 256);
  CHECK(app::graph_top(200, 232, 8) == 240);
  CHECK(app::graph_top(200, 200, 0) == 200);
}

TEST_CASE("params_layout: zero views, a region too small") {
  const ui::Rect region{20, 256, 760, 180};
  CHECK(app::graph_block(region, 0, 14, 8, 16, 16).n == 0u);
  CHECK(app::graph_block({20, 256, 760, 20}, 1, 14, 8, 16, 16).n == 0u);  // 6 px of canvas under the caption
  CHECK(app::graph_block({20, 256, 30, 180}, 3, 14, 8, 16, 16).n == 0u);   // 3 columns of 4 px
}

TEST_CASE("params_layout: one, two and three views") {
  const ui::Rect region{20, 256, 760, 180};
  for (unsigned views = 1; views <= 3; ++views) {
    const app::GraphBlock b = app::graph_block(region, views, 14, 8, 16, 16);
    CHECK(b.n == views);
    for (unsigned i = 0; i < b.n; ++i) {
      CHECK(inside(b.slot[i].head, region));
      CHECK(inside(b.slot[i].area, region));
      CHECK(b.slot[i].head.h == 14);
      CHECK(b.slot[i].area.y == b.slot[i].head.y + 14);
      CHECK(b.slot[i].area.h == 180 - 14);
      CHECK(b.slot[i].area.w == b.slot[i].head.w);
      for (unsigned j = i + 1; j < b.n; ++j) {
        CHECK(apart(b.slot[i].area, b.slot[j].area));
        CHECK(apart(b.slot[i].head, b.slot[j].head));
      }
    }
    CHECK(b.slot[b.n - 1u].area.x + b.slot[b.n - 1u].area.w == region.x + region.w);  // the right edges line up
  }
  CHECK(app::graph_block(region, 1, 14, 8, 16, 16).slot[0].area.w == 760);  // one view: the whole width
  const app::GraphBlock two = app::graph_block(region, 2, 14, 8, 16, 16);
  CHECK(two.slot[0].area.w == 376);  // about 380 px a view
  CHECK(two.slot[1].area.w == 376);
  CHECK(two.slot[1].area.x == 20 + 376 + 8);
}

TEST_CASE("params_layout: more views than the page's columns are capped") {
  const app::GraphBlock b = app::graph_block({0, 0, 800, 200}, 20, 14, 4, 16, 16);
  CHECK(b.n == app::kGraphMax);
}
