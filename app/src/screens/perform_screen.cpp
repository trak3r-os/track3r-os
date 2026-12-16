// SPDX-License-Identifier: GPL-3.0-or-later
#include <o3os/app/screens/perform_screen.h>

#include <o3os/app/chrome.h>
#include <o3os/app/frame.h>
#include <o3os/app/pad_lights.h>
#include <o3os/app/text_format.h>
#include <o3os/app/track_state.h>
#include <o3os/core/fixed_string.h>
#include <o3os/model/project.h>
#include <o3os/ui/components.h>

namespace o3os::app {

using ui::Color;
using ui::Face;
using ui::Rect;
using ui::Renderer;

namespace {

constexpr int kCellPitches = 3;  // a row of a slot is three rows of the pane tall: a pad's worth of target

struct PerformLayout {
  Frame frame;
  int col_w;
  int x0;
  int name_y;    // the slot's number and FX name (two rows of the pane)
  int cells_y;   // the first of the four rows
  int cell_h;
  int bottom_y;  // the last two rows of the pane: the track boxes, or the TRACKS layer's summary
  int track_w;
};

PerformLayout make_layout(const ui::Theme& theme) noexcept {
  const ui::Metrics& m = theme.metrics;
  PerformLayout l{};
  l.frame = make_frame(theme, kFrameRows);
  l.col_w = (ui::kScreenW - 2 * m.border) / static_cast<int>(seq::kPerfSlots);
  l.x0 = (ui::kScreenW - l.col_w * static_cast<int>(seq::kPerfSlots)) / 2;
  l.name_y = l.frame.pane.y;
  l.cells_y = l.frame.pane.y + 2 * l.frame.row_pitch;
  l.cell_h = kCellPitches * l.frame.row_pitch;
  l.bottom_y = l.cells_y + static_cast<int>(seq::kPerfRows) * l.cell_h;
  l.track_w = (ui::kScreenW - 2 * m.pad) / static_cast<int>(seq::kPerfTracks);
  return l;
}

// The text of a slot's cell: "OFF" on row 0, "CC" on the selected cell of a slot in CC mode, else the value
// (the live one on the selected row, the stored one otherwise), with the FX's own representation.
void slot_value_text(const seq::PerformBank& bank, unsigned slot, unsigned row, bool sel, char (&out)[8]) noexcept {
  const seq::PerfFx fx = bank.fx(slot);
  if (fx == seq::PerfFx::None) {
    out[0] = '-';
    out[1] = '-';
    out[2] = '-';
    out[3] = '\0';
  } else if (bank.cc_mode(slot) && sel) {
    out[0] = 'C';
    out[1] = 'C';
    out[2] = '\0';
  } else if (row == 0u) {
    out[0] = 'O';
    out[1] = 'F';
    out[2] = 'F';
    out[3] = '\0';
  } else {
    seq::perf_value_text(fx, sel ? bank.live(slot) : bank.stored(slot, row), out);
  }
}

// Data-face text centred in a cell.
void cell_text(Renderer& r, const ui::Theme& t, const Rect& cell, const char* text, Color ink) noexcept {
  const ui::FontGeometry d = t.geometry(Face::Data);
  r.text(cell.x + (cell.w - r.text_width(text, Face::Data)) / 2, cell.y + (cell.h - d.cell_h) / 2, text, ink, Face::Data);
}

// Label-face text centred in a box.
void label_text(Renderer& r, const ui::Theme& t, const Rect& box, const char* text, Color ink) noexcept {
  r.text(box.x + (box.w - r.text_width(text, Face::Label)) / 2, ui::caps_y(t, Face::Label, box.y, box.h), text, ink, Face::Label);
}

// A one-pixel outline around a rectangle.
void outline(Renderer& r, const Rect& rc, Color c, int thick) noexcept {
  r.panel({rc.x, rc.y, rc.w, thick}, c);
  r.panel({rc.x, rc.y + rc.h - thick, rc.w, thick}, c);
  r.panel({rc.x, rc.y, thick, rc.h}, c);
  r.panel({rc.x + rc.w - thick, rc.y, thick, rc.h}, c);
}

// The number of tracks the layer affects, and the first held slot (kPerfSlots when none). A pad of a slot with no FX does
// nothing (pad_down keeps its row 0, pad_up ends nothing), so it is not counted as held, like the cell mark.
void bank_counts(const seq::PerformBank& bank, unsigned& affected, unsigned& held_slot, unsigned& held_count) noexcept {
  affected = 0;
  held_slot = seq::kPerfSlots;
  held_count = 0;
  for (unsigned tr = 0; tr < seq::kPerfTracks; ++tr) {
    affected += bank.affected(tr) ? 1u : 0u;
  }
  for (unsigned s = 0; s < seq::kPerfSlots; ++s) {
    if (bank.held(s) && bank.fx(s) != seq::PerfFx::None) {
      ++held_count;
      if (held_slot == seq::kPerfSlots) {
        held_slot = s;
      }
    }
  }
}

// ---- Perform 1 · SLOTS -------------------------------------------------------------------------------------------------------------------------------------

// The header band is the contextual one: what is in force right now (the TRACKS layer, a held pad, EDIT, no
// tracks, else the active FX and the scene). The permanent help is gone from here.
void render_slots_header(const Model& model, Renderer& r, const PerformLayout& l, const seq::PerformBank* bank,
                         bool tracks_layer, unsigned affected, unsigned held_slot, unsigned held_count) noexcept {
  const ui::Theme& t = r.theme();
  const ui::Metrics& m = t.metrics;
  const Frame& f = l.frame;
  const int y = ui::caps_y(t, Face::Label, f.header.y, f.header.h);
  const int right_x = ui::kScreenW - m.pad;
  if (bank == nullptr) {
    r.text(m.pad, y, "NO ENGINE: THE SLOTS ARE NOT WIRED", Color::ChromeDim, Face::Label);
    return;
  }
  if (tracks_layer) {
    r.text(m.pad, y, "TRACKS", Color::ChromeText, Face::Label);
    r.text(m.pad + r.text_width("TRACKS", Face::Label) + 2 * m.gap, y, "FX ON / MUTE / MUTE MODE / SOLO", Color::ChromeDim, Face::Label);
    core::FixedString<16> pick;
    pick.assign("PICK ");
    if (model.perform->pick != 0u) {
      append_dec(pick, model.perform->pick, 2);
    } else {
      pick.append("--");
    }
    r.text(right_x - r.text_width(pick.c_str(), Face::Label), y, pick.c_str(), Color::ChromeText, Face::Label);
    return;
  }
  if (held_count != 0u) {
    const seq::PerfFx fx = bank->fx(held_slot);
    core::FixedString<48> left;
    left.assign("HELD ");
    append_dec(left, held_slot + 1u, 2);
    left.append(" ");
    left.append(seq::perf_info(fx).name);
    left.append("  LIVE ");
    char v[8];
    seq::perf_value_text(fx, bank->live(held_slot), v);
    left.append(v);
    if (held_count > 1u) {
      left.append("  +");
      append_uint(left, held_count - 1u);
    }
    r.text(m.pad, y, left.c_str(), Color::ChromeText, Face::Label);
    // What the release loads back: the stored value of the row (LATCH on), or OFF when the FX ends at the release
    // (LATCH off: PerformBank::pad_up ends the slot whatever the value the encoder made of the held row).
    core::FixedString<24> rel;
    rel.assign("RELEASE ");
    const unsigned row = bank->row(held_slot);
    if (!bank->latch()) {
      rel.append("OFF");
    } else {
      char sv[8];
      seq::perf_value_text(fx, bank->stored(held_slot, row), sv);
      rel.append(sv);
    }
    r.text(right_x - r.text_width(rel.c_str(), Face::Label), y, rel.c_str(), Color::ChromeText, Face::Label);
    return;
  }
  if (bank->edit()) {
    const unsigned es = bank->edit_slot();
    const seq::PerfFx fx = bank->fx(es);
    const Rect chip = {m.pad, f.header.y + 3, r.text_width("EDIT", Face::Label) + 2 * m.gap, f.header.h - 6};
    int cw = ui::badge(r, chip, "EDIT", Color::Accent, Color::AccentText, Face::Label);
    core::FixedString<48> left;
    append_dec(left, es + 1u, 2);
    left.append(" ");
    left.append(seq::perf_info(fx).name);
    left.append("  SAVED ");
    char sv[8];
    seq::perf_value_text(fx, bank->stored(es, bank->row(es)), sv);
    left.append(sv);
    r.text(m.pad + cw + 2 * m.gap, y, left.c_str(), Color::ChromeText, Face::Label);
    const char* hint = "PAD + ENC  WRITE VALUE";
    r.text(right_x - r.text_width(hint, Face::Label), y, hint, Color::ChromeDim, Face::Label);
    return;
  }
  if (affected == 0u) {
    unsigned ready = 0;
    for (unsigned s = 0; s < seq::kPerfSlots; ++s) {
      ready += bank->active(s) ? 1u : 0u;
    }
    const Rect chip = {m.pad, f.header.y + 3, r.text_width("NO TRACKS", Face::Label) + 2 * m.gap, f.header.h - 6};
    const int cw = ui::badge(r, chip, "NO TRACKS", Color::Accent, Color::AccentText, Face::Label);
    r.text(m.pad + cw + 2 * m.gap, y, "HOLD SHIFT + TOP ROW TO SELECT TRACKS", Color::ChromeDim, Face::Label);
    core::FixedString<16> fxr;
    fxr.assign("FX READY ");
    append_dec(fxr, ready, 2);
    r.text(right_x - r.text_width(fxr.c_str(), Face::Label), y, fxr.c_str(), Color::ChromeText, Face::Label);
    return;
  }
  // At rest: the count of FX in force, their names and values, and the scene in force.
  unsigned active = 0;
  for (unsigned s = 0; s < seq::kPerfSlots; ++s) {
    active += bank->active(s) ? 1u : 0u;
  }
  core::FixedString<8> n;
  n.assign("FX ");
  append_dec(n, active, 2);
  int x = m.pad;
  r.text(x, y, n.c_str(), Color::ChromeText, Face::Label);
  x += r.text_width(n.c_str(), Face::Label) + m.gap;
  r.panel({x, f.header.y + 4, 1, f.header.h - 8}, Color::ChromeDim);
  x += m.gap + m.gap;
  unsigned shown = 0;
  for (unsigned s = 0; s < seq::kPerfSlots && shown < 3u; ++s) {
    if (!bank->active(s)) {
      continue;
    }
    core::FixedString<24> entry;
    entry.append(seq::perf_info(bank->fx(s)).name);
    entry.append(" ");
    char v[8];
    seq::perf_value_text(bank->fx(s), bank->live(s), v);
    entry.append(v);
    if (x + r.text_width(entry.c_str(), Face::Label) > right_x - 8 * m.gap) {
      break;
    }
    r.text(x, y, entry.c_str(), Color::ChromeText, Face::Label);
    x += r.text_width(entry.c_str(), Face::Label) + 2 * m.gap;
    ++shown;
  }
  if (active > shown) {
    core::FixedString<8> more;
    more.assign("+");
    append_uint(more, active - shown);
    r.text(x, y, more.c_str(), Color::ChromeDim, Face::Label);
  }
  for (unsigned i = 0; i < seq::kPerfScenes; ++i) {
    if (bank->scene_matches(i)) {
      core::FixedString<16> sc;
      sc.assign("SCENE ");
      append_uint(sc, i + 1u);
      r.text(right_x - r.text_width(sc.c_str(), Face::Label), y, sc.c_str(), Color::ChromeText, Face::Label);
      break;
    }
  }
}

// The twelve slot columns: number and FX name over four rows of target (OFF and three values).
void render_slot_columns(Renderer& r, Rect covered, const PerformLayout& l, const seq::PerformBank& bank, unsigned affected) noexcept {
  const ui::Theme& t = r.theme();
  const ui::Metrics& m = t.metrics;
  const Frame& f = l.frame;
  const Hidden hidden{covered};
  const int pitch = f.row_pitch;
  const bool edit = bank.edit();
  const bool prepared_only = affected == 0u;  // FX ready but no track assigned: blue, not green
  const int data_h = t.geometry(Face::Data).cell_h;
  const int label_w = t.geometry(Face::Label).cell_w;

  for (unsigned s = 0; s < seq::kPerfSlots; ++s) {
    const int x = l.x0 + static_cast<int>(s) * l.col_w;
    const seq::PerfFx fx = bank.fx(s);
    const seq::PerfFxInfo& info = seq::perf_info(fx);
    const bool is_edit_slot = edit && s == bank.edit_slot();
    const Rect head = {x + 1, l.name_y, l.col_w - 2, 2 * pitch};
    if (!hidden(head)) {
      if (is_edit_slot) {
        r.panel(head, Color::Accent);
      }
      core::FixedString<8> num;
      append_dec(num, s + 1u, 2);
      const Color num_ink = is_edit_slot ? Color::AccentText : (bank.active(s) ? Color::Play : Color::TextDim);
      r.text(x + (l.col_w - 2 * label_w) / 2, ui::caps_y(t, Face::Label, l.name_y, pitch), num.c_str(), num_ink, Face::Label);
      const Color name_ink = is_edit_slot ? Color::AccentText : (bank.active(s) ? Color::Play : (fx == seq::PerfFx::None || !info.live ? Color::TextDim : Color::Text));
      r.text(x + (l.col_w - r.text_width(info.name, Face::Label)) / 2, ui::caps_y(t, Face::Label, l.name_y + pitch, pitch), info.name, name_ink, Face::Label);
    }
    for (unsigned row = 0; row < seq::kPerfRows; ++row) {
      const Rect cell = {x + 2, l.cells_y + static_cast<int>(row) * l.cell_h + 2, l.col_w - 4, l.cell_h - 4};
      if (hidden(cell)) {
        continue;
      }
      const bool sel = fx != seq::PerfFx::None && bank.row(s) == row;
      const bool on = sel && bank.active(s);
      const bool held = sel && bank.held(s);
      Color fill = Color::Pane;
      Color ink = row == 0u ? Color::TextDim : Color::Text;
      if (sel && row != 0u) {
        // EDIT highlights only the chosen column; the other slots keep green (in force) or blue (prepared).
        fill = is_edit_slot ? Color::Accent : (on ? (prepared_only ? Color::Sel : Color::Play) : Color::Sel);
        ink = is_edit_slot ? Color::AccentText : (on ? (prepared_only ? Color::SelText : Color::PlayText) : Color::SelText);
      }
      // The cells are inset by 2 px from the column, so the gap between them is the separation; no outline goes under
      // the fill (a flat panel over the same rectangle would cover it, and its draws cost display-list words).
      r.panel(cell, fill);
      if (held) {
        outline(r, cell, Color::SelText, 2 * m.border);  // a pad is down in this slot: the white mark
      }
      if (is_edit_slot) {
        outline(r, cell, Color::Accent, m.border);
      }
      char text[8];
      slot_value_text(bank, s, row, sel, text);
      if (sel && row != 0u) {
        cell_text(r, t, cell, text, ink);
      } else {
        r.text(cell.x + (cell.w - r.text_width(text, Face::Data)) / 2, cell.y + (cell.h - data_h) / 2, text, ink, Face::Data);
      }
    }
  }
  // The row numbers 1..3 at the right edge of the value rows, in the ink of the last column's cell when that one is filled.
  const unsigned last = seq::kPerfSlots - 1u;
  const bool last_edit = edit && bank.edit_slot() == last;
  for (unsigned row = 1; row < seq::kPerfRows; ++row) {
    const Rect cell = {l.x0, l.cells_y + static_cast<int>(row) * l.cell_h, l.col_w * static_cast<int>(seq::kPerfSlots), l.cell_h};
    if (hidden(cell)) {
      continue;
    }
    Color rn_ink = Color::TextDim;
    if (bank.fx(last) != seq::PerfFx::None && bank.row(last) == row) {
      rn_ink = last_edit ? Color::AccentText : (bank.active(last) ? (affected == 0u ? Color::SelText : Color::PlayText) : Color::SelText);
    }
    char rn[2] = {static_cast<char>('0' + row), '\0'};
    r.text(l.x0 + l.col_w * static_cast<int>(seq::kPerfSlots) - label_w - m.border - 1, ui::caps_y(t, Face::Label, cell.y, cell.h), rn, rn_ink, Face::Label);
  }
}

// The boxes T1..T12: ON green, MUTED orange, OFF quiet; a track on another pattern shows it ("07", ">07" blinking while it waits).
void render_track_boxes(const Model& model, const ViewState& view, Renderer& r, Rect covered, const PerformLayout& l, const seq::PerformBank& bank) noexcept {
  const ui::Theme& t = r.theme();
  const ui::Metrics& m = t.metrics;
  const Frame& f = l.frame;
  const Hidden hidden{covered};
  for (unsigned tr = 0; tr < seq::kPerfTracks; ++tr) {
    const Rect box = {m.pad + static_cast<int>(tr) * l.track_w + 2, l.bottom_y + 2, l.track_w - 4, 2 * f.row_pitch - 4};
    if (hidden(box)) {
      continue;
    }
    const bool on = bank.affected(tr);
    const bool muted = model.project != nullptr && model.project->track(tr) != nullptr && (model.project->track(tr)->flags & model::kTrackMute) != 0u;
    const Color fill = muted ? Color::Accent : (on ? Color::Play : Color::Pane);
    const Color ink = muted ? Color::AccentText : (on ? Color::PlayText : Color::TextDim);
    r.panel(box, fill);
    if (!muted && !on) {
      outline(r, box, Color::Empty, m.border);
    }
    core::FixedString<8> name;
    name.assign("T");
    append_uint(name, tr + 1u);
    label_text(r, t, {box.x, box.y, box.w, box.h / 2}, name.c_str(), ink);
    const char* state = muted ? "MUTED" : (on ? "ON" : "OFF");
    const std::uint32_t pw = view.play.playing ? view.track_pat[tr] : 0u;
    core::FixedString<8> pat;
    if (!muted && on && ((pw & 0x10000u) != 0u || (pw & 0xFFu) != 0u)) {
      const bool waits = (pw & 0x10000u) != 0u;
      const unsigned id = waits ? (pw >> 8) & 0xFFu : pw & 0xFFu;
      if (!waits || view.blink) {
        if (waits) {
          pat.assign(">");
        }
        if (id == 0u) {
          pat.append("SG");
        } else {
          pat.append(id < 10u ? "0" : "");
          append_uint(pat, id);
        }
        state = pat.c_str();
      }
    }
    label_text(r, t, {box.x, box.y + box.h / 2, box.w, box.h / 2}, state, ink);
  }
}

// The TRACKS layer of the pads (a lone Shift hold): twelve columns T1..T12 and four rows, FX ON / MUTE / MUTE MODE / SOLO,
// with a summary of the tracks at the bottom.
void render_tracks_layer(const Model& model, const ViewState& view, Renderer& r, Rect covered, const PerformLayout& l, const seq::PerformBank& bank) noexcept {
  const ui::Theme& t = r.theme();
  const ui::Metrics& m = t.metrics;
  const Hidden hidden{covered};
  const int pitch = l.frame.row_pitch;
  const unsigned active = model.project != nullptr ? static_cast<unsigned>(model.project->active_tracks()) : 0u;
  static constexpr const char* kModeName[kMuteModes] = {"NOW", "BAR", "PAT"};

  for (unsigned tr = 0; tr < seq::kPerfTracks; ++tr) {
    const int x = l.x0 + static_cast<int>(tr) * l.col_w;
    const Rect lab = {x + 1, l.name_y, l.col_w - 2, 2 * pitch};
    if (hidden(lab)) {
      continue;
    }
    const TrackLamp lamp = tr < active ? track_lamp(model, tr) : TrackLamp{};
    core::FixedString<8> name;
    name.assign("T");
    append_uint(name, tr + 1u);
    const Color ink = bank.affected(tr) ? Color::Play : (lamp.muted ? Color::Accent : Color::TextDim);
    label_text(r, t, lab, name.c_str(), ink);
  }
  for (unsigned row = 0; row < seq::kPerfRows; ++row) {
    for (unsigned tr = 0; tr < seq::kPerfTracks; ++tr) {
      const int x = l.x0 + static_cast<int>(tr) * l.col_w;
      const Rect cell = {x + 2, l.cells_y + static_cast<int>(row) * l.cell_h + 2, l.col_w - 4, l.cell_h - 4};
      if (hidden(cell)) {
        continue;
      }
      const TrackLamp lamp = tr < active ? track_lamp(model, tr) : TrackLamp{};
      Color fill = Color::Pane;
      Color ink = Color::TextDim;
      const char* text = "";
      if (row == 0u) {
        const bool on = bank.affected(tr);
        fill = on ? Color::Play : Color::Pane;
        ink = on ? Color::PlayText : Color::TextDim;
        text = on ? "ON" : "OFF";
      } else if (row == 1u) {
        text = "MUTE";
        if (lamp.mute_pending) {
          text = "PEND";
          if (view.blink) {
            fill = Color::Accent;
            ink = Color::AccentText;
          }
        } else if (lamp.muted) {
          fill = Color::Accent;
          ink = Color::AccentText;
          text = "MUTED";
        } else if (lamp.solo_silenced) {
          fill = Color::Sel;
          ink = Color::SelText;
          text = "SOLO";
        }
      } else if (row == 2u) {
        text = kModeName[static_cast<unsigned>(lamp.mode)];
        if (lamp.mode == MuteMode::Pattern) {
          fill = Color::Play;
          ink = Color::PlayText;
        } else if (lamp.mode == MuteMode::Bar) {
          fill = Color::Sel;
          ink = Color::SelText;
        }
      } else {
        text = "SOLO";
        if (lamp.soloed) {
          fill = Color::Play;
          ink = Color::PlayText;
        }
      }
      r.panel(cell, fill);
      outline(r, cell, Color::Empty, m.border);
      if (fill != Color::Pane) {
        r.panel(cell, fill);
      }
      cell_text(r, t, cell, text, ink);
    }
  }
  // The summary: the tracks that are on, muted and soloed.
  const Rect sum = {m.pad, l.bottom_y, ui::kScreenW - 2 * m.pad, 2 * pitch};
  if (!hidden(sum)) {
    const int y = ui::caps_y(t, Face::Label, sum.y, sum.h);
    int x = sum.x;
    r.text(x, y, "FX ON", Color::TextDim, Face::Label);
    x += r.text_width("FX ON", Face::Label) + m.gap;
    for (unsigned tr = 0; tr < seq::kPerfTracks; ++tr) {
      if (bank.affected(tr)) {
        core::FixedString<8> tn;
        tn.assign("T");
        append_uint(tn, tr + 1u);
        r.text(x, y, tn.c_str(), Color::Play, Face::Label);
        x += r.text_width(tn.c_str(), Face::Label) + m.gap;
      }
    }
    bool any_muted = false;
    for (unsigned tr = 0; tr < active; ++tr) {
      any_muted = any_muted || track_lamp(model, tr).muted;
    }
    if (any_muted) {
      r.text(x, y, "MUTED", Color::TextDim, Face::Label);
      x += r.text_width("MUTED", Face::Label) + m.gap;
      for (unsigned tr = 0; tr < seq::kPerfTracks && tr < active; ++tr) {
        if (track_lamp(model, tr).muted) {
          core::FixedString<8> tn;
          tn.assign("T");
          append_uint(tn, tr + 1u);
          r.text(x, y, tn.c_str(), Color::Accent, Face::Label);
          x += r.text_width(tn.c_str(), Face::Label) + m.gap;
        }
      }
    }
    core::FixedString<40> solo;
    solo.assign("SOLO");
    unsigned n_solo = 0;
    for (unsigned tr = 0; tr < seq::kPerfTracks && tr < active; ++tr) {
      if (track_lamp(model, tr).soloed) {
        solo.append(" T");
        append_uint(solo, tr + 1u);
        ++n_solo;
      }
    }
    if (n_solo != 0u) {
      r.text(sum.x + sum.w - r.text_width(solo.c_str(), Face::Label), y, solo.c_str(), Color::Play, Face::Label);
    }
  }
}

// ---- Perform 2 · DJ ----------------------------------------------------------------------------------------------------------------------------------------

// The encoder's effective function, named on the strip.
const char* enc_function(const ViewState& view) noexcept {
  const DjState& dj = view.dj;
  if (dj.scr == DjScr::On) {
    return "SCRATCH";
  }
  if (dj.scr == DjScr::Tape) {
    return "TAPE STOP";
  }
  if (dj.filt_pad) {
    return "FILTER";
  }
  if (view.shift) {
    return "FINE XFADE";
  }
  return "CROSSFADE";
}

// The DJ header band: NOW and NEXT (with the transition in force and how far its sweep is), the bank at the right.
void render_dj_header(const ViewState& view, Renderer& r, const PerformLayout& l, bool tracks_assign) noexcept {
  const ui::Theme& t = r.theme();
  const ui::Metrics& m = t.metrics;
  const Frame& f = l.frame;
  const int y = ui::caps_y(t, Face::Label, f.header.y, f.header.h);
  const int right_x = ui::kScreenW - m.pad;
  int x = m.pad;
  core::FixedString<24> now;
  now.assign("NOW ");
  append_dec(now, view.dj_now(), 2);
  r.text(x, y, now.c_str(), Color::ChromeText, Face::Label);
  x += r.text_width(now.c_str(), Face::Label) + m.gap;
  r.text(x, y, ">", Color::ChromeDim, Face::Label);
  x += r.text_width(">", Face::Label) + m.gap;
  core::FixedString<24> next;
  next.assign("NEXT ");
  if (view.edit.queued_pattern != 0u) {
    append_dec(next, view.edit.queued_pattern, 2);
  } else {
    next.append("--");
  }
  r.text(x, y, next.c_str(), view.edit.queued_pattern != 0u ? Color::SelText : Color::ChromeDim, Face::Label);
  x += r.text_width(next.c_str(), Face::Label) + 2 * m.gap;
  if (tracks_assign) {
    const char* a = "ASSIGN  THRU > A > B";
    r.text(x, y, a, Color::ChromeDim, Face::Label);
    const char* tr = "TRACKS";
    r.text(right_x - r.text_width(tr, Face::Label), y, tr, Color::ChromeText, Face::Label);
  } else if (view.dj.trans.kind != DjTrans::None) {
    const DjTransition& tr = view.dj.trans;
    core::FixedString<24> ttext;
    ttext.assign(tr.kind == DjTrans::Hp ? "TRANS HP " : (tr.kind == DjTrans::Lp ? "TRANS LP " : "TRANS ECHO "));
    if (tr.kind == DjTrans::Echo) {
      ttext.append(tr.echo ? "ON" : "ARMED");
    } else {
      append_uint(ttext, tr.pct);
      ttext.append("%");
    }
    const int tw = r.text_width(ttext.c_str(), Face::Label);
    r.panel({x - m.gap / 2, f.header.y + 3, tw + m.gap, f.header.h - 6}, Color::Accent);
    r.text(x, y, ttext.c_str(), Color::AccentText, Face::Label);
    if (tr.kind != DjTrans::Echo) {  // the sweep's progress as a small bar
      const int bw = 96;
      const int bx = x + tw + m.gap;
      const int by = f.header.y + f.header.h / 2 - 3;
      r.panel({bx, by, bw, 6}, Color::Pane);
      r.panel({bx, by, tr.pct * bw / 100, 6}, Color::Accent);
    }
  }
  if (!tracks_assign) {
    core::FixedString<16> bank;
    bank.assign("BANK ");
    append_dec(bank, view.dj_bank() + 1u, 2);
    r.text(right_x - r.text_width(bank.c_str(), Face::Label), y, bank.c_str(), Color::ChromeText, Face::Label);
  }
}

// Row 1 of the pane: the twelve patterns of the bank, or (while Shift assigns the groups) the tracks' T / A / B / THRU.
void render_dj_patterns(const Model& model, const ViewState& view, Renderer& r, Rect covered, const PerformLayout& l, bool tracks_assign) noexcept {
  const ui::Theme& t = r.theme();
  const ui::Metrics& m = t.metrics;
  const Hidden hidden{covered};
  const int left = m.pad;
  const int width = ui::kScreenW - 2 * m.pad;
  const Rect row = {left, l.frame.pane.y, width, 2 * l.frame.row_pitch};
  if (hidden(row)) {
    return;
  }
  const int cw = width / static_cast<int>(kDjBankSize);
  for (unsigned col = 0; col < kDjBankSize; ++col) {
    const Rect cell = {left + static_cast<int>(col) * cw + 2, row.y + 2, cw - 4, row.h - 4};
    if (hidden(cell)) {
      continue;
    }
    if (tracks_assign) {
      const DjGroup g = view.dj.group_of(col);
      const Color fill = g == DjGroup::A ? Color::Play : (g == DjGroup::B ? Color::Accent : Color::Pane);
      const Color ink = g == DjGroup::A ? Color::PlayText : (g == DjGroup::B ? Color::AccentText : Color::TextDim);
      r.panel(cell, fill);
      if (fill == Color::Pane) {
        outline(r, cell, Color::Empty, m.border);
      }
      core::FixedString<8> tn;
      tn.assign("T");
      append_uint(tn, col + 1u);
      label_text(r, t, {cell.x, cell.y, cell.w, cell.h / 2}, tn.c_str(), ink);
      label_text(r, t, {cell.x, cell.y + cell.h / 2, cell.w, cell.h / 2}, g == DjGroup::A ? "A" : (g == DjGroup::B ? "B" : "THRU"), ink);
    } else {
      const unsigned id = view.dj_bank() * kDjBankSize + col + 1u;
      if (id > 255u) {
        continue;
      }
      core::FixedString<8> num;
      if (id < 100u) {
        append_dec(num, id, 2);
      } else {
        append_uint(num, id);
      }
      const bool exists = model.project != nullptr && model.project->pattern(id) != nullptr;
      const bool is_now = id == view.dj_now();
      const bool is_next = id == view.edit.queued_pattern;
      Color fill = Color::Pane;
      Color ink = exists ? Color::Text : Color::TextDim;
      if (is_now) {
        fill = Color::Text;
        ink = Color::Pane;
      } else if (is_next) {
        fill = Color::Sel;
        ink = Color::SelText;
      }
      r.panel(cell, fill);
      if (fill == Color::Pane) {
        outline(r, cell, Color::Empty, m.border);
      }
      label_text(r, t, {cell.x, cell.y, cell.w, cell.h / 2}, num.c_str(), ink);
      const char* tag = is_now ? "NOW" : (is_next ? "NEXT" : "");
      if (tag[0] != '\0') {
        r.text(cell.x + (cell.w - r.text_width(tag, Face::Micro)) / 2, ui::caps_y(t, Face::Micro, cell.y + cell.h / 2, cell.h / 2), tag, ink, Face::Micro);
      }
    }
  }
}

// The two group zones: the letter, the tracks (summarised with +N), the big gain percentage and the gain bar.
void render_dj_zones(const ViewState& view, Renderer& r, Rect covered, const PerformLayout& l) noexcept {
  const ui::Theme& t = r.theme();
  const ui::Metrics& m = t.metrics;
  const Hidden hidden{covered};
  const int left = m.pad;
  const int width = ui::kScreenW - 2 * m.pad;
  const Rect row = {left, l.frame.pane.y + 2 * l.frame.row_pitch, width, 3 * l.frame.row_pitch};
  if (hidden(row)) {
    return;
  }
  const DjState& dj = view.dj;
  const int half = (width - m.gap) / 2;
  for (unsigned side = 0; side < 2u; ++side) {
    const DjGroup g = side == 0u ? DjGroup::A : DjGroup::B;
    const Rect z = {left + static_cast<int>(side) * (half + m.gap), row.y, half, row.h};
    if (hidden(z)) {
      continue;
    }
    const Color gc = g == DjGroup::A ? Color::Play : Color::Accent;
    r.panel(z, Color::Pane);
    r.panel({z.x, z.y, 2 * m.border, z.h}, gc);  // the group's edge
    const unsigned level = dj_level(g, dj.pos, dj.curve);
    const unsigned pct = level * 100u / 255u;
    r.text(z.x + 3 * m.border, ui::caps_y(t, Face::Display, z.y, z.h / 2), g == DjGroup::A ? "A" : "B", gc, Face::Display);
    core::FixedString<40> tracks;
    unsigned n = 0;
    for (unsigned tr = 0; tr < kDjTracks; ++tr) {
      if (dj.group_of(tr) == g) {
        if (n < 4u) {
          if (n != 0u) {
            tracks.append(" ");
          }
          tracks.append("T");
          append_uint(tracks, tr + 1u);
        }
        ++n;
      }
    }
    if (n == 0u) {
      tracks.assign("NONE");
    } else if (n > 4u) {
      tracks.append(" +");
      append_uint(tracks, n - 4u);
    }
    r.text(z.x + 3 * m.border + t.geometry(Face::Display).cell_w + m.gap, ui::caps_y(t, Face::Label, z.y, z.h / 2), tracks.c_str(), n == 0u ? Color::TextDim : Color::Text, Face::Label);
    if (n == 0u) {
      const char* hint = "SHIFT + PAD 1-12 TO ASSIGN";
      r.text(z.x + 3 * m.border, ui::caps_y(t, Face::Label, z.y + z.h / 2, z.h / 2), hint, Color::TextDim, Face::Label);
    }
    core::FixedString<8> p;
    append_uint(p, pct);
    p.append("%");
    r.text(z.x + z.w - m.gap - r.text_width(p.c_str(), Face::Display), ui::caps_y(t, Face::Display, z.y, z.h / 2), p.c_str(), gc, Face::Display);
    r.panel({z.x + 2, z.y + z.h - 8, z.w - 4, 6}, Color::Empty);  // the gain bar: the fader's cut of the group
    r.panel({z.x + 2, z.y + z.h - 8, (z.w - 4) * static_cast<int>(level) / 255, 6}, gc);
  }
}

// The twelve pads of row 2, mirrored: A 1/4 1/8 1/16 1/32 ECHO CUT | CUT ECHO 1/32 1/16 1/8 1/4 B.
void render_dj_fx_row(const ViewState& view, Renderer& r, Rect covered, const PerformLayout& l) noexcept {
  static constexpr const char* kLabel[kDjFxKinds] = {"1/4", "1/8", "1/16", "1/32", "ECHO", "CUT"};
  const ui::Theme& t = r.theme();
  const ui::Metrics& m = t.metrics;
  const Hidden hidden{covered};
  const int left = m.pad;
  const int width = ui::kScreenW - 2 * m.pad;
  const Rect row = {left, l.frame.pane.y + 5 * l.frame.row_pitch, width, 2 * l.frame.row_pitch};
  if (hidden(row)) {
    return;
  }
  const DjState& dj = view.dj;
  const int cw = width / static_cast<int>(kDjFxPads);
  for (unsigned col = 0; col < kDjFxPads; ++col) {
    const Rect cell = {left + static_cast<int>(col) * cw + 2, row.y + 2, cw - 4, row.h - 4};
    if (hidden(cell)) {
      continue;
    }
    const DjGroup g = dj_fx_group(col);
    const DjFx kind = dj_fx_kind(col);
    const bool on = dj.fx_in_force(g, kind);
    const Color fill = on ? (g == DjGroup::A ? Color::Play : Color::Accent) : Color::Pane;
    const Color ink = on ? (g == DjGroup::A ? Color::PlayText : Color::AccentText) : Color::TextDim;
    r.panel(cell, fill);
    if (!on) {
      outline(r, cell, Color::Empty, m.border);
    }
    label_text(r, t, cell, kLabel[static_cast<unsigned>(kind)], ink);
  }
}

// The global effects: KILL LOW/MID/HI, the FILTER bar LP..HP, TRANS HP/LP/ECHO and TAPE STOP.
void render_dj_globals(const ViewState& view, Renderer& r, Rect covered, const PerformLayout& l) noexcept {
  const ui::Theme& t = r.theme();
  const ui::Metrics& m = t.metrics;
  const Hidden hidden{covered};
  const int left = m.pad;
  const int width = ui::kScreenW - 2 * m.pad;
  const int pitch = l.frame.row_pitch;
  const Rect lrow = {left, l.frame.pane.y + 7 * pitch, width, pitch};
  const Rect crow = {left, l.frame.pane.y + 8 * pitch, width, 2 * pitch};
  if (hidden(lrow) && hidden(crow)) {
    return;
  }
  const DjState& dj = view.dj;
  const int bw = 48;  // a kill / trans / tape box
  const int x_tape = left + width - bw;
  const int x_trans = x_tape - m.gap - 3 * bw;
  const int x_filt = left + 4 * m.gap + 3 * bw;
  const int lp_x = x_filt;
  const int hp_x = x_trans - m.gap - r.text_width("HP", Face::Label);
  const int trough_x = lp_x + r.text_width("LP", Face::Label) + m.gap;
  const int trough_w = hp_x - m.gap - trough_x;

  if (!hidden(lrow)) {
    const int y = ui::caps_y(t, Face::Label, lrow.y, lrow.h);
    r.text(left, y, "KILL", dj.kill() != 0u ? Color::Text : Color::TextDim, Face::Label);
    if (dj.kill_latched != 0u) {
      r.text(left + r.text_width("KILL", Face::Label) + m.gap, y, "LATCHED", Color::TextDim, Face::Label);
    }
    core::FixedString<24> f;
    f.assign("FILTER ");
    const int filt = dj.filt_now();
    if (filt == 0) {
      f.append("OFF");
    } else {
      f.append(filt < 0 ? "LP " : "HP ");
      append_uint(f, static_cast<unsigned>(filt < 0 ? -filt : filt));
    }
    if (dj.latch && dj.filt != 0) {
      f.append("  LATCH");
    }
    r.text(x_filt, y, f.c_str(), filt != 0 ? Color::Accent : Color::TextDim, Face::Label);
    r.text(x_trans, y, "TRANS", dj.trans.kind != DjTrans::None ? Color::Accent : Color::TextDim, Face::Label);
    r.text(x_tape, y, "STOP", dj.scr == DjScr::Tape ? Color::Accent : Color::TextDim, Face::Label);
  }
  if (!hidden(crow)) {
    const Rect box = {0, crow.y + 2, bw, crow.h - 4};
    static constexpr const char* kBand[3] = {"LOW", "MID", "HI"};
    for (unsigned b = 0; b < 3u; ++b) {
      const Rect kb = {left + static_cast<int>(b) * (bw + m.gap), box.y, bw, box.h};
      const bool killed = ((dj.kill() >> b) & 1u) != 0u;
      r.panel(kb, killed ? Color::Accent : Color::Pane);
      if (!killed) {
        outline(r, kb, Color::Empty, m.border);
      }
      label_text(r, t, kb, kBand[b], killed ? Color::AccentText : Color::TextDim);
    }
    // The filter: LP and HP at the ends of the trough, the knob where the value is, the sweep's fill from the centre.
    const int ty = crow.y + crow.h / 2;
    r.text(lp_x, ui::caps_y(t, Face::Label, crow.y, crow.h), "LP", Color::TextDim, Face::Label);
    r.text(hp_x, ui::caps_y(t, Face::Label, crow.y, crow.h), "HP", Color::TextDim, Face::Label);
    r.panel({trough_x, ty - 3, trough_w, 6}, Color::Empty);
    r.panel({trough_x + trough_w / 2, crow.y + 2, m.border + 1, crow.h - 4}, Color::TextDim);  // the centre: bypassed
    const int filt = dj.filt_now();
    if (filt != 0) {
      const int knob_w = 8;
      const int knob_x = trough_x + (filt + kDjFiltRange) * (trough_w - knob_w) / (2 * kDjFiltRange);
      const int cx = trough_x + trough_w / 2;
      r.panel({filt < 0 ? knob_x + knob_w : cx, ty - 2, filt < 0 ? cx - knob_x - knob_w : knob_x + knob_w - cx, 4}, Color::Accent);
      r.panel({knob_x, crow.y + 2, knob_w, crow.h - 4}, Color::Accent);
    } else {
      r.panel({trough_x + trough_w / 2 - 4, crow.y + 2, 8, crow.h - 4}, Color::Text);
    }
    static constexpr const char* kTrans[3] = {"HP", "LP", "ECHO"};
    for (unsigned k = 0; k < 3u; ++k) {
      const Rect tb = {x_trans + static_cast<int>(k) * (bw + m.gap), box.y, bw, box.h};
      const bool on = static_cast<unsigned>(dj.trans.kind) == k + 1u;
      r.panel(tb, on ? Color::Accent : Color::Pane);
      if (!on) {
        outline(r, tb, Color::Empty, m.border);
      }
      label_text(r, t, tb, kTrans[k], on ? Color::AccentText : Color::TextDim);
    }
    const Rect tb = {x_tape, box.y, bw, box.h};
    const bool tape = dj.scr == DjScr::Tape;
    r.panel(tb, tape ? Color::Accent : Color::Pane);
    if (!tape) {
      outline(r, tb, Color::Empty, m.border);
    }
    label_text(r, t, tb, "TAPE", tape ? Color::AccentText : Color::TextDim);
  }
}

// The crossfader: the label row (CROSSFADE, POS or CENTER, the curve) and the bar with its marks, fill and cursor.
void render_dj_crossfader(const ViewState& view, Renderer& r, Rect covered, const PerformLayout& l) noexcept {
  const ui::Theme& t = r.theme();
  const ui::Metrics& m = t.metrics;
  const Hidden hidden{covered};
  const int left = m.pad;
  const int width = ui::kScreenW - 2 * m.pad;
  const int pitch = l.frame.row_pitch;
  const DjState& dj = view.dj;
  const Rect lrow = {left, l.frame.pane.y + 10 * pitch, width, pitch};
  const Rect brow = {left, l.frame.pane.y + 11 * pitch, width, 3 * pitch};
  if (!hidden(lrow)) {
    const int y = ui::caps_y(t, Face::Label, lrow.y, lrow.h);
    r.text(left, y, "CROSSFADE", Color::Text, Face::Label);
    core::FixedString<16> pos;
    if (dj.pos == kDjCentre) {
      pos.assign("CENTER");
    } else {
      pos.assign("POS ");
      append_uint(pos, dj.pos * 100u / kDjTravel);
      pos.append("%");
    }
    r.text(left + width / 2 - r.text_width(pos.c_str(), Face::Label) / 2, y, pos.c_str(), Color::Text, Face::Label);
    const char* curve = dj.curve == DjCurve::Cut ? "CUT" : "SMOOTH";
    r.text(left + width - r.text_width(curve, Face::Label), y, curve, Color::TextDim, Face::Label);
  }
  if (hidden(brow)) {
    return;
  }
  const Rect bar = {left, brow.y + 3, width, brow.h - 6};
  r.panel(bar, Color::Empty);
  const Rect trough = {bar.x + 2, bar.y + 2, bar.w - 4, bar.h - 4};
  r.panel(trough, Color::Pane);
  const int knob_w = 10;
  const int knob_x = trough.x + static_cast<int>(dj.pos) * (trough.w - knob_w) / static_cast<int>(kDjTravel);  // held to the ends: the cursor stays whole
  const int cursor_c = knob_x + knob_w / 2;
  if (dj.pos <= kDjCentre) {
    r.panel({trough.x, bar.y + bar.h / 2 - 2, cursor_c - trough.x, 4}, Color::Play);
  } else {
    r.panel({cursor_c, bar.y + bar.h / 2 - 2, trough.x + trough.w - cursor_c, 4}, Color::Accent);
  }
  for (unsigned i = 0; i <= 12u; ++i) {  // the marks, the centre one taller
    const int tx = trough.x + static_cast<int>(i) * trough.w / 12;
    const bool centre = i == 6u;
    r.panel({tx, centre ? trough.y : bar.y + bar.h / 2 - 4, 1, centre ? trough.h : 8}, Color::TextDim);
  }
  r.text(trough.x + 3, ui::caps_y(t, Face::Label, trough.y, trough.h), "A", Color::Play, Face::Label);
  r.text(trough.x + trough.w - 3 - r.text_width("B", Face::Label), ui::caps_y(t, Face::Label, trough.y, trough.h), "B", Color::Accent, Face::Label);
  r.panel({knob_x, trough.y, knob_w, trough.h}, Color::SelText);
}

// OS-DJ A1: the DJ page. The pattern row (or the group assignment under Shift), the two groups with their gains, the row 2
// FX, the global effects and the crossfader.
void render_dj(const Model& model, const ViewState& view, Renderer& r, Rect covered, const PerformLayout& l) noexcept {
  const ui::Theme& t = r.theme();
  const ui::Metrics& m = t.metrics;
  const Frame& f = l.frame;
  const DjState& dj = view.dj;
  const Hidden hidden{covered};
  const bool tracks_assign = view.padmode.tracks(false);  // Shift + row 1 assigns the groups
  const int pitch = f.row_pitch;

  draw_chrome_bands(r, f, covered);
  if (!hidden(f.strip)) {
    StatusStrip strip(r, f);
    strip.row().put(Face::Display, "PERFORM", Color::ChromeText);
    strip.divider();
    strip.transport(view.playing);
    strip.divider();
    strip.row().chip(Face::Data, "DJ", Color::ChromeText, Color::Chrome);
    strip.row().skip(m.gap);
    core::FixedString<8> bpm;
    append_bpm(bpm, view.play.playing && view.play.tempo_x100 != 0u ? view.play.tempo_x100 : (model.project != nullptr ? model.project->tempo_x100() : 0u));
    strip.row().field("BPM", Face::Data, bpm.c_str(), Color::ChromeDim, Color::ChromeText);
    if (dj.nudge_dir() != 0) {
      strip.row().chip(Face::Data, dj.nudge_dir() < 0 ? "NUDGE -4%" : "NUDGE +4%", Color::Accent, Color::AccentText);
    }
    if (dj.latch) {
      strip.row().chip(Face::Data, "LATCH", Color::Sel, Color::SelText);
    }
    strip.cpu(model.load);
    const char* enc = enc_function(view);
    core::FixedString<24> label;
    label.assign("ENC ");
    label.append(enc);
    r.text(ui::kScreenW - StatusStrip::load_width(r) - 3 * m.pad - r.text_width(label.c_str(), Face::Label), ui::caps_y(t, Face::Label, f.strip.y, f.strip.h), label.c_str(), Color::ChromeDim, Face::Label);
  }
  if (!hidden(f.header)) {
    render_dj_header(view, r, l, tracks_assign);
  }

  render_dj_patterns(model, view, r, covered, l, tracks_assign);
  render_dj_zones(view, r, covered, l);
  render_dj_fx_row(view, r, covered, l);
  render_dj_globals(view, r, covered, l);
  render_dj_crossfader(view, r, covered, l);

  // The TAPE STOP's length while the pad is held (OS-DJSTOPLEN), in the spare two rows under the fader.
  const Rect spare = {m.pad, l.frame.pane.y + 14 * pitch, ui::kScreenW - 2 * m.pad, 2 * pitch};
  if (dj.scr == DjScr::Tape && !hidden(spare)) {
    core::FixedString<32> stop;
    stop.assign("TAPE STOP  ");
    stop.append(kDjStopLenName[dj.stop_len < kDjStopLens ? dj.stop_len : kDjStopLenDefault]);
    stop.append(dj.stop_len > kDjStopLenDefault ? " BEATS" : " BEAT");
    r.text(spare.x + (spare.w - r.text_width(stop.c_str(), Face::Label)) / 2, ui::caps_y(t, Face::Label, spare.y, spare.h), stop.c_str(), Color::Accent, Face::Label);
  }

  if (!hidden(f.info)) {
    core::FixedString<48> left;
    if (tracks_assign) {
      left.assign("SHIFT + PAD 1-12  ASSIGN TRACK GROUP");
    } else if (dj.pos == kDjCentre) {
      left.assign("CROSSFADER CENTRE");
    } else {
      left.assign(dj.pos < kDjCentre ? "CROSSFADER TOWARDS A" : "CROSSFADER TOWARDS B");
    }
    draw_info_line(r, f, left.c_str(), "ARROWS NUDGE   SHIFT+ARROWS TEMPO   HOLD F4: FILTER");
  }
  if (!hidden(f.keys) && !view.overlay_keys()) {
    const std::uint32_t hot = (dj.curve == DjCurve::Cut ? 1u << 2 : 0u) | (dj.filt != 0 || dj.filt_pad ? 1u << 3 : 0u) | (dj.scr != DjScr::Off ? 1u << 4 : 0u) | (dj.latch ? 1u << 5 : 0u);
    ui::soft_keys(r, f.keys, key_row(kPerformScreen, view, kPerformDjSoftKeys), 8, 0u, hot);
  }
}

}  // namespace

Context PerformScreen::field_context(const Model&, const ViewState& view) const noexcept {
  return view.dj_page() ? Context::PerformDj : Context::None;
}

const char* const* PerformScreen::shift_row(const ViewState& view) const noexcept {
  return view.dj_page() ? kPerformDjShiftKeys : soft_keys_shifted();
}

bool PerformScreen::pad_roles(const Model& model, const ViewState& view, PadRole (&roles)[48]) const noexcept {
  if (view.dj_page()) {  // OS-DJ A1: row 4 is the fader, the pad nearest the position Front; the FILT pad (A2) is Back, Front while the filter is away from 0; the other pads are the later slices'
    for (unsigned p = 0; p < 48u; ++p) {
      roles[p] = p < 36u ? PadRole::Off : (dj_pad_lit(p - 36u, view.dj.pos) ? PadRole::Front : PadRole::Back);
    }
    roles[kDjFiltPad] = view.dj.filt != 0 || view.dj.filt_pad ? PadRole::Front : PadRole::Back;
    for (unsigned k = 0; k < 3u; ++k) {  // B2: the TRANS pads, the one in force Front
      roles[kDjTransPad + k] = static_cast<unsigned>(view.dj.trans.kind) == k + 1u ? PadRole::Front : PadRole::Back;
    }
    roles[kDjTapePad] = view.dj.scr == DjScr::Tape ? PadRole::Front : PadRole::Back;  // C1: TAPE STOP, Front while it is held
    dj_pattern_roles(model, view, true, roles);  // A4: the pattern row (the App blinks the queued one)
    for (unsigned b = 0; b < kDjKills; ++b) {  // the kills (A3): Back, Front while the band is killed
      roles[kDjKillPad + b] = ((view.dj.kill() >> b) & 1u) != 0u ? PadRole::Front : PadRole::Back;
    }
    for (unsigned c = 0; c < kDjFxPads; ++c) {  // row 2 (B1): Back, Front while the FX is in force (the held pad, or a latched one)
      roles[kDjFxPad + c] = ((view.dj.fx_on() >> c) & 1u) != 0u ? PadRole::Front : PadRole::Back;
    }
    return true;
  }
  if (model.perform == nullptr) {
    return false;
  }
  const seq::PerformBank& bank = model.perform->bank;
  for (unsigned p = 0; p < seq::kPerfPads; ++p) {
    roles[p] = PadRole::Off;
  }
  for (unsigned s = 0; s < seq::kPerfSlots; ++s) {
    if (bank.fx(s) == seq::PerfFx::None || bank.cc_mode(s)) {
      continue;  // OS-MIDICCMAP S3: no pad of a slot in CC mode is lit
    }
    const unsigned pad = bank.row(s) * seq::kPerfSlots + s;
    roles[pad] = bank.held(s) ? PadRole::Front : PadRole::Back;
  }
  return true;
}

void PerformScreen::render(const Model& model, const ViewState& view, Renderer& r, Rect covered) const noexcept {
  const ui::Theme& t = r.theme();
  const ui::Metrics& m = t.metrics;
  const PerformLayout l = make_layout(t);
  const Frame& f = l.frame;
  const Hidden hidden{covered};
  const seq::PerformBank* bank = model.perform != nullptr ? &model.perform->bank : nullptr;

  if (view.dj_page()) {
    render_dj(model, view, r, covered, l);
    return;
  }
  const bool tracks_layer = view.padmode.tracks(false);  // the same condition that governs the pads: a lone Shift hold
  unsigned affected = 0;
  unsigned held_slot = seq::kPerfSlots;
  unsigned held_count = 0;
  if (bank != nullptr) {
    bank_counts(*bank, affected, held_slot, held_count);
  }

  draw_chrome_bands(r, f, covered);

  if (!hidden(f.strip)) {
    StatusStrip strip(r, f);
    strip.row().put(Face::Display, "PERFORM", Color::ChromeText);
    strip.divider();
    strip.transport(view.playing);
    strip.divider();
    strip.row().chip(Face::Data, "SLOTS", Color::Text, Color::Pane);
    strip.row().skip(m.gap);
    if (bank != nullptr) {
      core::FixedString<8> text;
      append_uint(text, affected);
      strip.row().field("TRACKS", Face::Data, text.c_str(), Color::ChromeDim, Color::ChromeText);
      if (bank->latch()) {
        strip.row().chip(Face::Data, "LATCH", Color::Sel, Color::SelText);
      }
      if (bank->edit()) {
        strip.row().chip(Face::Data, "EDIT", Color::Accent, Color::AccentText);
      }
    }
    strip.cpu(model.load);
  }
  if (!hidden(f.header)) {
    render_slots_header(model, r, l, bank, tracks_layer, affected, held_slot, held_count);
  }

  if (bank != nullptr) {
    if (tracks_layer) {
      render_tracks_layer(model, view, r, covered, l, *bank);
    } else {
      render_slot_columns(r, covered, l, *bank, affected);
      render_track_boxes(model, view, r, covered, l, *bank);
    }
  }

  if (!hidden(f.info)) {
    core::FixedString<80> left;
    const char* right = "PAD + ENCODER  LIVE VALUE";
    if (bank == nullptr) {
      left.assign("no engine");
    } else if (tracks_layer) {
      left.assign("ROW 1 FX ON   ROW 2 MUTE   ROW 3 MODE   ROW 4 SOLO");
      right = "SHIFT + PAD 1-12";
    } else if (held_count != 0u) {
      left.assign("PAD + ENCODER  LIVE VALUE");
      right = "RELEASE SHOWN IN THE HEADER";
    } else if (bank->edit()) {
      left.assign("LEFT / RIGHT  SLOT    UP / DOWN  FX");
      right = "COPY    SHIFT + COPY  PASTE";
    } else if (affected == 0u) {
      left.assign("SHIFT + PAD 1-12  SELECT TRACKS");
    }
    draw_info_line(r, f, left.c_str(), right);
  }
  if (!hidden(f.keys) && !view.overlay_keys()) {
    std::uint32_t dim = 0;
    std::uint32_t hot = 0;
    if (bank != nullptr) {
      for (unsigned i = 0; i < seq::kPerfScenes; ++i) {
        dim |= bank->scene_stored(i) ? 0u : 1u << i;
        hot |= bank->scene_matches(i) ? 1u << i : 0u;
      }
      hot |= bank->rate() == 1u ? 1u << 3 : (bank->rate() == 2u ? 1u << 4 : 0u);
      hot |= bank->latch() ? 1u << 5 : 0u;
      hot |= view.play.playing && view.play.queued != audio::PlayPosition::kNoOrder && view.blink ? 1u << 6 : 0u;  // NEXT blinks while it waits for the pattern's end
    }
    ui::soft_keys(r, f.keys, key_row(*this, view, kPerformSoftKeys), 8, dim, hot);  // the marks stay while Shift is held: the scene in force, the latch
  }
}

constexpr PerformScreen kPerformScreen{};

}  // namespace o3os::app
