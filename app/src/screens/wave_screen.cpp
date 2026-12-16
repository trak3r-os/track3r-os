// SPDX-License-Identifier: GPL-3.0-or-later
#include <o3os/app/screens/wave_screen.h>

#include "../sample_layout.h"
#include "../sample_text.h"

#include <o3os/app/chrome.h>
#include <o3os/app/frame.h>
#include <o3os/app/play_mode.h>
#include <o3os/app/sample_bank.h>
#include <o3os/app/screens/params_screen.h>
#include <o3os/app/text_format.h>
#include <o3os/ui/components.h>
#include <o3os/ui/plot/wave_view.h>

#include <cstring>

namespace o3os::app {

using ui::Color;
using ui::Face;
using ui::Rect;
using ui::Renderer;
namespace ip = model::instrument_param;

namespace {

// The kit's geometry (build-sample-ui/kit/IMPLEMENTACION.md): the lane is 12..788 from y=68, with a 21 px marker strip
// at its top, the wave under it and an 18 px ruler at its bottom; the thumbnail is 296..325 on the WAVE page; the value
// cells start at y=336 in four columns of 194. The width one click of the encoder is measured in stays kLaneW
// (wave_actions.cpp kLaneColumns).
constexpr int kLaneX = 12;
constexpr int kLaneW = 776;
constexpr int kLaneTop = 10;     // the lane starts at y = 68 (the pane starts at 58)
constexpr int kWaveLaneH = 221;  // 68..289: the WAVE page's lane
constexpr int kChopLaneH = 229;  // 68..297: the CHOP page's lane
constexpr int kSrcLaneH = 212;   // 68..280: the WAVETABLE and GRANULAR lanes
constexpr int kMarkStrip = 21;   // the marker strip at the top of the lane
constexpr int kRulerH = 18;      // the time ruler under the wave
constexpr int kOverviewY = 296;  // the WAVE page's thumbnail, 296..325
constexpr int kOverviewH = 29;
constexpr int kValuesY = 336;    // the WAVE page's value cells, 336..408
constexpr int kValuesH = 72;
constexpr int kInfoItemsY = 421; // the numeric help row of the WAVE page

struct Sample {
  unsigned slot = 0;
  const model::Instrument* inst = nullptr;
  SampleBank::Pcm pcm;
  bool valid = false;  // a sample instrument with audio
};

Sample sample_of(const Model& model, const ViewState& view) noexcept {
  Sample s;
  s.slot = wave_slot(view);
  s.inst = model.project != nullptr ? model.project->instrument(s.slot) : nullptr;
  s.pcm = model.samples != nullptr ? model.samples->pcm(s.slot) : SampleBank::Pcm{};
  s.valid = s.inst != nullptr && s.inst->kind == model::InstrumentKind::Sample && s.pcm.frames != 0u;
  return s;
}

Points points_of(const model::Instrument& in) noexcept {
  Points p;
  p.start = in.sampler.start;
  p.loop_start = in.sampler.loop_start;
  p.loop_end = in.sampler.loop_end;
  p.end = in.sampler.end;
  return p;
}

// True when the play mode loops (Loop fwd, Loop bwd, Ping-pong: 1..3), so that LOOP START and LOOP END are used (OS-AUDIT E-PLAY-03).
bool wave_loops(const model::Instrument& in) noexcept {
  const unsigned mode = in.sampler.play_mode & 7u;
  return mode >= 1u && mode <= 3u;
}

unsigned slices_of(const model::Instrument& in) noexcept {
  return in.sampler.slice_count > kMaxSliceCount ? kMaxSliceCount : in.sampler.slice_count;
}

// The x of a frame on the lane, or -1 when the window does not show it.
int lane_x(const Window& w, std::uint32_t frame) noexcept {
  if (frame < w.first || frame > w.first + w.span || w.span == 0u) {
    return -1;
  }
  return kLaneX + static_cast<int>(static_cast<std::uint64_t>(frame - w.first) * static_cast<std::uint64_t>(kLaneW - 1) / w.span);
}

bool peaks_match(const ui::plot::PeakCache* peaks, const SampleBank::Pcm& pcm) noexcept {
  return peaks != nullptr && peaks->valid() && peaks->built() && peaks->samples() == pcm.data && peaks->frames() == pcm.frames;
}

const char* const kPointNames[kPointCount] = {"START", "LOOP START", "LOOP END", "END"};
const char* const kPointFlags[kPointCount] = {"S", "LS", "LE", "E"};

// The thumbnail of the whole sample (a low-res envelope: the vertex count is capped, the kit's budget rule) with the
// frame of the window in view over it.
void draw_overview(Renderer& r, const Model& model, const Sample& s, const Window& w, const Rect& ov) noexcept {
  if (!peaks_match(model.peaks, s.pcm)) {
    return;
  }
  ui::plot::WaveStyle st;
  st.max_vertices = 64;  // the thumbnail is capped well under the lane's budget
  ui::plot::WaveMarks marks;
  marks.zero_line = true;
  (void)ui::plot::draw_wave(r, ov, *model.peaks, 0, ui::plot::WaveWindow{0, s.pcm.frames != 0u ? s.pcm.frames : 1u}, ui::plot::WaveMode::Vector, nullptr, 0, 0, marks, st);
  if (s.pcm.frames != 0u && w.span != 0u) {  // the visible window's frame (the whole sample when fitted)
    const int x0 = ov.x + static_cast<int>(static_cast<std::uint64_t>(w.first) * static_cast<std::uint64_t>(ov.w - 1) / s.pcm.frames);
    const int x1 = ov.x + static_cast<int>(static_cast<std::uint64_t>(w.first + w.span) * static_cast<std::uint64_t>(ov.w - 1) / s.pcm.frames);
    r.frame({x0, ov.y, x1 > x0 ? x1 - x0 : 1, ov.h}, Color::Text);
  }
  r.frame({ov.x - 1, ov.y - 1, ov.w + 2, ov.h + 2}, Color::TextDim);
}

}  // namespace

unsigned wave_slot(const ViewState& view) noexcept {
  return view.instrument >= 1 ? static_cast<unsigned>(view.instrument - 1) : 0u;
}

void wave_view_reset(ViewState& view) noexcept {
  view.wave.first = view.wave.span = 0;
  view.wave.slice = 0;
  view.sedit.first = view.sedit.span = 0;
  view.sedit.a = view.sedit.b = 0;
}

Window wave_window(const WaveState& state, std::uint32_t frames) noexcept {
  if (state.span == 0u) {
    return window_fit(frames);
  }
  return window_clamp(Window{state.first, state.span}, frames);
}

// The frame the zoom keeps still: the selected point's or slice's start when the window shows it, else the middle of the window.
static std::uint32_t anchor_of(const Model& model, const ViewState& view, const Sample& s, const Window& w) noexcept {
  std::uint32_t anchor = w.first + w.span / 2u;
  if (!s.valid) {
    return anchor;
  }
  std::uint32_t frame = 0;
  const WaveView wv = wave_view_of(model, view);
  if (wv == WaveView::Wavetable || wv == WaveView::Granular) {  // the window / the grain: where the zoom keeps still
    const FrameRange range = wv == WaveView::Wavetable ? wt_window_frames(s.pcm.frames, s.inst->sampler.wavetable_window_size, s.inst->sampler.wavetable_window)
                                                      : grain_frames(s.pcm.frames, s.inst->sampler.grain_position, s.inst->sampler.grain_length);
    frame = range.valid ? range.begin + (range.end - range.begin) / 2u : anchor;
  } else {
    std::uint32_t point = 0;
    if (wv == WaveView::Wave) {
      point = get_point(points_of(*s.inst), static_cast<PointId>(view.wave.point < kPointCount ? view.wave.point : 0u));
    } else if (view.wave.slice < slices_of(*s.inst)) {
      point = s.inst->sampler.slices[view.wave.slice];
    } else {
      return anchor;
    }
    frame = point_to_frame(point, s.pcm.frames);
  }
  return (frame >= w.first && frame <= w.first + w.span) ? frame : anchor;
}

bool wave_zoom(const Model& model, ViewState& view, int dir) noexcept {
  const Sample s = sample_of(model, view);
  if (s.pcm.frames == 0u || dir == 0) {
    return false;
  }
  const Window w = wave_window(view.wave, s.pcm.frames);
  const Window z = window_zoom(w, s.pcm.frames, dir, anchor_of(model, view, s, w));
  if (z.first == w.first && z.span == w.span) {
    return false;
  }
  view.wave.first = z.first;
  view.wave.span = z.span >= s.pcm.frames ? 0u : z.span;  // all of it again is fit
  return true;
}

bool wave_sync(const Model& model, ViewState& view) noexcept {
  const Sample s = sample_of(model, view);
  WaveState& ws = view.wave;
  const WaveState before = ws;
  const WaveView wv = wave_view_of(model, view);
  const unsigned rows = wave_source_rows(wv) != 0u ? wave_source_rows(wv) : kPointCount;  // the WAVETABLE and GRANULAR views keep their row here, 2 or 4 of them
  if (ws.point >= rows) {
    ws.point = 0;
  }
  if (rows != kPointCount) {
    view.page[screen_index(ScreenId::Wave)] = 0;  // they are one page
  }
  const unsigned count = s.inst != nullptr ? slices_of(*s.inst) : 0u;
  if (count == 0u) {
    ws.slice = 0;
  } else if (ws.slice >= count) {
    ws.slice = static_cast<std::uint8_t>(count - 1u);
  }
  if (s.pcm.frames == 0u || ws.span >= s.pcm.frames) {
    ws.first = 0;
    ws.span = 0;
  } else if (ws.span != 0u) {
    const Window w = window_clamp(Window{ws.first, ws.span}, s.pcm.frames);
    ws.first = w.first;
    ws.span = w.span;
  }
  return ws.point != before.point || ws.slice != before.slice || ws.first != before.first || ws.span != before.span;
}

const char* const* WaveScreen::shift_row(const ViewState& view) const noexcept {
  return view.page[screen_index(ScreenId::Wave)] == 1u ? kChopShiftKeys : kWaveShiftKeys;  // page 1 is the CHOP view (the WAVETABLE and GRANULAR ones reset to page 0)
}

WaveView wave_view_of(const Model& model, const ViewState& view) noexcept {
  const model::Instrument* in = model.project != nullptr ? model.project->instrument(wave_slot(view)) : nullptr;
  if (in != nullptr && in->kind == model::InstrumentKind::Sample) {
    if (in->sampler.play_mode == kPlayModeWavetable) {
      return WaveView::Wavetable;
    }
    if (in->sampler.play_mode == kPlayModeGranular) {
      return WaveView::Granular;
    }
  }
  return view.page[screen_index(ScreenId::Wave)] == 1u ? WaveView::Chop : WaveView::Wave;
}

unsigned wave_source_rows(WaveView v) noexcept { return v == WaveView::Wavetable ? 2u : (v == WaveView::Granular ? 4u : 0u); }

// Arriving on the screen: the play mode picks the page (OS-INSTUI S4, ui-map): the slice modes are the CHOP page's and every other mode the WAVE page, whatever page was left (a CHOP page left
// open on a one-shot, or kept across a project load, is not remembered). An instrument that is no sample instrument keeps the page it had.
void WaveScreen::enter(const Model& model, ViewState& view) const noexcept {
  const model::Instrument* in = model.project != nullptr ? model.project->instrument(wave_slot(view)) : nullptr;
  if (in != nullptr && in->kind == model::InstrumentKind::Sample) {
    view.page[screen_index(ScreenId::Wave)] = play_mode_is_slice(in->sampler.play_mode) ? 1 : 0;
  }
  (void)wave_sync(model, view);
}

bool WaveScreen::repress(const Model& model, ViewState& view) const noexcept {
  const WaveView v = wave_view_of(model, view);
  if (v == WaveView::Wavetable || v == WaveView::Granular) {
    return false;  // one page: the play mode picks the view
  }
  std::uint8_t& page = view.page[screen_index(ScreenId::Wave)];
  page = static_cast<std::uint8_t>((page + 1u) % pages());
  view.params.discard_pending();
  return true;
}

Context WaveScreen::field_context(const Model& model, const ViewState& view) const noexcept {
  switch (wave_view_of(model, view)) {
    case WaveView::Chop: return Context::WaveChop;
    case WaveView::Wavetable: return Context::WaveWt;
    case WaveView::Granular: return Context::WaveGran;
    case WaveView::Wave: break;
  }
  return Context::None;
}

core::ParamId WaveScreen::focus_param(const Model& model, const ViewState& view) const noexcept {
  const WaveView v = wave_view_of(model, view);
  static constexpr unsigned kWt[2] = {ip::WtPos, ip::WtSize};
  static constexpr unsigned kGran[4] = {ip::GrainPos, ip::GrainLength, ip::GrainShape, ip::GrainLoop};
  const unsigned at = view.wave.point;
  if (v == WaveView::Wavetable && at < 2u) {
    return core::param_id(core::ParamKind::Instrument, wave_slot(view), kWt[at]);
  }
  if (v == WaveView::Granular && at < 4u) {
    return core::param_id(core::ParamKind::Instrument, wave_slot(view), kGran[at]);
  }
  return core::ParamId::None;
}

int WaveScreen::count(const Model& model, const ViewState& view) const noexcept {
  const WaveView v = wave_view_of(model, view);
  if (wave_source_rows(v) != 0u) {
    return static_cast<int>(wave_source_rows(v));
  }
  if (v == WaveView::Wave) {
    return static_cast<int>(kPointCount);
  }
  const Sample s = sample_of(model, view);
  return s.inst != nullptr ? static_cast<int>(slices_of(*s.inst)) : 0;
}

int WaveScreen::position(const ViewState& view) const noexcept {
  return view.page[screen_index(ScreenId::Wave)] == 1u ? static_cast<int>(view.wave.slice) : static_cast<int>(view.wave.point);
}

bool WaveScreen::set_position(const Model& model, ViewState& view, int position) const noexcept {
  const int n = count(model, view);
  if (n <= 0) {
    return false;
  }
  const std::uint8_t to = static_cast<std::uint8_t>(position < 0 ? 0 : (position >= n ? n - 1 : position));
  // The WAVETABLE and GRANULAR views keep their row in `point` (the page value is whatever was left: it does not say which cursor this is).
  std::uint8_t& field = (wave_view_of(model, view) == WaveView::Chop) ? view.wave.slice : view.wave.point;
  const bool changed = field != to;
  field = to;
  return changed;
}

bool WaveScreen::step(const Model& model, ViewState& view, int dx, int dy) const noexcept {
  if (dy != 0) {
    return dx == 0 && wave_zoom(model, view, dy < 0 ? 1 : -1);  // Up zooms in, Down out
  }
  const int at = wave_view_of(model, view) == WaveView::Chop ? static_cast<int>(view.wave.slice) : static_cast<int>(view.wave.point);
  return dx != 0 && set_position(model, view, at + dx);
}

bool WaveScreen::pad_roles(const Model& model, const ViewState& view, PadRole (&roles)[48]) const noexcept {
  if (wave_view_of(model, view) != WaveView::Chop) {
    return false;
  }
  const Sample s = sample_of(model, view);
  const unsigned count = s.valid ? slices_of(*s.inst) : 0u;
  for (unsigned n = 0; n < 48u; ++n) {
    roles[n] = n < count ? (n == view.wave.slice ? PadRole::Front : PadRole::Back) : PadRole::Off;
  }
  return true;
}

void WaveScreen::render(const Model& model, const ViewState& view, Renderer& r, Rect covered) const noexcept {
  const ui::Theme& t = r.theme();
  const ui::Metrics& m = t.metrics;
  const Frame f = make_frame(t, kFrameRows);
  const Sample s = sample_of(model, view);
  const WaveView wv = wave_view_of(model, view);
  const bool chop = wv == WaveView::Chop;
  const bool src = wv == WaveView::Wavetable || wv == WaveView::Granular;  // OS-INSTUI S4: the window / the grain, edited as the source page's rows
  const WaveState& ws = view.wave;
  const std::uint32_t frames = s.pcm.frames;
  const Window w = wave_window(ws, frames);
  const Points pts = s.valid ? points_of(*s.inst) : Points{};
  const unsigned slices = s.valid ? slices_of(*s.inst) : 0u;
  const unsigned selected_slice = ws.slice < slices ? ws.slice : 0u;
  const unsigned selected_point = ws.point < kPointCount ? ws.point : 0u;
  const bool looped = s.valid && wave_loops(*s.inst);  // OS-AUDIT E-PLAY-03: the loop points count only in the loop modes (1..3): else they are dimmed and their marks are not drawn
  const unsigned rate = s.inst != nullptr ? s.inst->sample_rate : 0u;
  const Hidden hidden{covered};
  const int lane_h = chop ? kChopLaneH : (src ? kSrcLaneH : kWaveLaneH);
  const Rect lane = {kLaneX, f.pane.y + kLaneTop, kLaneW, lane_h};           // 12..788 from y=68
  const Rect wave = {kLaneX, lane.y + kMarkStrip, kLaneW, lane.h - kMarkStrip - kRulerH};  // under the marker strip, over the ruler
  const int mark_y = lane.y + 2;                                               // the marker strip's badges
  const bool live = model.head.on && model.head.slot == wave_slot(view) && model.head.span_on;  // the LIVE band of the voice that sounds now

  draw_chrome_bands(r, f, covered);

  // The status strip: the screen, the transport, the instrument, then what the page is about.
  if (!hidden(f.strip)) {
    StatusStrip strip(r, f);
    ui::FieldRow& row = strip.row();
    core::FixedString<24> text;
    row.put(Face::Display, "PLAYBACK", Color::ChromeText);
    strip.divider();
    strip.transport(view.playing);
    strip.divider();
    append_dec(text, wave_slot(view) + 1u, 2);
    if (s.inst != nullptr && s.inst->name[0] != '\0') {
      text.append(" ");
      append_clipped(text, s.inst->name, 10);
    }
    row.field("INS", Face::Data, text.c_str(), Color::ChromeDim, Color::ChromeText);
    text.clear();
    if (chop) {
      append_uint(text, slices);
      row.field("SLICES", Face::Data, text.c_str(), Color::ChromeDim, Color::ChromeText);
    } else {
      append_seconds(text, frames, rate);
      row.field("LENGTH", Face::Data, text.c_str(), Color::ChromeDim, Color::ChromeText);
      text.clear();
      append_uint(text, rate != 0u ? rate / 1000u : 44u);
      text.append(".");
      append_dec(text, (rate != 0u ? rate : 44100u) / 100u % 10u, 1);
      text.append(" KHZ");
      row.field("RATE", Face::Data, text.c_str(), Color::ChromeDim, Color::ChromeText);
    }
    strip.cpu(model.load);  // (ZC is not a strip field: it has its place in the numeric info row, the strip's right edge is the CPU's)
  }

  // The header: the pages, the one in view underlined; at the right the play mode, its key and the page gesture.
  if (!hidden(f.header)) {
    const int cap_y = ui::caps_y(t, Face::Label, f.header.y, f.header.h);
    const int w_wave = r.text_width("WAVE", Face::Label);
    if (src) {  // one page: the view is the play mode's
      const char* name = wv == WaveView::Wavetable ? "WAVETABLE" : "GRANULAR";
      r.text(kLaneX, cap_y, name, Color::ChromeText, Face::Label);
      r.panel({kLaneX, f.header.y + f.header.h - 2 * m.border, r.text_width(name, Face::Label), 2 * m.border}, Color::Sel);
    } else {
      r.text(kLaneX, cap_y, "WAVE", chop ? Color::ChromeDim : Color::ChromeText, Face::Label);
      r.text(kLaneX + w_wave + 4 * m.gap, cap_y, "CHOP", chop ? Color::ChromeText : Color::ChromeDim, Face::Label);
      const int ux = chop ? kLaneX + w_wave + 4 * m.gap : kLaneX;
      r.panel({ux, f.header.y + f.header.h - 2 * m.border, chop ? r.text_width("CHOP", Face::Label) : w_wave, 2 * m.border}, Color::Sel);
    }
    core::FixedString<48> hint;
    hint.assign(s.inst != nullptr && s.inst->kind == model::InstrumentKind::Sample ? kPlayModeNames[s.inst->sampler.play_mode & 7u] : "-");
    hint.append("   SHIFT+F1 mode   PLAYBACK next page");
    r.text(ui::kScreenW - 2 * m.pad - r.text_width(hint.c_str(), Face::Label), cap_y, hint.c_str(), Color::ChromeDim, Face::Label);
  }

  // The lane: the marker strip, the waveform with its marks, the ruler.
  if (!hidden(lane)) {
    r.frame({lane.x - 1, lane.y - 1, lane.w + 2, lane.h + 2}, Color::TextDim);
    if (!s.valid) {
      const char* none = frames == 0u ? "NO SAMPLE IN THIS INSTRUMENT" : "NOT A SAMPLE INSTRUMENT";
      r.text(lane.x + (lane.w - r.text_width(none, Face::Data)) / 2, wave.y + wave.h / 2 - 10, none, Color::TextDim, Face::Data);
      const char* how = "load one on SAMPLE LOAD; a pad chooses the instrument";
      r.text(lane.x + (lane.w - r.text_width(how, Face::Label)) / 2, wave.y + wave.h / 2 + 18, how, Color::TextDim, Face::Label);
    } else if (!peaks_match(model.peaks, s.pcm)) {
      const char* wait = "BUILDING THE WAVEFORM";
      r.text(lane.x + (lane.w - r.text_width(wait, Face::Data)) / 2, wave.y + wave.h / 2 - 10, wait, Color::TextDim, Face::Data);
    } else {
      ui::plot::WaveMarks marks;
      marks.zero_line = true;
      if (model.head.on && model.head.slot == wave_slot(view)) {  // the playhead of the last live voice (OS-FU3)
        marks.has_playhead = true;
        marks.playhead = model.head.frame;
        if (model.head.span_on) {  // ... and the interval it sounds: the LIVE band
          marks.has_live = true;
          marks.live_begin = model.head.span_begin;
          marks.live_end = model.head.span_end;
        }
      }
      FrameRange range;  // OS-INSTUI S4: the wavetable's window / the grain, marked as the selection
      if (wv == WaveView::Wavetable) {
        range = wt_window_frames(frames, s.inst->sampler.wavetable_window_size, s.inst->sampler.wavetable_window);
      } else if (wv == WaveView::Granular) {
        range = grain_frames(frames, s.inst->sampler.grain_position, s.inst->sampler.grain_length);
      }
      if (wv == WaveView::Wave) {
        marks.has_loop = looped;
        marks.loop_start = point_to_frame(pts.loop_start, frames);
        marks.loop_end = point_to_frame(pts.loop_end, frames);
      } else if (src) {
        marks.has_selection = range.valid;
        marks.sel_begin = range.begin;
        marks.sel_end = range.end;
      } else if (slices != 0u) {
        marks.has_selection = true;
        marks.sel_begin = point_to_frame(s.inst->sampler.slices[selected_slice], frames);
        marks.sel_end = selected_slice + 1u < slices ? point_to_frame(s.inst->sampler.slices[selected_slice + 1u], frames) : frames;
        const unsigned n = slices < ui::plot::kWaveMaxSlices ? slices : ui::plot::kWaveMaxSlices;
        marks.slice_count = n;
        for (unsigned i = 0; i < n; ++i) {
          marks.slices[i] = point_to_frame(s.inst->sampler.slices[i], frames);
        }
      }
      (void)ui::plot::draw_wave(r, wave, *model.peaks, 0, ui::plot::WaveWindow{w.first, w.span}, ui::plot::WaveMode::Vector, nullptr, 0, 0, marks,
                                ui::plot::WaveStyle{});
      draw_kit_ruler(r, wave, w.first, w.span, rate);
      if (src && range.valid && !live) {  // the window's start / the grain's centre as a line in the playing colour, wider while the position is the row being edited
        const std::uint32_t at = wv == WaveView::Wavetable ? range.begin : range.begin + (range.end - range.begin) / 2u;
        const int x = lane_x(w, at);
        if (x >= 0) {
          const int lw = selected_point == 0u ? 4 : 2;
          r.panel({x - lw / 2, wave.y, lw, wave.h}, Color::Play);
        }
      }
      // The markers in the strip: START and END always as flags (the selected one wider and in the playing colour, as a line through the wave too);
      // the loop points as badges where the play mode loops, dimmed but still editable otherwise (OS-AUDIT E-PLAY-03).
      for (unsigned i = 0; i < kPointCount && !src; ++i) {
        const bool edge = i == static_cast<unsigned>(PointId::Start) || i == static_cast<unsigned>(PointId::End);
        if (!edge && (chop || !looped)) {
          continue;
        }
        const int x = lane_x(w, point_to_frame(get_point(pts, static_cast<PointId>(i)), frames));
        if (x < 0) {
          continue;
        }
        const bool sel = !chop && i == selected_point;
        if (edge) {
          const int lw = sel ? 4 : 2;
          r.panel({x - lw / 2, wave.y, lw, wave.h}, sel ? Color::Play : Color::Accent);
          if (!chop) {  // in CHOP the start / end flags would sit on the plot's frame and on slice 01's chip; the edge line stays, the slice numbers name the cuts
            r.text(x - 3, mark_y, kPointFlags[i], sel ? Color::Play : Color::Accent, Face::Micro);
          }
        } else {
          draw_marker(r, x, mark_y, kPointFlags[i], sel ? Color::Accent : Color::Fx, sel ? Color::AccentText : Color::Pane);
          if (sel) {
            r.panel({x - 2, wave.y, 4, wave.h}, Color::Play);
          }
        }
      }
      if (chop) {  // the slices' numbers in the strip; with 48 cuts only the selected one keeps its number
        int last_end = -1000;
        for (unsigned i = 0; i < slices; ++i) {
          const bool sel = i == selected_slice;
          if (slices > 16u && !sel) {
            continue;
          }
          const int x = lane_x(w, point_to_frame(s.inst->sampler.slices[i], frames));
          if (x < 0) {
            continue;
          }
          core::FixedString<4> num;
          append_dec(num, i + 1u, 2);
          const int tw = r.text_width(num.c_str(), Face::Label);
          if (!sel && x - tw / 2 < last_end + 3) {
            continue;
          }
          draw_marker(r, x, mark_y, num.c_str(), sel ? Color::Accent : Color::Empty, sel ? Color::AccentText : Color::Text);
          last_end = x + tw / 2;
        }
      }
      if (src && live) {  // the LIVE badge at the strip's right: what the voice sounds now
        core::FixedString<24> lb;
        lb.assign("LIVE ");
        if (wv == WaveView::Wavetable) {
          const unsigned wsize = model.head.span_end - model.head.span_begin;
          append_uint(lb, wsize != 0u ? model.head.span_begin / wsize : 0u);
        } else {
          core::FixedString<16> sec;
          append_seconds(sec, model.head.span_begin, rate);
          lb.append(sec.c_str());
        }
        const int bw = r.text_width(lb.c_str(), Face::Label) + 12;
        draw_marker(r, kLaneX + kLaneW - bw / 2 - 4, mark_y, lb.c_str(), Color::Play, Color::PlayText);
      }
    }
  }

  // The WAVE page: the thumbnail, the four value cells, the numeric help row.
  if (!chop && !src) {
    if (s.valid && peaks_match(model.peaks, s.pcm) && !hidden({kLaneX, kOverviewY, kLaneW, kOverviewH})) {
      draw_overview(r, model, s, w, {kLaneX, kOverviewY, kLaneW, kOverviewH});
    }
    if (s.valid) {
      for (unsigned i = 0; i < kPointCount; ++i) {
        const Rect cell = {kLaneX + static_cast<int>(i) * 194, kValuesY, 192, kValuesH};
        if (hidden(cell)) {
          continue;
        }
        const bool sel = i == selected_point;
        const bool unused = !looped && (i == static_cast<unsigned>(PointId::LoopStart) || i == static_cast<unsigned>(PointId::LoopEnd));  // dim, not hidden
        core::FixedString<16> val;
        append_seconds(val, point_to_frame(get_point(pts, static_cast<PointId>(i)), frames), rate);
        core::FixedString<16> sub;
        append_uint(sub, point_to_frame(get_point(pts, static_cast<PointId>(i)), frames));
        sub.append(" fr");
        draw_value_cell(r, cell, kPointNames[i], val.c_str(), sub.c_str(), sel, unused);
      }
      // The numeric help row: ZOOM, ZC, then the loop's span and discontinuity where the mode loops, else the length and "INACTIVE".
      const char* keys[4] = {"ZOOM", "ZC", "LOOP", "JUMP"};
      core::FixedString<16> vals[4];
      Color cols[4] = {Color::Text, Color::Text, Color::Text, Color::Text};
      vals[0].assign("x");
      append_uint(vals[0], w.span == 0u || w.span >= frames ? 1u : frames / w.span);
      vals[1].assign(ws.zc ? "ON" : "OFF");
      cols[1] = ws.zc ? Color::Vol : Color::Text;
      if (looped) {
        const std::uint32_t fls = point_to_frame(pts.loop_start, frames);
        const std::uint32_t fle = point_to_frame(pts.loop_end, frames);
        append_seconds(vals[2], fle > fls ? fle - fls : 0u, rate);
        const std::uint32_t fs = point_to_frame(pts.start, frames);
        const std::uint32_t fe = point_to_frame(pts.end, frames);
        const bool loops = fls >= fs && fls < fle && fle <= fe;
        const LoopLevels lv = loops ? loop_levels(s.pcm.data, frames, fls, fle) : LoopLevels{};
        if (lv.valid) {
          char num[7];
          level_text(num, static_cast<std::int32_t>(lv.jump), false);
          vals[3].assign(num);
        } else {
          vals[3].assign("--");
        }
      } else {
        keys[2] = "LENGTH";
        append_seconds(vals[2], frames, rate);
        keys[3] = "LOOP";
        vals[3].assign("INACTIVE");
        cols[3] = Color::TextDim;
      }
      const char* vptrs[4] = {vals[0].c_str(), vals[1].c_str(), vals[2].c_str(), vals[3].c_str()};
      if (!hidden({kLaneX, kInfoItemsY, kLaneW, 20})) {
        draw_info_items(r, kInfoItemsY, 4, keys, vptrs, cols);
      }
    }
  }

  // The CHOP page: three value cells, the pads, the numeric help row.
  if (chop && s.valid) {
    const int cy = 311, ch = 75;
    core::FixedString<16> v0, v1, v2, s0, s1, s2;
    v0.assign("");
    append_dec(v0, selected_slice + 1u, 2);
    v0.append(" / ");
    append_uint(v0, slices);
    s0.assign("PAD ");
    append_dec(s0, selected_slice + 1u, 2);
    const std::uint32_t from = slices != 0u ? point_to_frame(s.inst->sampler.slices[selected_slice], frames) : 0u;
    const std::uint32_t to = slices != 0u && selected_slice + 1u < slices ? point_to_frame(s.inst->sampler.slices[selected_slice + 1u], frames) : frames;
    append_seconds(v1, from, rate);
    append_uint(s1, from);
    s1.append(" fr");
    append_seconds(v2, to > from ? to - from : 0u, rate);
    append_uint(s2, to > from ? to - from : 0u);
    s2.append(" fr");
    const Rect c0 = {kLaneX, cy, 172, ch};
    const Rect c1 = {kLaneX + 174, cy, 172, ch};
    const Rect c2 = {kLaneX + 348, cy, 172, ch};
    if (!hidden(c0)) {
      draw_value_cell(r, c0, "SLICE", v0.c_str(), s0.c_str(), true, false);
    }
    if (!hidden(c1)) {
      draw_value_cell(r, c1, "START", v1.c_str(), s1.c_str(), false, false);
    }
    if (!hidden(c2)) {
      draw_value_cell(r, c2, "LENGTH", v2.c_str(), s2.c_str(), false, false);
    }
    // The pads as the board has them, from x=548: 4 rows of 12; a pad that has a slice is filled, the selected one hot.
    const int gx = 548, gy = 315;
    for (unsigned n = 0; n < 48u; ++n) {
      const Rect pad = {gx + static_cast<int>(n % 12u) * 20, gy + static_cast<int>(n / 12u) * 18, 17, 15};
      if (hidden(pad)) {
        continue;
      }
      if (n < slices) {
        r.panel(pad, n == selected_slice ? Color::Accent : Color::Sel);
      } else {
        r.frame(pad, Color::TextDim);
      }
    }
    const char* keys[4] = {"EVEN", "ZC", "ZOOM", "PLAYING"};
    core::FixedString<16> vals[4];
    Color cols[4] = {Color::Text, Color::Text, Color::Text, Color::Play};
    append_uint(vals[0], ws.even);
    vals[1].assign(ws.zc ? "ON" : "OFF");
    cols[1] = ws.zc ? Color::Vol : Color::Text;
    vals[2].assign("x");
    append_uint(vals[2], w.span == 0u || w.span >= frames ? 1u : frames / w.span);
    // PLAYING: the slice the voice is in now, from the playhead's frame (the last slice that starts at or before it); "--" with no voice here or no slice
    unsigned playing = 0;
    for (unsigned i = 0; i < slices; ++i) {
      if (point_to_frame(s.inst->sampler.slices[i], frames) <= model.head.frame) {
        playing = i + 1u;
      }
    }
    if (model.head.on && model.head.slot == wave_slot(view) && playing != 0u) {
      append_dec(vals[3], playing, 2);
    } else {
      vals[3].assign("--");
      cols[3] = Color::TextDim;
    }
    const char* vptrs[4] = {vals[0].c_str(), vals[1].c_str(), vals[2].c_str(), vals[3].c_str()};
    if (!hidden({kLaneX, 415, kLaneW, 20})) {
      draw_info_items(r, 415, 4, keys, vptrs, cols);
    }
  }

  // The WAVETABLE and GRANULAR pages: the numeric help row under the lane, then the value cells.
  if (src && s.valid) {
    const char* keys[4] = {"ZOOM", "SET", "LIVE", "SPAN"};
    core::FixedString<16> vals[4];
    Color cols[4] = {Color::Text, Color::Instr, Color::Play, Color::Text};
    vals[0].assign("x");
    append_uint(vals[0], w.span == 0u || w.span >= frames ? 1u : frames / w.span);
    const unsigned n = wave_source_rows(wv);
    static constexpr unsigned kWtFields[2] = {ip::WtPos, ip::WtSize};
    static constexpr unsigned kGranFields[4] = {ip::GrainPos, ip::GrainLength, ip::GrainShape, ip::GrainLoop};
    char value[core::kParamTextChars + 1];
    params_source_text(model, wave_slot(view), wv == WaveView::Wavetable ? kWtFields[0] : kGranFields[0], value);
    vals[1].assign(value);
    if (live) {
      if (wv == WaveView::Wavetable) {
        const unsigned wsize = model.head.span_end - model.head.span_begin;
        append_uint(vals[2], wsize != 0u ? model.head.span_begin / wsize : 0u);
      } else {
        append_seconds(vals[2], model.head.span_begin, rate);
      }
    } else {
      vals[2].assign("--");
      cols[2] = Color::TextDim;
    }
    if (wv == WaveView::Wavetable) {
      const unsigned wsize = wt_play_size(s.inst->sampler.wavetable_window_size, frames);
      append_uint(vals[3], wsize);
      vals[3].append(" smp");
      // the edge cases, told apart from an invalid table or an LFO off: one window in the stack, or a depth under one window
      const unsigned windows = wt_windows(frames, wsize);
      if (wsize == 0u || windows <= 1u) {
        vals[1].assign("1 WINDOW ONLY");  // (at most 16 characters: the value buffer, and the width of the item)
        cols[1] = Color::AccentText;
      } else if (s.inst->sampler.lfo[3].amount * static_cast<float>(windows) < 1.0f) {
        vals[1].assign("DEPTH < 1 WINDOW");
        cols[1] = Color::AccentText;
      }
    } else {
      append_uint(vals[3], s.inst->sampler.grain_length);
      vals[3].append(" smp");
      // a sweep that cannot reach a grain's width away from the base: DEPTH < 1 GRAIN
      const unsigned glen = s.inst->sampler.grain_length >= 44u ? s.inst->sampler.grain_length : 441u;
      if (frames != 0u && s.inst->sampler.lfo[4].amount * 65535.0f < static_cast<float>(glen) * 65535.0f / static_cast<float>(frames)) {
        vals[1].assign("DEPTH < 1 GRAIN");
        cols[1] = Color::AccentText;
      }
    }
    const char* vptrs[4] = {vals[0].c_str(), vals[1].c_str(), vals[2].c_str(), vals[3].c_str()};
    if (!hidden({kLaneX, 303, kLaneW, 20})) {
      draw_info_items(r, 303, 4, keys, vptrs, cols);
    }
    // The rows of the view as value cells: WAVETABLE two columns, GRANULAR four (the source page's descriptors and words).
    static constexpr unsigned kWtFieldsAll[2] = {ip::WtPos, ip::WtSize};
    static constexpr unsigned kGranFieldsAll[4] = {ip::GrainPos, ip::GrainLength, ip::GrainShape, ip::GrainLoop};
    static constexpr const char* kWtNames[2] = {"POSITION", "WINDOW"};
    static constexpr const char* kGranNames[4] = {"POSITION", "LENGTH", "SHAPE", "LOOP"};
    const unsigned cw = wv == WaveView::Wavetable ? 211 : 194;
    for (unsigned i = 0; i < n; ++i) {
      const Rect cell = {kLaneX + static_cast<int>(i) * static_cast<int>(cw), 330, static_cast<int>(cw) - 2, 84};
      if (hidden(cell)) {
        continue;
      }
      const bool sel = i == selected_point;
      char v[core::kParamTextChars + 1];
      params_source_text(model, wave_slot(view), wv == WaveView::Wavetable ? kWtFieldsAll[i] : kGranFieldsAll[i], v);
      core::FixedString<24> val;
      val.assign(v);
      const core::ParamDesc* d = model::param_desc(core::param_id(core::ParamKind::Instrument, wave_slot(view), wv == WaveView::Wavetable ? kWtFieldsAll[i] : kGranFieldsAll[i]));
      core::FixedString<24> sub;
      if (d != nullptr && d->unit_text[0] != '\0') {
        sub.assign(d->unit_text);
      }
      if (wv == WaveView::Wavetable && i == 0u) {  // how far the table goes: the window's number among the windows
        sub.assign("INDEX 0..");
        const unsigned windows = wt_windows(frames, wt_play_size(s.inst->sampler.wavetable_window_size, frames));
        append_uint(sub, windows != 0u ? windows - 1u : 0u);
      }
      draw_value_cell(r, cell, wv == WaveView::Wavetable ? kWtNames[i] : kGranNames[i], val.c_str(), sub.c_str(), sel, false);
    }
  }

  // The info line and the key row.
  if (!hidden(f.info)) {
    core::FixedString<64> left;
    if (!s.valid) {
      left.assign("no sample");
    } else if (model.samples != nullptr && model.samples->rebind_pending()) {
      left.assign("SOUNDS WHEN STOPPED");
    } else if (chop) {
      left.assign(s.inst->sampler.play_mode == 5u ? "beat slice: pads play slices" : "not in beat slice mode: ADD or EVEN");
    } else if (wv == WaveView::Wave && !looped && (selected_point == static_cast<unsigned>(PointId::LoopStart) || selected_point == static_cast<unsigned>(PointId::LoopEnd))) {
      left.assign("LOOP POINTS: LOOP FWD, BWD OR PING-PONG ONLY");  // OS-AUDIT E-PLAY-03 (O8): the row stays, dimmed, and says why
    } else if (src) {
      left.assign(wv == WaveView::Wavetable ? "wavetable: a window oscillator" : "granular: a grain at a position");
    } else {
      append_uint(left, frames);
      left.append(" frames   ");
      append_uint(left, rate != 0u ? rate : 44100u);
      left.append(" Hz");
    }
    draw_info_line(r, f, left.c_str(),
                   src ? "left/right: field   encoder: edit   up/down: zoom" : (chop ? "pad: play  shift+pad: select  left/right: slice  encoder: start" : "left/right: point   up/down: zoom   encoder: move   F6: listen"));
  }
  if (!hidden(f.keys) && !view.overlay_keys()) {
    ui::soft_keys(r, f.keys, key_row(*this, view, wv == WaveView::Wavetable ? kWtSoftKeys : (wv == WaveView::Granular ? kGranSoftKeys : (chop ? kChopSoftKeys : kWaveSoftKeys))), 8);
  }
}

constexpr WaveScreen kWaveScreen{};

}  // namespace o3os::app
