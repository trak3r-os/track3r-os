// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The shared layout pieces of the three sample screens (Wave, Sample edit, Record), drawn per the kit's geometry
// (build-sample-ui/kit/IMPLEMENTACION.md): the marker badge of a lane's strip, the value cells of a readout, the
// numeric info-items row and the time ruler under a wave. Private to app/src. No heap.

#include "sample_text.h"

#include <o3os/core/fixed_string.h>
#include <o3os/ui/components.h>
#include <o3os/ui/plot/wave_view.h>
#include <o3os/ui/renderer.h>

#include <cstdint>
#include <cstring>

namespace o3os::app {

// The sample screens' lane: 12..788 from y=68, a 21 px marker strip at the top, the wave under it, an 18 px ruler.
inline constexpr int kKitLaneX = 12;
inline constexpr int kKitLaneW = 776;
inline constexpr int kKitMarkStrip = 21;
inline constexpr int kKitRulerH = 18;

// A marker badge in the lane's strip: a filled plate with centred Label text, clamped inside the lane.
inline void draw_marker(ui::Renderer& r, int cx, int y, const char* label, ui::Color fill, ui::Color ink) noexcept {
  const int w = r.text_width(label, ui::Face::Label) + 12;
  int x = cx - w / 2;
  if (x < kKitLaneX) {
    x = kKitLaneX;
  }
  if (x + w > kKitLaneX + kKitLaneW) {
    x = kKitLaneX + kKitLaneW - w;
  }
  r.panel({x, y, w, 17}, fill);
  r.text(x + 6, y, label, ink, ui::Face::Label);
}

// One value cell of a readout: the key in Label, the value in Display when it fits (10 chars in a 194 px cell), the
// sub-line in Micro at the bottom. The selected cell is the Sel plate with the Accent bar at its left edge.
inline void draw_value_cell(ui::Renderer& r, const ui::Rect& cell, const char* key, const char* value, const char* sub, bool sel, bool dim) noexcept {
  if (sel) {
    r.panel(cell, ui::Color::Sel);
    r.panel({cell.x, cell.y, 4, cell.h}, ui::Color::Accent);
  } else if (cell.x > kKitLaneX) {
    r.panel({cell.x, cell.y, 1, cell.h}, ui::Color::Empty);
  }
  const ui::Color ink = sel ? ui::Color::SelText : (dim ? ui::Color::TextDim : ui::Color::Text);
  r.text(cell.x + 12, cell.y + 5, key, sel ? ui::Color::SelText : ui::Color::TextDim, ui::Face::Label);
  if (std::strlen(value) <= 10u) {
    r.text(cell.x + 12, cell.y + 21, value, ink, ui::Face::Display);
  } else {
    r.text(cell.x + 12, cell.y + 27, value, ink, ui::Face::Data);
  }
  if (sub != nullptr && sub[0] != '\0') {
    r.text(cell.x + 12, cell.y + cell.h - 13, sub, sel ? ui::Color::SelText : ui::Color::TextDim, ui::Face::Micro);
  }
}

// The numeric help row: n items spread over the width, each "KEY value" (the value in Data, the key dim in Label).
inline void draw_info_items(ui::Renderer& r, int y, unsigned n, const char* const* keys, const char* const* vals, const ui::Color* cols) noexcept {
  for (unsigned i = 0; i < n; ++i) {
    const int x = 16 + static_cast<int>(776u / n * i);
    r.text(x, y, keys[i], ui::Color::TextDim, ui::Face::Label);
    r.text(x + r.text_width(keys[i], ui::Face::Label) + 10, y + 1, vals[i], cols[i], ui::Face::Data);
  }
}

// The time ruler under a wave rect: a tick every 1/32 of the lane (longer every 4th) and a label every 1/4 of the
// visible window in seconds of the real rate (int64 maths; the window's end is exclusive).
inline void draw_kit_ruler(ui::Renderer& r, const ui::Rect& wave, std::uint32_t first, std::uint32_t span, std::uint32_t rate) noexcept {
  const int ry = wave.y + wave.h;
  for (unsigned i = 0; i <= 32u; ++i) {
    const int x = wave.x + static_cast<int>(static_cast<unsigned>(wave.w - 1) * i / 32u);
    r.panel({x, ry, 1, i % 4u == 0u ? 5 : 2}, ui::Color::TextDim);
    if (i % 8u == 0u) {
      const std::uint32_t frame = first + static_cast<std::uint32_t>(static_cast<std::uint64_t>(span) * i / 32u);
      core::FixedString<16> s;
      append_seconds(s, frame, rate);
      const int tw = r.text_width(s.c_str(), ui::Face::Micro);
      int tx = x - tw / 2;
      if (i == 0u) {
        tx = wave.x;
      } else if (i == 32u) {
        tx = wave.x + wave.w - tw;
      }
      r.text(tx, ry + 6, s.c_str(), ui::Color::TextDim, ui::Face::Micro);
    }
  }
}

}  // namespace o3os::app
