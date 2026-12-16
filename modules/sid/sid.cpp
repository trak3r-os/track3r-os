// SPDX-License-Identifier: MIT
//
// The SID module (OS-SID): the descriptor and the glue around sid_dsp.h (the voice), and the two views. Written from scratch against the SDK (module/sdk/o3module.h); the descriptor, the
// parameter table and the view ids come from module.json through sid_gen.h (tools/o3m_gen.py). One mono voice an instance.
#include <o3module.h>
#include <o3m_plot.h>

#include "sid_dsp.h"
#include "sid_gen.h"

namespace {

using sid::Voice;

static_assert(sizeof(Voice) <= SID_STATE_BYTES, "module.json: state_bytes is too small for the voice");

int init(void* raw, const o3m_host* host) {
  if (host->size < sizeof(o3m_host)) {
    return 1;
  }
  sid::voice_init(*static_cast<Voice*>(raw), host);
  return 0;
}

void set_param(void* raw, uint32_t id, float value) { sid::voice_set_param(*static_cast<Voice*>(raw), id, value); }

void note_on(void* raw, uint32_t note, uint32_t velocity, uint32_t flags) {
  // A live legato key retriggers like any other: the voice is a chip's, not a slide synth's. A note the HOST ramps over the one that sounds (a Glide or Slide of the pattern, OS-MODPITCH) keeps
  // the envelope and only moves the pitch.
  const uint32_t ramp = O3M_NOTE_LEGATO | O3M_NOTE_RAMP;
  sid::voice_note_on(*static_cast<Voice*>(raw), note, velocity, (flags & ramp) == ramp);
}

// ABI 1.8: the Slide and Glide FX of a pattern (module.json "pitch").
void pitch(void* raw, float semitones, float per_frame) { sid::voice_pitch(*static_cast<Voice*>(raw), semitones, per_frame); }

void note_off(void* raw, uint32_t note) {
  (void)note;  // one voice: any note-off releases it
  sid::voice_note_off(*static_cast<Voice*>(raw));
}

void shutdown(void*) {}

O3M_HOT uint32_t render(void* raw, const float* in, float* out, uint32_t frames) {
  (void)in;
  return sid::voice_render(*static_cast<Voice*>(raw), out, frames);
}

// ---- the views (ABI 1.1), drawn from the parameter values the page hands over (canvas->params), never from the voice --------------------------------------------------
// WAVE: two periods of the chosen wave (the pulse with its width, the combined waves from the module's table, 48 steps of the noise register) and its name. ENVELOPE: the level against the time
// for the note held a while and released, with the times of the C64 table the A, D and R values mean. Budget: the wave is one polyline (at most 97 points) and one text; the envelope is one
// curve with axes (64 points). All views of a page share 700 estimated display-list words (module/view.h).

using sid::detail::clampf;

constexpr uint32_t kEnvPoints = 64;
constexpr uint32_t kNoiseSteps = 48;
constexpr uint32_t kCombPoints = 97;

uint32_t whole(float x, float hi) { return static_cast<uint32_t>(clampf(x, 0.0f, hi) + 0.5f); }

void draw_wave(o3m_canvas* c, const float* p) {
  const o3m_draw_api* api = c->draw;
  const uint32_t wave = whole(p[SID_PARAM_WAVE], 7.0f);
  const uint32_t model = whole(p[SID_PARAM_MODEL], 1.0f);
  const float pw = clampf(p[SID_PARAM_PULSE_WIDTH], 1.0f, 99.0f) * 0.01f;
  const bool has_pulse = wave == sid::kPulse || wave >= sid::kPulseSaw;
  const bool width_edit = has_pulse && o3p_focus(c) == static_cast<int32_t>(SID_PARAM_PULSE_WIDTH);  // the cursor is on the width: its edges are marked
  // the name on the left, the pulse width on the right when the wave has one, the oscillator frame under them: the trace is inset so that its first and last edges never sit on the frame
  api->text(c, 4, 0, sid_labels_wave[wave], O3M_FACE_LABEL, O3M_COLOR_TEXT);
  if (has_pulse) {
    char txt[12];
    uint32_t n = o3p_strcpy(txt, "PW ");
    n += o3p_utoa(txt + n, whole(p[SID_PARAM_PULSE_WIDTH], 99.0f));
    txt[n++] = '%';
    txt[n] = '\0';
    api->text(c, c->width - 4 - api->text_width(c, txt, O3M_FACE_LABEL), 0, txt, O3M_FACE_LABEL, width_edit ? O3M_COLOR_ACCENT : O3M_COLOR_TEXT_DIM);
  }
  o3p_frame f;
  if (!o3p_wave_frame(c, &f, o3p_face_h(c, O3M_FACE_LABEL) + 4)) {
    return;
  }
  const int32_t left = f.x0, right = f.x1, top = f.y0, bottom = f.y1;
  const int32_t mid = (top + bottom) / 2;
  int16_t xy[2u * (2u * kNoiseSteps + 1u)];
  uint32_t n = 0;
  const auto pt = [&](int32_t x, int32_t y) {
    xy[n++] = static_cast<int16_t>(x);
    xy[n++] = static_cast<int16_t>(y);
  };
  const int32_t span = right - left;
  const int32_t period = span / 2;  // two periods
  int32_t edge[2] = {-1, -1};       // the pulse's falling edges
  if (wave == sid::kSaw) {
    pt(left, bottom);
    pt(left + period, top);
    pt(left + period, bottom);
    pt(right, top);
  } else if (wave == sid::kTriangle) {
    pt(left, top);
    pt(left + period / 2, bottom);
    pt(left + period, top);
    pt(left + period + period / 2, bottom);
    pt(right, top);
  } else if (wave == sid::kPulse) {
    const int32_t dw = static_cast<int32_t>(static_cast<float>(period) * pw);
    for (int32_t k = 0; k < 2; ++k) {  // the high part of each period is tinted: the width is an area as well as an edge
      api->rect(c, left + k * period + 1, top + 1, dw > 1 ? dw - 1 : 1, mid - top - 1, O3M_COLOR_EMPTY);
    }
    pt(left, bottom);
    for (int32_t k = 0; k < 2; ++k) {
      const int32_t x0 = left + k * period;
      pt(x0, top);
      pt(x0 + dw, top);
      pt(x0 + dw, bottom);
      edge[k] = x0 + dw;
      if (k == 0) {
        pt(x0 + period, bottom);
      }
    }
    pt(right, bottom);
  } else if (wave == sid::kNoise) {  // the register's steps from the seed, each held for one cell, the 8-bit output as the height
    uint32_t r = sid::kLfsrSeed;
    for (uint32_t k = 0; k < kNoiseSteps; ++k) {
      r = sid::lfsr_step(r);
      const int32_t y = bottom - static_cast<int32_t>(sid::noise_byte(r)) * (bottom - top) / 255;
      pt(left + span * static_cast<int32_t>(k) / static_cast<int32_t>(kNoiseSteps), y);
      pt(left + span * static_cast<int32_t>(k + 1u) / static_cast<int32_t>(kNoiseSteps), y);
    }
  } else {  // a combined wave: the table's value at each point, gated by the pulse in all but SAW+TRI
    const uint8_t* tab = sid::kTables.t[model * 4u + (wave - sid::kSawTri)];
    for (uint32_t k = 0; k < kCombPoints; ++k) {
      const float ph2 = 2.0f * static_cast<float>(k) / static_cast<float>(kCombPoints - 1u);  // 0..2
      const float ph = ph2 >= 1.0f ? ph2 - 1.0f : ph2;
      const uint32_t idx = static_cast<uint32_t>(ph * static_cast<float>(sid::kTableN - 1u) + 0.5f);
      const bool gated = wave != sid::kSawTri && ph >= pw;
      const int32_t h = gated ? 0 : static_cast<int32_t>(tab[idx]);
      pt(left + span * static_cast<int32_t>(k) / static_cast<int32_t>(kCombPoints - 1u), bottom - h * (bottom - top) / 255);
    }
  }
  api->polyline(c, xy, n / 2u, O3M_COLOR_INSTR);
  if (width_edit) {
    if (edge[0] >= 0) {  // the pulse: both falling edges thick in the accent colour
      for (int32_t k = 0; k < 2; ++k) {
        api->rect(c, edge[k] - 1, top, 3, bottom - top + 1, O3M_COLOR_ACCENT);
      }
    } else {  // a combined wave: the gate's edge, at the width of each period
      for (int32_t k = 0; k < 2; ++k) {
        api->rect(c, left + k * period + static_cast<int32_t>(static_cast<float>(period) * pw) - 1, top, 3, bottom - top + 1, O3M_COLOR_ACCENT);
      }
    }
  }
}

// The envelope the voice runs, in the family's language (o3m_plot.h): the C64 table's times for the A, D and R values, so the axis says what the 4-bit values mean; a frame with a time axis (ms, s from
// five seconds), the key-up line, the curve thick, the points A, D, S, R and the segment the cursor edits in the text colour. The segments are linear: five exact corners.
void draw_envelope(o3m_canvas* c, const float* p) {
  const uint32_t a = whole(p[SID_PARAM_ATTACK], 15.0f);
  const uint32_t d = whole(p[SID_PARAM_DECAY], 15.0f);
  const uint32_t s = whole(p[SID_PARAM_SUSTAIN], 15.0f);
  const uint32_t r = whole(p[SID_PARAM_RELEASE], 15.0f);
  const float sus = static_cast<float>(s) * (1.0f / 15.0f);  // the level as a fraction (the counter's byte is s x 0x11 of 255)
  // the C64 table's times: the decay and the release are the table's time for a full-scale fall, so a fall to the sustain level (or from it to 0) takes its share of that
  const float ta = static_cast<float>(sid::kAttackMs[a]);
  const float td = static_cast<float>(sid::kDecayMs[d]) * (1.0f - sus);
  const float tr = static_cast<float>(sid::kDecayMs[r]) * sus;
  float hold = 0.25f * (ta + td + tr);
  hold = hold < 50.0f ? 50.0f : (hold > 1000.0f ? 1000.0f : hold);
  const float t_off = ta + td + hold;  // the note ends here (ms)
  const float total = t_off + (tr > 1.0f ? tr : 1.0f);
  const int32_t focus = o3p_focus(c);
  o3p_frame f;
  if (!o3p_time_plot(c, &f, o3p_face_h(c, O3M_FACE_LABEL) + 6, total)) {
    return;
  }
  o3p_time_grid(c, &f, total);
  const float t[5] = {0.0f, ta, ta + td, t_off, total};
  const float y[5] = {0.0f, 1.0f, sus, sus, 0.0f};
  o3p_fill(c, &f, total, t, y, 5, O3M_COLOR_VOL);
  o3p_time_axis(c, &f, total, t_off, 4, 1);
  const int32_t hot = focus == static_cast<int32_t>(SID_PARAM_ATTACK) ? 0 : (focus == static_cast<int32_t>(SID_PARAM_DECAY) ? 1 : (focus == static_cast<int32_t>(SID_PARAM_SUSTAIN) ? 2 : (focus == static_cast<int32_t>(SID_PARAM_RELEASE) ? 3 : -1)));
  o3p_series(c, &f, total, t, y, 5, O3M_COLOR_VOL, 1, 0.0f, 0.0f);
  if (hot >= 0 && t[hot + 1] > t[hot]) {  // the segment the cursor edits, over the curve in the text colour (none when it has no length)
    o3p_series(c, &f, total, t, y, 5, O3M_COLOR_TEXT, 1, t[hot], t[hot + 1]);
  }
  static const char* const kPhase[4] = {"A", "D", "S", "R"};
  for (uint32_t k = 0; k < 4u; ++k) {
    if (k == 1u && td < 0.02f * total) {
      continue;  // no decay to speak of: D falls on A
    }
    o3p_phase_mark(c, &f, total, t[k + 1u], y[k + 1u], O3M_COLOR_VOL, kPhase[k], hot == static_cast<int32_t>(k), k == 0u ? O3P_BELOW_RIGHT : (k == 2u ? O3P_ABOVE_LEFT : O3P_ABOVE_RIGHT));
  }
}

// 2^x and log2(x) for the filter view (a canvas carries no host table): the Taylor series of 2^f on 0..1 (error below 2e-6), and log2 by the exponent and the series of atanh on the mantissa (error below 3e-6).
float fexp2(float x) {
  x = clampf(x, -60.0f, 60.0f);
  float whole = static_cast<float>(static_cast<int32_t>(x));
  whole = whole > x ? whole - 1.0f : whole;
  const float f = x - whole;
  const float p = 1.0f + f * (0.69314718f + f * (0.24022651f + f * (0.05550411f + f * (0.00961813f + f * (0.00133336f + f * 0.00015403f)))));
  return p * __builtin_bit_cast(float, static_cast<uint32_t>(static_cast<int32_t>(whole) + 127) << 23);
}

float flog2(float x) {  // x > 0
  const uint32_t b = __builtin_bit_cast(uint32_t, x);
  const float m = __builtin_bit_cast(float, (b & 0x007FFFFFu) | 0x3F800000u);  // 1 .. 2
  const float t = (m - 1.0f) / (m + 1.0f);
  const float t2 = t * t;
  return static_cast<float>(static_cast<int32_t>(b >> 23) - 127) + 2.8853901f * t * (1.0f + t2 * (0.33333333f + t2 * (0.2f + t2 * 0.14285714f)));
}

// Ascending frequencies f[0..n-1] spanning the plot's whole range with the cutoff at the middle: f[0] == lo, f[n-1] == hi, f[m] == fc exactly (m = n/2), crowded round fc
// (a resonant peak is a few percent wide): left of it fc * 2^(log2(lo/fc) * a^1.6), right of it fc * 2^(log2(hi/fc) * a^1.6), a running 1 -> 0 on the left and 0 -> 1 on the
// right. A half is empty when fc sits on an edge (lo or hi): the repeated points are fine, the series stays non-decreasing.
void response_grid(float* f, uint32_t n, float fc, float lo, float hi) {
  fc = clampf(fc, lo, hi);
  const uint32_t m = n / 2u;
  const float l2 = flog2(lo / fc);  // <= 0
  const float h2 = flog2(hi / fc);  // >= 0
  for (uint32_t i = 0; i < n; ++i) {
    if (i <= m) {
      const float a = static_cast<float>(m - i) / static_cast<float>(m);  // 1 .. 0
      f[i] = fc * fexp2(l2 * (a == 0.0f ? 0.0f : fexp2(1.6f * flog2(a))));
    } else {
      const float a = static_cast<float>(i - m) / static_cast<float>(n - 1u - m);  // 0 .. 1
      f[i] = fc * fexp2(h2 * (a == 0.0f ? 0.0f : fexp2(1.6f * flog2(a))));
    }
  }
  f[0] = lo;
  f[n - 1u] = hi;
  f[m] = fc;
}

// FILTER: the magnitude of the mix of low, band and high pass at the cutoff the knob says (the key's and the envelope's shifts are not drawn), 20 Hz to 20 kHz, -48 to +24 dB, 97 points
// crowded round the cutoff (a resonant peak is a few percent wide). The page's three views share 700 estimated display-list words (wave 122, envelope 339, this one 217: 678), so the curve has
// no axes (they cost 200 words) and only 97 points. With w = f / fc and the damping k the three responses share the denominator (1 - w^2) + j k w; the numerator is
// lp - hp w^2 + j bp k w (the band pass is weighted by k): the analogue prototype of the filter, which the filter's own prewarping makes exact at the cutoff. Mode OFF is a flat line.
constexpr uint32_t kFilterPoints = 97;  // odd: the middle point is exactly the cutoff

void draw_filter(o3m_canvas* c, const float* p) {
  const o3m_draw_api* api = c->draw;
  const uint32_t mode = whole(p[SID_PARAM_MODE], 7.0f);
  const uint32_t model = whole(p[SID_PARAM_MODEL], 1.0f);
  const float cut = clampf(p[SID_PARAM_CUTOFF], 0.0f, 100.0f) * 0.01f;
  const float res = clampf(p[SID_PARAM_RESONANCE], 0.0f, 15.0f);
  const float u = model == 0u ? cut * cut * (3.0f - 2.0f * cut) : cut;
  const float fc = fexp2((model == 0u ? 7.2288187f : 4.9068906f) + u * (model == 0u ? 6.3219281f : 8.6438562f));
  const float k = 1.41421356f * fexp2(-res * 0.28814f);
  const uint32_t bits = sid::kModeBits[mode];
  const float lp = static_cast<float>(bits & 1u), bp = static_cast<float>((bits >> 1) & 1u), hp = static_cast<float>((bits >> 2) & 1u);
  const float lo = 20.0f, hi = 20000.0f, db_lo = -48.0f, db_hi = 24.0f;
  const int32_t focus = o3p_focus(c);
  const bool off = mode == 0u;
  // the header: the mode on the left (dim when the filter is off), the resonance on the right
  api->text(c, 4, 0, sid_labels_mode[mode], O3M_FACE_LABEL, off ? O3M_COLOR_TEXT_DIM : O3M_COLOR_TEXT);
  o3p_frame f;
  if (!o3p_freq_plot(c, &f, o3p_face_h(c, O3M_FACE_LABEL) + 4)) {
    return;
  }
  o3p_freq_grid(c, &f, lo, hi, db_lo, db_hi);
  if (off) {  // bypass: the flat 0 dB pass in the dim colour, no fill, no cutoff to mark
    const int32_t y0 = o3p_db_y(&f, db_lo, db_hi, 0.0f);
    api->rect(c, f.x0, y0 - 1, f.x1 - f.x0 + 1, 3, O3M_COLOR_TEXT_DIM);
    o3p_freq_axis(c, &f, lo, hi, 0);
    api->text(c, (f.x0 + f.x1 - api->text_width(c, "FILTER OFF: BYPASS", O3M_FACE_LABEL)) / 2, y0 + 8, "FILTER OFF: BYPASS", O3M_FACE_LABEL, O3M_COLOR_TEXT_DIM);
    return;
  }
  float fx[kFilterPoints];
  float db[kFilterPoints];
  // The frequencies span the plot's whole range for every cutoff, crowded round the cutoff (a resonant peak is a few percent wide): response_grid puts lo, hi and fc on the grid.
  response_grid(fx, kFilterPoints, fc, lo, hi);
  float peak = -48.0f;
  for (uint32_t i = 0; i < kFilterPoints; ++i) {
    const float w = fx[i] / fc;
    const float w2 = w * w;
    const float re = lp - hp * w2, im = bp * k * w;
    const float den = (1.0f - w2) * (1.0f - w2) + k * k * w2;
    const float m2 = (re * re + im * im) / den;
    db[i] = clampf(3.0103f * flog2(m2 > 1e-12f ? m2 : 1e-12f), db_lo, db_hi);
    peak = db[i] > peak ? db[i] : peak;
  }
  o3p_curve(c, &f, O3M_AXIS_LOG_FREQ, O3M_AXIS_DB, lo, hi, db_lo, db_hi, fx, db, kFilterPoints, O3M_COLOR_INSTR, 1);
  o3p_freq_axis(c, &f, lo, hi, 1);
  // the thick line over the fill, then the cutoff (a marked point with its value) and, when the cursor is on the resonance or the peak is clear of the pass, the peak's height
  char txt[16];
  txt[o3p_hz_text(txt, fc)] = '\0';
  const int32_t cx = o3p_hz_x(&f, lo, hi, fc), cy = o3p_db_y(&f, db_lo, db_hi, db[kFilterPoints / 2u]);
  o3p_marker(c, &f, cx, cy, O3M_COLOR_INSTR, focus == static_cast<int32_t>(SID_PARAM_CUTOFF), txt, peak < 6.0f || bp + hp + lp == 0.0f ? 1 : 0);
  const bool res_hot = focus == static_cast<int32_t>(SID_PARAM_RESONANCE);
  if (peak >= 3.0f || res_hot) {
    char rt[12];
    uint32_t n = o3p_strcpy(rt, "Q +");
    n += o3p_utoa(rt + n, static_cast<uint32_t>(peak > 0.0f ? peak + 0.5f : 0.0f));
    n += o3p_strcpy(rt + n, " DB");
    rt[n] = '\0';
    api->text(c, f.x1 - api->text_width(c, rt, O3M_FACE_MICRO) - 4, f.y0 + 2, rt, O3M_FACE_MICRO, res_hot ? O3M_COLOR_TEXT : O3M_COLOR_TEXT_DIM);
  }
}

void view_draw(void*, uint32_t view, o3m_canvas* c) {
  if (c == nullptr || c->draw == nullptr || c->params == nullptr || c->param_count < SID_PARAM_COUNT) {
    return;
  }
  if (view == SID_VIEW_WAVE) {
    draw_wave(c, c->params);
  } else if (view == SID_VIEW_ENVELOPE) {
    draw_envelope(c, c->params);
  } else if (view == SID_VIEW_FILTER) {
    draw_filter(c, c->params);
  }
}

const o3m_ui kUi = {O3M_UI_SIZE(SID_ABI_MINOR), nullptr, nullptr, view_draw, nullptr, nullptr};

}  // namespace

extern "C" O3M_EXPORT const o3m_module o3m_entry __attribute__((section(".o3m_entry"))) = {
    SID_ENTRY_HEAD, sizeof(Voice), SID_ENTRY_PARAMS, init, render, set_param, note_on, note_off, shutdown, SID_ENTRY_VIEWS(&kUi), SID_ENTRY_TAIL(pitch), SID_ENTRY_FX,
};
