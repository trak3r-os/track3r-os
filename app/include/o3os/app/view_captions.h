// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The caption strip above each module view on the Instrument Params page: a title and, where the view overlays two curves, a legend that names each
// curve by its colour. The module ABI has no view names (a .tmod declares only view_count; module.json's view names stay in the source), so the OS
// keeps one table of the built-in modules, keyed by the file stem the module loads under, in the order their view_draw paints them. A module that is
// not in the table (any module from the card) gets the generic "VIEW n" (and "VIEW n/N" for several): the index is the one fact that is always true.
// Nothing here is per-synth logic in the renderer: the table is data, and one lookup serves the page.

#include <o3os/ui/style.h>

#include <cstring>

namespace o3os::app {

struct ViewCaption {
  const char* title;  // nullptr: generic
  const char* key_a;  // the legend: a swatch in `col_a` and the word, nullptr for none
  ui::Color col_a;
  const char* key_b;
  ui::Color col_b;
};

namespace detail {

struct CaptionRow {
  const char* stem;
  unsigned view;
  ViewCaption caption;
};

inline constexpr CaptionRow kCaptions[] = {
    {"tb303", 0, {"FILTER RESPONSE", "BASE", ui::Color::Instr, "ENV PEAK", ui::Color::Fx}},
    {"tb303", 1, {"CUTOFF ENVELOPE", nullptr, ui::Color::Text, nullptr, ui::Color::Text}},
    {"chip", 0, {"WAVE", nullptr, ui::Color::Text, nullptr, ui::Color::Text}},
    {"chip", 1, {"ENVELOPE", nullptr, ui::Color::Text, nullptr, ui::Color::Text}},
    {"sid", 0, {"WAVE", nullptr, ui::Color::Text, nullptr, ui::Color::Text}},
    {"sid", 1, {"ENVELOPE", nullptr, ui::Color::Text, nullptr, ui::Color::Text}},
    {"sid", 2, {"FILTER RESPONSE", nullptr, ui::Color::Text, nullptr, ui::Color::Text}},
    {"fm", 0, {"ALGORITHM", nullptr, ui::Color::Text, nullptr, ui::Color::Text}},
    {"fm", 1, {"OPERATOR ENVELOPES", nullptr, ui::Color::Text, nullptr, ui::Color::Text}},
    {"biquad", 0, {"FILTER RESPONSE", nullptr, ui::Color::Text, nullptr, ui::Color::Text}},
    {"envfilter", 0, {"FILTER RESPONSE", "BASE", ui::Color::Fx, "OPEN", ui::Color::Accent}},
    {"fold", 0, {"TRANSFER CURVE", nullptr, ui::Color::Text, nullptr, ui::Color::Text}},
};

}  // namespace detail

// How wide each view of a page is, in percent of the block (0: not shown on that page). The page decides which graph leads: the one the parameters under the cursor shape
// takes the larger share, and the geometry stays put while the cursor moves inside the page. A module or page the table does not know gets equal columns.
struct WeightRow {
  const char* stem;
  unsigned page;  // the module's own page (o3m_page order)
  unsigned pct[4];
};

inline constexpr WeightRow kWeights[] = {
    {"tb303", 0, {60, 40, 0, 0}},  {"tb303", 1, {60, 40, 0, 0}},                                         //
    {"chip", 0, {65, 35, 0, 0}},   {"chip", 1, {35, 65, 0, 0}},                                          // TONE: the wave leads; ENV: the envelope
    {"chip", 2, {50, 50, 0, 0}},   {"chip", 3, {50, 50, 0, 0}},                                          //
    {"sid", 0, {65, 35, 0, 0}},    {"sid", 1, {35, 65, 0, 0}},   {"sid", 2, {0, 35, 65, 0}},  {"sid", 3, {50, 50, 0, 0}},  // views: wave, envelope, filter
    {"fm", 0, {40, 60, 0, 0}},     {"fm", 1, {40, 60, 0, 0}},    {"fm", 2, {40, 60, 0, 0}},   {"fm", 3, {40, 60, 0, 0}},   // algorithm, then the four envelopes
};

// Fills `out[0..views)` with the percentages of `page` of `stem`; false (and `out` untouched) when the table has no row: the caller keeps equal columns.
inline bool view_weights(const char* stem, unsigned page, unsigned views, unsigned* out) noexcept {
  if (stem == nullptr || views == 0u || views > 4u) {
    return false;
  }
  for (const WeightRow& row : kWeights) {
    if (row.page == page && std::strcmp(row.stem, stem) == 0) {
      for (unsigned v = 0; v < views; ++v) {
        out[v] = row.pct[v];
      }
      return true;
    }
  }
  return false;
}

// The table's caption for view `view` of the module loaded as `stem`, or nullptr (the caller then writes the generic one).
inline const ViewCaption* view_caption(const char* stem, unsigned view) noexcept {
  if (stem == nullptr) {
    return nullptr;
  }
  for (const detail::CaptionRow& row : detail::kCaptions) {
    if (row.view == view && std::strcmp(row.stem, stem) == 0) {
      return &row.caption;
    }
  }
  return nullptr;
}

}  // namespace o3os::app
