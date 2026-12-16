// SPDX-License-Identifier: GPL-3.0-or-later
#include <o3os/app/screens/sample_edit_screen.h>

#include "../sample_layout.h"
#include "../sample_text.h"

#include <o3os/app/chrome.h>
#include <o3os/app/frame.h>
#include <o3os/app/sample_bank.h>
#include <o3os/app/screens/wave_screen.h>
#include <o3os/app/text_format.h>
#include <o3os/ui/components.h>
#include <o3os/ui/plot/wave_view.h>

#include <cstring>

namespace o3os::app {

using ui::Color;
using ui::Face;
using ui::Rect;
using ui::Renderer;

namespace {

// The kit's geometry (build-sample-ui/kit/IMPLEMENTACION.md): the selection page's lane is 12..788 x 68..280 with the
// thumbnail at 286..315 and the value cells at 325..399; the FX and PLUGINS pages' lane is 12..788 x 65..190, the
// summary row at y=204, the separators at y=221 and x=366, the two areas from y=233 down.
constexpr int kLaneX = 12;
constexpr int kLaneW = 776;
constexpr int kLaneTop = 10;    // the lane starts at y = 68 (the pane starts at 58)
constexpr int kLaneH = 212;     // 68..280: the SELECTION page's lane
constexpr int kLaneHFx = 125;   // 65..190: the FX and PLUGINS pages' lane
constexpr int kFxLaneTop = 7;   // the FX pages' lane starts at y = 65

// A signed number (the FX page's dB).
void append_signed(core::FixedString<40>& s, int v) noexcept {
  if (v < 0) {
    s.append("-");
  }
  append_uint(s, static_cast<unsigned>(v < 0 ? -v : v));
}

// tenths as "n.t".
void append_tenths_text(core::FixedString<40>& s, unsigned tenths) noexcept {
  append_uint(s, tenths / 10u);
  s.append(".");
  append_uint(s, tenths % 10u);
}

// The value of FX row `row` as the page shows it.
void fx_value_text(core::FixedString<40>& s, unsigned row, int v) noexcept {
  switch (row) {
    case kFxType: s.append(v == 0 ? "LOW PASS" : (v == 1 ? "HIGH PASS" : "BAND PASS")); break;
    case kFxCutoff: append_uint(s, static_cast<unsigned>(v)); s.append(" HZ"); break;
    case kFxQ: append_tenths_text(s, static_cast<unsigned>(v)); break;
    case kFxThreshold: append_signed(s, v); s.append(" DB"); break;
    case kFxRatio: append_tenths_text(s, static_cast<unsigned>(v)); s.append(" : 1"); break;
    case kFxAttack: append_tenths_text(s, static_cast<unsigned>(v)); s.append(" MS"); break;
    case kFxRelease: append_uint(s, static_cast<unsigned>(v)); s.append(" MS"); break;
    case kFxMakeup:
      if (v < 0) {
        s.append("AUTO");
      } else {
        append_uint(s, static_cast<unsigned>(v));
        s.append(" DB");
      }
      break;
    default: s.append(v == 0 ? "PEAK" : "RMS"); break;
  }
}

int lane_x(const Window& w, std::uint32_t frame) noexcept {
  if (frame < w.first || frame > w.first + w.span || w.span == 0u) {
    return -1;
  }
  return kLaneX + static_cast<int>(static_cast<std::uint64_t>(frame - w.first) * static_cast<std::uint64_t>(kLaneW - 1) / w.span);
}

// The empty listing's line, by PtfxCatalog::State (Done and Cancelled: the folder holds no plugin).
constexpr const char* kPtfxWhy[] = {"SCANNING...", "SCANNING...", "NO PLUGINS", "NO CARD", "NO EFFECTS FOLDER", "CARD ERROR", "NO PLUGINS"};
constexpr unsigned kPtfxWhyCount = sizeof kPtfxWhy / sizeof kPtfxWhy[0];

struct PlugTag {
  std::uint16_t bit;
  const char* name;
};
constexpr PlugTag kPlugTags[] = {{module::kPtfxFlagGenerator, "GEN"}, {module::kPtfxFlagWavetable, "WT"}, {module::kPtfxFlagStereo, "ST"}, {module::kPtfxFlagConvertToMono, "MONO"}};

constexpr unsigned kPlugListRows = 7;  // the list's rows under its header (the parameters use six, the author line the seventh)

// The PLUGINS page's two areas under the summary row (the kit's geometry): the list (left, 342 px, seven rows from
// y=272), the plugin's parameters (right of the x=366 separator, two columns of six from x=376), the author and the
// scratch under them. Reads what the App's pass loaded: nothing here touches the card.
void draw_plug_page(const Model& model, const SampleEditState& st, bool valid, Renderer& r, const Frame& f, const Rect& covered) noexcept {
  constexpr int kListW = 342;
  constexpr int kParamX = 376;
  constexpr int kColW = 206;
  constexpr int kListTop = 272;  // the first row under the "PLUGINS n" caption at y=244
  const ui::FontGeometry& g = r.theme().geometry(Face::Data);
  const int cell_w = g.cell_w;
  const int ty_off = (f.row_pitch - g.cell_h) / 2;
  const PtfxPage* page = model.samples != nullptr ? model.samples->ptfx_page() : nullptr;
  const module::PtfxCatalog* cat = page != nullptr ? page->cat : nullptr;
  const unsigned n = cat != nullptr ? cat->count() : 0u;
  const unsigned sel = n == 0u ? 0u : (st.plug_sel < n ? st.plug_sel : n - 1u);
  const bool list_focus = st.plug_focus == 0u;

  core::FixedString<48> head;
  head.assign("PLUGINS ");
  append_uint(head, n);
  if (cat != nullptr && cat->truncated()) {
    head.append("+");
  }
  if (cat != nullptr && cat->skipped_long() != 0u) {
    head.append(" (");
    append_uint(head, cat->skipped_long());
    head.append(" SKIPPED)");
  }
  if (!covers(covered, kLaneX, 236, kListW, f.row_pitch)) {
    r.text(kLaneX + 8, 236 + ty_off, head.c_str(), Color::Instr, Face::Data);
  }

  if (n == 0u) {
    const char* why = "NO PLUGINS HERE";
    if (cat != nullptr) {
      const unsigned s = static_cast<unsigned>(cat->state());
      why = kPtfxWhy[s < kPtfxWhyCount ? s : kPtfxWhyCount - 1u];
    }
    if (!covers(covered, kLaneX, kListTop, kListW, f.row_pitch)) {
      r.text(kLaneX + 8, kListTop + ty_off, why, Color::TextDim);
    }
    return;
  }

  const unsigned first = sel < kPlugListRows ? 0u : sel - kPlugListRows + 1u;
  for (unsigned i = 0; i < kPlugListRows && first + i < n; ++i) {
    const module::PtfxEntry& e = cat->entry(first + i);
    const Rect cell = {kLaneX, kListTop + static_cast<int>(i) * f.row_pitch, kListW, f.row_pitch};
    if (covers(covered, cell.x, cell.y, cell.w, cell.h)) {
      continue;
    }
    const bool refused = e.status != module::PtfxStatus::Ok || e.quarantined;
    const bool here = first + i == sel;
    if (here && list_focus) {
      r.highlight_row(cell);
      r.panel({cell.x, cell.y, 4, cell.h}, Color::Accent);
    } else if (here) {
      r.frame(cell, Color::Instr);  // the plugin in view keeps its outline while the parameters have the focus
    }
    const bool dim = refused || (!valid && (e.flags & module::kPtfxFlagGenerator) == 0u);  // 3.7: with no sample only a generator can run
    const Color ink = here ? (list_focus ? Color::SelText : Color::Accent) : (dim ? Color::TextDim : Color::Text);
    if (here && refused) {
      r.text(cell.x + 10, cell.y + ty_off, ptfx_refusal_text(e), ink);
      continue;
    }
    core::FixedString<32> name;
    append_clipped(name, e.display_name, 20);
    r.text(cell.x + 10, cell.y + ty_off, name.c_str(), ink);
    // The tags are whole words that fit what is left of the list's width ("GEN WT ST MONO" in full when it has the room).
    core::FixedString<14> tags;
    const unsigned fit = static_cast<unsigned>((kListW - 10 - 21 * cell_w) / cell_w);
    for (unsigned k = 0; !refused && k < sizeof kPlugTags / sizeof kPlugTags[0]; ++k) {
      if ((e.flags & kPlugTags[k].bit) != 0u) {
        const bool first_tag = tags.size() == 0;
        if (tags.size() + (first_tag ? 0u : 1u) + std::strlen(kPlugTags[k].name) > fit) {
          break;
        }
        tags.append(first_tag ? "" : " ");
        tags.append(kPlugTags[k].name);
      }
    }
    r.text(cell.x + 10 + 21 * cell_w, cell.y + ty_off, tags.c_str(), here ? ink : Color::TextDim);
  }

  // The plugin in view: its name and its place in the list, then its parameters.
  const module::PtfxEntry& e = cat->entry(sel);
  const bool refused = e.status != module::PtfxStatus::Ok || e.quarantined;
  const bool ready = page != nullptr && page->loaded(sel) && page->ready();
  core::FixedString<48> title;
  append_clipped(title, ready ? page->info().name : e.display_name, 18);
  title.append("  ");
  append_dec(title, sel + 1u, 2);
  title.append(" / ");
  append_uint(title, n);
  if (!refused && !valid && (e.flags & module::kPtfxFlagGenerator) == 0u) {
    title.append("  NO SAMPLE");
  }
  if (!covers(covered, kParamX, 236, kLaneX + kLaneW - kParamX, f.row_pitch)) {
    r.text(kParamX + 10, 236 + ty_off, title.c_str(), refused ? Color::TextDim : Color::Instr, Face::Data);
  }
  if (!ready) {
    if (!refused && !covers(covered, kParamX, kListTop, kLaneX + kLaneW - kParamX, f.row_pitch)) {
      r.text(kParamX + 10, kListTop + ty_off, page != nullptr && page->loaded(sel) ? "CARD ERROR: RESCAN" : "READING...", Color::TextDim);
    }
    return;
  }
  const module::PtfxInfo& info = page->info();
  for (unsigned p = 0; p < page->params(); ++p) {
    const Rect cell = {kParamX + static_cast<int>(p / 6u) * kColW, kListTop + static_cast<int>(p % 6u) * f.row_pitch, kColW - 6, f.row_pitch};
    if (covers(covered, cell.x, cell.y, cell.w, cell.h)) {
      continue;
    }
    const bool here = !list_focus && st.plug_param == p;
    if (here) {
      r.highlight_row(cell);
      r.panel({cell.x, cell.y, 4, cell.h}, Color::Accent);
    }
    r.text(cell.x + 10, cell.y + ty_off, info.params[p].label, here ? Color::SelText : Color::TextDim);
    core::FixedString<PtfxPage::kValueChars> value;
    page->format_value(p, value);
    r.text(cell.x + 10 + 9 * cell_w, cell.y + ty_off, value.c_str(), here ? Color::SelText : Color::Text);
  }
  const Rect line = {kParamX, 404, kLaneX + kLaneW - kParamX, f.row_pitch};
  if (!covers(covered, line.x, line.y, line.w, line.h)) {
    const ui::FontGeometry& mg = r.theme().geometry(Face::Micro);
    const int micro_ty_off = (f.row_pitch - mg.cell_h) / 2;
    core::FixedString<48> by;
    if (info.author[0] != '\0') {
      by.assign("BY ");
      append_clipped(by, info.author, 16);  // PtfxInfo::author holds 16 characters; the longest line, 40 characters at 6 px, fits the 402 px line
      by.append("   ");
    }
    if (info.scratch_size == 0u) {
      by.append("NO SCRATCH");
    } else {
      by.append("SCRATCH ");
      append_uint(by, (info.scratch_size + 1023u) / 1024u);
      by.append(" KB");
    }
    r.text(line.x + 10, line.y + micro_ty_off, by.c_str(), Color::TextDim, Face::Micro);
  }
}

}  // namespace

Window sedit_window(const SampleEditState& state, std::uint32_t frames) noexcept {
  return state.span == 0u ? window_fit(frames) : window_clamp(Window{state.first, state.span}, frames);
}

bool sedit_zoom(const Model& model, ViewState& view, int dir) noexcept {
  const SampleBank::Pcm pcm = model.samples != nullptr ? model.samples->pcm(wave_slot(view)) : SampleBank::Pcm{};
  if (pcm.frames == 0u || dir == 0) {
    return false;
  }
  const SampleEditState& st = view.sedit;
  const Window w = sedit_window(st, pcm.frames);
  const std::uint32_t edge = st.b > st.a ? (st.edge == 0u ? st.a : st.b) : w.first + w.span / 2u;
  const Window z = window_zoom(w, pcm.frames, dir, edge >= w.first && edge <= w.first + w.span ? edge : w.first + w.span / 2u);
  if (z.first == w.first && z.span == w.span) {
    return false;
  }
  view.sedit.first = z.first;
  view.sedit.span = z.span >= pcm.frames ? 0u : z.span;
  return true;
}

bool sedit_sync(const Model& model, ViewState& view) noexcept {
  const SampleBank::Pcm pcm = model.samples != nullptr ? model.samples->pcm(wave_slot(view)) : SampleBank::Pcm{};
  SampleEditState& st = view.sedit;
  const SampleEditState before = st;
  if (pcm.frames == 0u) {
    st.a = st.b = 0;
    st.first = st.span = 0;
  } else {
    if (st.b > pcm.frames) {
      st.b = pcm.frames;
    }
    if (st.a >= st.b) {
      st.a = st.b = 0;  // an empty selection is none
    }
    if (st.span >= pcm.frames) {
      st.first = st.span = 0;
    } else if (st.span != 0u) {
      const Window w = window_clamp(Window{st.first, st.span}, pcm.frames);
      st.first = w.first;
      st.span = w.span;
    }
  }
  st.edge = st.edge > 1u ? 0u : st.edge;
  return st.a != before.a || st.b != before.b || st.first != before.first || st.span != before.span || st.edge != before.edge;
}

void SampleEditScreen::enter(const Model& model, ViewState& view) const noexcept { (void)sedit_sync(model, view); }

bool sedit_fx_page(const ViewState& view) noexcept { return view.page[screen_index(ScreenId::SampleEdit)] == 1u; }

bool sedit_plug_page(const ViewState& view) noexcept { return view.page[screen_index(ScreenId::SampleEdit)] == 2u; }

Context SampleEditScreen::field_context(const Model&, const ViewState& view) const noexcept {
  return sedit_fx_page(view) ? Context::SampleEditFx : (sedit_plug_page(view) ? Context::SampleEditPlug : Context::None);
}

namespace {
// The PLUGINS page's cursor (OS-CEPTFX S4a): the listing index while the list has the focus, else the parameter row (12 at most, two columns of six: column = p / 6). The parameters have the focus only
// when the plugin in view has some.
const PtfxPage* plug_page(const Model& model) noexcept { return model.samples != nullptr ? model.samples->ptfx_page() : nullptr; }

int plug_count(const Model& model, const ViewState& view) noexcept {
  const PtfxPage* page = plug_page(model);
  if (page == nullptr) {
    return 0;
  }
  if (view.sedit.plug_focus != 0u) {
    return static_cast<int>(page->params());
  }
  return page->cat != nullptr ? static_cast<int>(page->cat->count()) : 0;
}

bool plug_set(const Model& model, ViewState& view, int position) {
  const int n = plug_count(model, view);
  if (n <= 0) {
    return false;
  }
  const std::uint8_t to = static_cast<std::uint8_t>(position < 0 ? 0 : (position >= n ? n - 1 : position));
  SampleEditState& st = view.sedit;
  if (st.plug_focus != 0u) {
    const bool moved = st.plug_param != to;
    st.plug_param = to;
    return moved;
  }
  const bool moved = st.plug_sel != to;
  st.plug_sel = to;
  st.plug_param = 0;
  return moved;
}

// Up / Down walk the focused column, Left / Right move the focus (list <-> parameters) and the column of the parameters. A run holds the cursor (the plugin in view is what the run was asked with).
bool plug_step(const Model& model, ViewState& view, int dx, int dy) {
  SampleEditState& st = view.sedit;
  const PtfxPage* page = plug_page(model);
  if (page == nullptr || st.running) {
    return false;
  }
  const int np = static_cast<int>(page->params());
  if (st.plug_focus != 0u && np == 0) {
    st.plug_focus = 0;
  }
  if (dy != 0) {
    if (st.plug_focus == 0u) {
      return plug_set(model, view, static_cast<int>(st.plug_sel) + (dy < 0 ? -1 : 1));
    }
    const int col = st.plug_param / 6;
    const int lo = col * 6;
    const int hi = lo + 5 < np - 1 ? lo + 5 : np - 1;
    const int to = static_cast<int>(st.plug_param) + (dy < 0 ? -1 : 1);
    const int fit = to < lo ? lo : (to > hi ? hi : to);
    const bool moved = fit != st.plug_param;
    st.plug_param = static_cast<std::uint8_t>(fit);
    return moved;
  }
  if (dx > 0) {
    if (st.plug_focus == 0u) {
      if (np == 0) {
        return false;
      }
      st.plug_focus = 1;
      st.plug_param = 0;
      return true;
    }
    if (st.plug_param < 6u && np > 6) {
      st.plug_param = static_cast<std::uint8_t>(st.plug_param + 6 < np ? st.plug_param + 6 : np - 1);
      return true;
    }
    return false;
  }
  if (dx < 0) {
    if (st.plug_focus == 0u) {
      return false;
    }
    if (st.plug_param >= 6u) {
      st.plug_param = static_cast<std::uint8_t>(st.plug_param - 6);
    } else {
      st.plug_focus = 0;
    }
    return true;
  }
  return false;
}
}  // namespace

int SampleEditScreen::count(const Model& model, const ViewState& view) const noexcept {
  if (sedit_plug_page(view)) {
    return plug_count(model, view);
  }
  return sedit_fx_page(view) ? static_cast<int>(kFxCount) : 2;
}

int SampleEditScreen::position(const ViewState& view) const noexcept {
  if (sedit_plug_page(view)) {
    return view.sedit.plug_focus != 0u ? view.sedit.plug_param : view.sedit.plug_sel;
  }
  return sedit_fx_page(view) ? view.sedit.fx_sel : view.sedit.edge;
}

bool SampleEditScreen::set_position(const Model& model, ViewState& view, int position) const noexcept {
  if (sedit_plug_page(view)) {
    return plug_set(model, view, position);
  }
  if (sedit_fx_page(view)) {  // the FX page's rows
    const std::uint8_t row = static_cast<std::uint8_t>(position < 0 ? 0 : (position >= static_cast<int>(kFxCount) ? kFxCount - 1 : position));
    const bool moved = view.sedit.fx_sel != row;
    view.sedit.fx_sel = row;
    return moved;
  }
  const std::uint8_t to = position <= 0 ? 0u : 1u;
  const bool changed = view.sedit.edge != to;
  view.sedit.edge = to;
  return changed;
}

bool SampleEditScreen::step(const Model& model, ViewState& view, int dx, int dy) const noexcept {
  if (sedit_plug_page(view)) {
    return plug_step(model, view, dx, dy);
  }
  if (sedit_fx_page(view)) {  // a list of rows: any arrow moves along it, round
    const int d = dy != 0 ? dy : dx;
    const int rows = static_cast<int>(kFxCount);
    return d != 0 && set_position(model, view, (view.sedit.fx_sel + (d < 0 ? rows - 1 : 1)) % rows);
  }
  if (dy != 0) {
    return dx == 0 && sedit_zoom(model, view, dy < 0 ? 1 : -1);
  }
  return dx != 0 && set_position(model, view, dx < 0 ? 0 : 1);
}

void SampleEditScreen::render(const Model& model, const ViewState& view, Renderer& r, Rect covered) const noexcept {
  const ui::Theme& t = r.theme();
  const ui::Metrics& m = t.metrics;
  const Frame f = make_frame(t, kFrameRows);
  const unsigned slot = wave_slot(view);
  const model::Instrument* inst = model.project != nullptr ? model.project->instrument(slot) : nullptr;
  const SampleBank::Pcm pcm = model.samples != nullptr ? model.samples->pcm(slot) : SampleBank::Pcm{};
  const bool valid = inst != nullptr && inst->kind == model::InstrumentKind::Sample && pcm.frames != 0u;
  const SampleEditState& st = view.sedit;
  const std::uint32_t frames = pcm.frames;
  const Window w = sedit_window(st, frames);
  const bool has_sel = valid && st.b > st.a;
  const unsigned rate = inst != nullptr ? inst->sample_rate : 0u;
  const Hidden hidden{covered};
  const bool fx_only = sedit_fx_page(view);
  const bool plug = sedit_plug_page(view);
  const bool fx = fx_only || plug;  // both pages have the small waveform and the summary row, none of the edit page's cells
  const unsigned page = view.page[screen_index(ScreenId::SampleEdit)];
  const Rect lane = {kLaneX, f.pane.y + (fx ? kFxLaneTop : kLaneTop), kLaneW, fx ? kLaneHFx : kLaneH};
  const Rect wave = {kLaneX, lane.y + kKitMarkStrip, kLaneW, lane.h - kKitMarkStrip - kKitRulerH};
  const int mark_y = lane.y + 2;
  const bool peaks_ok = model.peaks != nullptr && model.peaks->valid() && model.peaks->built() && model.peaks->samples() == pcm.data && model.peaks->frames() == frames;

  draw_chrome_bands(r, f, covered);

  if (!hidden(f.strip)) {
    StatusStrip strip(r, f);
    ui::FieldRow& row = strip.row();
    core::FixedString<24> text;
    row.put(Face::Display, "SAMPLE EDIT", Color::ChromeText);
    strip.divider();
    strip.transport(view.playing);
    strip.divider();
    append_dec(text, slot + 1u, 2);
    if (inst != nullptr && inst->name[0] != '\0') {
      text.append(" ");
      append_clipped(text, inst->name, 10);
    }
    row.field("INS", Face::Data, text.c_str(), Color::ChromeDim, Color::ChromeText);
    text.clear();
    append_seconds(text, frames, rate);
    row.field("LENGTH", Face::Data, text.c_str(), Color::ChromeDim, Color::ChromeText);
    strip.cpu(model.load);
  }
  // The header always shows the three pages, the one in view underlined (the kit: "representa las páginas SELECTION,
  // FX y PLUGINS en todo momento"), and the gestures at the right.
  if (!hidden(f.header)) {
    const int cap_y = ui::caps_y(t, Face::Label, f.header.y, f.header.h);
    static constexpr const char* kTabs[3] = {"SELECTION", "FX", "PLUGINS"};
    int x = kLaneX;
    for (unsigned p = 0; p < 3; ++p) {
      r.text(x, cap_y, kTabs[p], p == page ? Color::ChromeText : Color::ChromeDim, Face::Label);
      if (p == page) {
        r.panel({x, f.header.y + f.header.h - 2 * m.border, r.text_width(kTabs[p], Face::Label), 2 * m.border}, Color::Sel);
      }
      x += r.text_width(kTabs[p], Face::Label) + 4 * m.gap;
    }
    core::FixedString<48> hint;
    hint.assign("SAMPLE EDIT next page   SHIFT+F7/F8 instrument");
    r.text(ui::kScreenW - 2 * m.pad - r.text_width(hint.c_str(), Face::Label), cap_y, hint.c_str(), Color::ChromeDim, Face::Label);
  }

  // The lane: the marker strip with the A / B badges, the waveform with the selection, the ruler.
  if (!hidden(lane)) {
    r.frame({lane.x - 1, lane.y - 1, lane.w + 2, lane.h + 2}, Color::TextDim);
    if (!valid) {
      const char* none = frames == 0u ? "NO SAMPLE IN THIS INSTRUMENT" : "NOT A SAMPLE INSTRUMENT";
      r.text(lane.x + (lane.w - r.text_width(none, Face::Data)) / 2, wave.y + wave.h / 2 - 10, none, Color::TextDim, Face::Data);
    } else if (!peaks_ok) {
      const char* wait = "BUILDING THE WAVEFORM";
      r.text(lane.x + (lane.w - r.text_width(wait, Face::Data)) / 2, wave.y + wave.h / 2 - 10, wait, Color::TextDim, Face::Data);
    } else {
      ui::plot::WaveMarks marks;
      marks.zero_line = true;
      marks.clip_tint = true;
      if (model.head.on && model.head.slot == wave_slot(view)) {  // the playhead of the last live voice (OS-FU3)
        marks.has_playhead = true;
        marks.playhead = model.head.frame;
      }
      marks.has_selection = has_sel;
      marks.sel_begin = st.a;
      marks.sel_end = st.b;
      (void)ui::plot::draw_wave(r, wave, *model.peaks, 0, ui::plot::WaveWindow{w.first, w.span}, ui::plot::WaveMode::Vector, nullptr, 0, 0, marks,
                                ui::plot::WaveStyle{});
      draw_kit_ruler(r, wave, w.first, w.span, rate);
      if (has_sel) {  // the two edges: a line each, the active one wider and in the playing colour; A / B badges in the strip
        for (unsigned e = 0; e < 2; ++e) {
          const int x = lane_x(w, e == 0u ? st.a : st.b);
          if (x < 0) {
            continue;
          }
          const bool sel = e == st.edge;
          r.panel({x - (sel ? 2 : 1), wave.y, sel ? 4 : 2, wave.h}, sel ? Color::Play : Color::Accent);
          draw_marker(r, x, mark_y, e == 0u ? "A" : "B", sel ? Color::Accent : Color::Instr, sel ? Color::AccentText : Color::Pane);
        }
      }
    }
  }

  // The SELECTION page: the thumbnail, the four value cells, the state row at y=421.
  if (!fx && valid) {
    if (peaks_ok && !hidden({kLaneX, 286, kLaneW, 29})) {
      ui::plot::WaveStyle ost;
      ost.max_vertices = 64;  // the thumbnail's vertex cost is capped (the kit's budget rule)
      ui::plot::WaveMarks om;
      om.zero_line = true;
      (void)ui::plot::draw_wave(r, {kLaneX, 286, kLaneW, 29}, *model.peaks, 0, ui::plot::WaveWindow{0, frames != 0u ? frames : 1u}, ui::plot::WaveMode::Vector,
                                nullptr, 0, 0, om, ost);
      if (w.span != 0u) {
        const int x0 = kLaneX + static_cast<int>(static_cast<std::uint64_t>(w.first) * static_cast<std::uint64_t>(kLaneW - 1) / frames);
        const int x1 = kLaneX + static_cast<int>(static_cast<std::uint64_t>(w.first + w.span) * static_cast<std::uint64_t>(kLaneW - 1) / frames);
        r.frame({x0, 286, x1 > x0 ? x1 - x0 : 1, 29}, Color::Text);
      }
      r.frame({kLaneX - 1, 285, kLaneW + 2, 31}, Color::TextDim);
    }
    core::FixedString<16> va, vb, vs, vamp, sa, sb, ss;
    append_seconds(va, has_sel ? st.a : 0u, rate);
    append_uint(sa, has_sel ? st.a : 0u);
    sa.append(" fr");
    append_seconds(vb, has_sel ? st.b : frames, rate);
    append_uint(sb, has_sel ? st.b : frames);
    sb.append(" fr");
    append_seconds(vs, has_sel ? st.b - st.a : frames, rate);
    append_uint(ss, has_sel ? st.b - st.a : frames);
    ss.append(" fr");
    append_uint(vamp, st.amp);
    vamp.append("%");
    const Rect cells[4] = {{kLaneX, 325, 192, 74}, {kLaneX + 194, 325, 192, 74}, {kLaneX + 388, 325, 192, 74}, {kLaneX + 582, 325, 192, 74}};
    if (!hidden(cells[0])) {
      draw_value_cell(r, cells[0], "A   START", va.c_str(), sa.c_str(), has_sel && st.edge == 0u, !has_sel);
    }
    if (!hidden(cells[1])) {
      draw_value_cell(r, cells[1], "B   END", vb.c_str(), sb.c_str(), has_sel && st.edge == 1u, !has_sel);
    }
    if (!hidden(cells[2])) {
      draw_value_cell(r, cells[2], "SELECTION", vs.c_str(), ss.c_str(), false, !has_sel);
    }
    if (!hidden(cells[3])) {
      draw_value_cell(r, cells[3], "AMPLIFY", vamp.c_str(), "SHIFT + UP/DOWN", false, false);
    }
    // The state row at y=421: while a job runs, the operation and F8 CANCEL; with Shift, the conversion keys; else zoom and history.
    if (st.running) {
      if (!hidden({kLaneX, 413, kLaneW, 24})) {
        draw_marker(r, kLaneX + 45, 413, "PROCESSING", Color::Sel, Color::SelText);
        static constexpr const char* kOpNames[] = {"CROP", "NORMALIZE", "REVERSE", "FADE IN", "FADE OUT", "AMPLIFY", "AMIGA", "DC REMOVE", "FILTER", "COMPRESSOR"};
        core::FixedString<48> op;
        op.assign(kOpNames[static_cast<unsigned>(st.op) < 10u ? static_cast<unsigned>(st.op) : 0u]);
        op.append("     ");
        append_uint(op, has_sel ? st.b - st.a : frames);
        op.append(" frames");
        r.text(120, 415, op.c_str(), Color::Text, Face::Data);
        const char* cancel = "F8 CANCEL";
        r.text(ui::kScreenW - 2 * m.pad - r.text_width(cancel, Face::Data), 415, cancel, Color::Text, Face::Data);
      }
    } else if (view.shift) {
      const char* keys[4] = {"AMIGA", "AMIGA", "8-BIT", "MOVE"};
      core::FixedString<16> vals[4];
      Color cols[4] = {Color::Text, Color::Text, Color::Text, Color::Instr};
      vals[0].assign("8287 Hz");
      vals[1].assign("16574 Hz");
      vals[2].assign(st.q8 ? "ON" : "OFF");
      vals[3].assign("COARSE");
      const char* vptrs[4] = {vals[0].c_str(), vals[1].c_str(), vals[2].c_str(), vals[3].c_str()};
      if (!hidden({kLaneX, 421, kLaneW, 20})) {
        draw_info_items(r, 421, 4, keys, vptrs, cols);
      }
    } else {
      const char* keys[4] = {"ZOOM", "UNDO", "REDO", "FREE"};
      core::FixedString<16> vals[4];
      Color cols[4] = {Color::Text, Color::Text, Color::Text, Color::Text};
      vals[0].assign("x");
      append_uint(vals[0], w.span == 0u || w.span >= frames ? 1u : frames / w.span);
      append_uint(vals[1], model.samples != nullptr ? model.samples->undo_depth(slot) : 0u);
      append_uint(vals[2], model.samples != nullptr ? model.samples->redo_depth(slot) : 0u);
      if (model.samples != nullptr) {
        append_uint(vals[3], sample_kb(model.samples->free_samples()));
        vals[3].append(" KB");
      } else {
        vals[3].assign("--");
      }
      const char* vptrs[4] = {vals[0].c_str(), vals[1].c_str(), vals[2].c_str(), vals[3].c_str()};
      if (!hidden({kLaneX, 421, kLaneW, 20})) {
        draw_info_items(r, 421, 4, keys, vptrs, cols);
      }
    }
  }

  // The FX and PLUGINS pages: the summary row at y=204, the separators, the two areas from y=233 down.
  if (fx) {
    if (valid) {
      const char* keys[4] = {"START", "END", "SELECTION", "UNDO"};
      core::FixedString<16> vals[4];
      Color cols[4] = {Color::Text, Color::Text, Color::Text, Color::Text};
      append_seconds(vals[0], has_sel ? st.a : 0u, rate);
      append_seconds(vals[1], has_sel ? st.b : frames, rate);
      append_seconds(vals[2], has_sel ? st.b - st.a : frames, rate);
      append_uint(vals[3], model.samples != nullptr ? model.samples->undo_depth(slot) : 0u);
      const char* vptrs[4] = {vals[0].c_str(), vals[1].c_str(), vals[2].c_str(), vals[3].c_str()};
      if (!hidden({kLaneX, 204, kLaneW, 20})) {
        draw_info_items(r, 204, 4, keys, vptrs, cols);
      }
    }
    if (!hidden({kLaneX, 221, kLaneW, 1})) {
      r.panel({kLaneX, 221, kLaneW, 1}, Color::Empty);
    }
    if (!hidden({366, 233, 1, 196})) {
      r.panel({366, 233, 1, 196}, Color::Empty);
    }
    if (fx_only && valid) {
      // OS-AUDIT-15: the FX page. FILTER's rows on the left under its caption, COMPRESSOR's six on the right; the
      // selected row is the Sel plate with the Accent bar; the value is right-aligned.
      const int cell_h = t.geometry(Face::Data).cell_h;
      const int ty_off = (f.row_pitch - cell_h) / 2;
      if (!hidden({kLaneX, 236, 342, f.row_pitch})) {
        r.text(kLaneX + 8, 236 + ty_off, "F1  FILTER", Color::Instr, Face::Data);
      }
      if (!hidden({376, 236, 412, f.row_pitch})) {
        r.text(376 + 10, 236 + ty_off, "F2  COMPRESSOR", Color::Fx, Face::Data);
      }
      for (unsigned row = 0; row < kFxCount; ++row) {
        const bool comp = row >= kFxThreshold;
        const unsigned idx = comp ? row - kFxThreshold : row;
        const Rect cell = {kLaneX + (comp ? 364 : 0), 272 + static_cast<int>(idx) * f.row_pitch, comp ? 412 : 342, f.row_pitch};
        if (hidden(cell)) {
          continue;
        }
        const bool sel = st.fx_sel == row;
        if (sel) {
          r.highlight_row(cell);
          r.panel({cell.x, cell.y, 4, cell.h}, Color::Accent);
        }
        r.text(cell.x + 10, cell.y + ty_off, kFxParams[row].name, sel ? Color::SelText : Color::TextDim);
        core::FixedString<40> text;
        fx_value_text(text, row, st.fx[row]);
        r.text(cell.x + cell.w - 10 - r.text_width(text.c_str(), Face::Data), cell.y + ty_off, text.c_str(), sel ? Color::SelText : Color::Text);
      }
      if (!hidden({kLaneX, 384, 342, f.row_pitch})) {
        r.text(kLaneX + 10, 384 + ty_off, has_sel ? "APPLY TO SELECTION" : "APPLY TO ALL", Color::TextDim, Face::Label);
      }
      if (!hidden({kLaneX, 408, 342, f.row_pitch})) {
        core::FixedString<64> hist;
        hist.assign("UNDO ");
        append_uint(hist, model.samples != nullptr ? model.samples->undo_depth(slot) : 0u);
        hist.append("  REDO ");
        append_uint(hist, model.samples != nullptr ? model.samples->redo_depth(slot) : 0u);
        if (model.samples != nullptr) {
          hist.append("   ");
          append_free_kb(hist, model.samples->free_samples());
        }
        r.text(kLaneX + 10, 408 + ty_off, hist.c_str(), Color::Text, Face::Label);
      }
      if (!hidden({kLaneX, 424, 342, 14})) {  // the text's own box
        r.text(kLaneX + 10, 424, "F7 plays the current sample", Color::TextDim, Face::Label);
      }
    }
    if (plug) {
      draw_plug_page(model, st, valid, r, f, covered);
    }
  }

  if (!hidden(f.info)) {
    core::FixedString<64> left;
    if (!valid) {
      left.assign("no sample");
    } else if (model.samples != nullptr && model.samples->rebind_pending()) {
      left.assign("SOUNDS WHEN STOPPED");
    } else if (!has_sel) {
      left.assign("no selection: effects act on all");
    } else {
      left.assign("selection: ");
      append_uint(left, st.b - st.a);
      left.append(" fr");
    }
    draw_info_line(r, f, left.c_str(),
                   plug ? "left: list   right: values   up/down: row   encoder: edit" : (fx ? "up/down: row   encoder: value   Sample edit: next page" : "left/right: edge   up/down: zoom   encoder: move   delete: all"));
  }
  if (!hidden(f.keys) && !view.overlay_keys()) {
    const char* const* plain = plug ? (st.running ? kSampleEditPlugBusySoftKeys : kSampleEditPlugSoftKeys)
                                    : (st.running ? (fx ? kSampleEditFxBusySoftKeys : kSampleEditBusySoftKeys) : (fx ? kSampleEditFxSoftKeys : kSampleEditSoftKeys));
    ui::soft_keys(r, f.keys, key_row(*this, view, plain), 8);
  }
}

constexpr SampleEditScreen kSampleEditScreen{};

}  // namespace o3os::app
