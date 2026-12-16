// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The Instrument Params page's shared composition (params_screen.cpp): the table and the context card share the top of the pane, and every graph of
// the page (a module's views, the sampler's filter / envelope / LFO curves, the sample's waveform) shares one block under them that runs the pane's
// whole useful width. Pure integer geometry, no heap, no theme: the caller passes the numbers its theme gives.
//
//   graph_top     where the block starts: under the last row AND under the context card, so the card never collides with a graph and the block
//                 does not move while the cursor moves (the card's height is fixed by its lines, not by the row under the cursor).
//   graph_block   splits the block's rectangle into columns side by side, one gap between them: `views` equal ones, or in the proportions `weights` gives (percent per view,
//                 0 = the view is not shown on this page); the last column takes the rounding remainder so the right edges line up. Each column has a caption strip on top (head) and the canvas under it (area).

#include <o3os/ui/renderer.h>

namespace o3os::app {

inline constexpr unsigned kGraphMax = 8;  // O3M_VIEWS_MAX: a module declares at most eight views

struct GraphSlot {
  unsigned view;  // the module view this column shows (its index; columns of a page with weights may skip a view)
  ui::Rect head;  // the caption strip: the title and the legend, above the canvas, never over the curves
  ui::Rect area;  // the canvas the curve (or the module's view) gets
};

struct GraphBlock {
  unsigned n;  // columns made: 0 for no views or a region too small for one
  GraphSlot slot[kGraphMax];
};

constexpr int graph_top(int rows_bottom, int card_bottom, int gap) noexcept {
  return (rows_bottom > card_bottom ? rows_bottom : card_bottom) + gap;
}

constexpr GraphBlock graph_block(const ui::Rect& region, unsigned views, int head_h, int gap, int min_w, int min_h,
                                 const unsigned* weights = nullptr) noexcept {
  GraphBlock b{};
  const unsigned total_views = views < kGraphMax ? views : kGraphMax;
  unsigned shown = 0, sum = 0;
  for (unsigned v = 0; v < total_views; ++v) {
    const unsigned wt = weights != nullptr ? weights[v] : 1u;
    shown += wt != 0u ? 1u : 0u;
    sum += wt;
  }
  if (shown == 0u || region.w <= 0 || region.h - head_h < min_h) {
    return b;
  }
  const int avail = region.w - static_cast<int>(shown - 1u) * gap;
  if (avail / static_cast<int>(shown) < min_w && weights == nullptr) {
    return b;
  }
  int x = region.x;
  unsigned k = 0;
  for (unsigned v = 0; v < total_views; ++v) {
    const unsigned wt = weights != nullptr ? weights[v] : 1u;
    if (wt == 0u) {
      continue;
    }
    const bool last = k + 1u == shown;
    const int cw = last ? region.x + region.w - x : avail * static_cast<int>(wt) / static_cast<int>(sum);
    if (cw < min_w) {
      return GraphBlock{};
    }
    b.slot[k].view = v;
    b.slot[k].head = {x, region.y, cw, head_h};
    b.slot[k].area = {x, region.y + head_h, cw, region.h - head_h};
    x += cw + gap;
    ++k;
  }
  b.n = k;
  return b;
}

}  // namespace o3os::app
