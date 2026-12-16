// SPDX-License-Identifier: MIT
//
// The TB-303 as a Community OS module (OS-012a, ADR 0002): the descriptor and the glue around tb303_dsp.h (the voice). Open303 (c) 2009 Robin
// Schmidt, MIT: LICENSE-Open303.txt. One mono voice an instance; the host runs it as an instrument on a track.
#include <o3module.h>
#include <o3m_plot.h>

#include "tb303_dsp.h"
#include "tb303_gen.h"

namespace {

using tb303::Voice;

static_assert(sizeof(Voice) <= 1024, "an instance of the voice is under a kilobyte");

// The parameters (names, ranges, units, curves, flags), the views and the descriptor's fixed fields are the manifest's: module.json, turned into tb303_gen.h by
// tools/o3m_gen.py (the `o3m_gen` ctest finds a stale copy). The DSP's own ids (tb303::Param) must be the manifest's order: held here at compile time.
constexpr bool same_id(unsigned a, unsigned b) { return a == b; }
static_assert(same_id(TB303_PARAM_COUNT, tb303::kParamCount), "module.json has the parameters of tb303_dsp.h");
static_assert(same_id(TB303_PARAM_WAVEFORM, tb303::kWaveform) && same_id(TB303_PARAM_CUTOFF, tb303::kCutoff) && same_id(TB303_PARAM_RESONANCE, tb303::kResonance) &&
                  same_id(TB303_PARAM_ENV_MOD, tb303::kEnvMod) && same_id(TB303_PARAM_DECAY, tb303::kDecay) && same_id(TB303_PARAM_ACCENT, tb303::kAccent) &&
                  same_id(TB303_PARAM_SLIDE, tb303::kSlide) && same_id(TB303_PARAM_VOLUME, tb303::kVolume) && same_id(TB303_PARAM_LEGATO_SLIDE, tb303::kLegato) &&
                  same_id(TB303_PARAM_TUNE, tb303::kTune) && same_id(TB303_PARAM_TRANSPOSE, tb303::kTranspose) && same_id(TB303_PARAM_ACC_THRESH, tb303::kAccThresh) &&
                  same_id(TB303_PARAM_FILTER_TRACK, tb303::kFilterTrack) && same_id(TB303_PARAM_ACC_DECAY, tb303::kAccDecay),
              "the parameter ids of module.json are the DSP's");
static_assert(sizeof(Voice) <= TB303_STATE_BYTES, "module.json says how much state the instance block has");

int init(void* raw, const o3m_host* host) {
  if (host->size < sizeof(o3m_host)) {
    return 1;
  }
  tb303::Services sv = {host->exp2_f, host->log2_f, host->sin_f, host->cos_f};
  tb303::voice_init(*static_cast<Voice*>(raw), sv, host->sample_rate);
  return 0;
}

void set_param(void* raw, uint32_t id, float value) { tb303::voice_set_param(*static_cast<Voice*>(raw), id, value); }

void note_on(void* raw, uint32_t note, uint32_t velocity, uint32_t flags) {
  tb303::voice_note_on(*static_cast<Voice*>(raw), note, velocity, (flags & O3M_NOTE_LEGATO) != 0u, (flags & O3M_NOTE_RAMP) != 0u);
}

// ABI 1.8: the Slide and Glide FX of a pattern (module.json "pitch"): the host ramps, the frequency follows.
void pitch(void* raw, float semitones, float per_frame) { tb303::voice_pitch(*static_cast<Voice*>(raw), semitones, per_frame); }

void note_off(void* raw, uint32_t note) {
  (void)note;
  tb303::voice_note_off(*static_cast<Voice*>(raw));
}

void shutdown(void*) {}

O3M_HOT uint32_t render(void* raw, const float* in, float* __restrict out, uint32_t frames) {
  (void)in;
  return tb303::voice_render(*static_cast<Voice*>(raw), out, frames);
}

// ---- the views (ABI 1.1, OS-012b): the filter's response and the cutoff's envelope, drawn from the parameter values the page hands over (canvas->params) with the OS's
// draw API (canvas->draw); nothing here reads the voice. They are illustrations of the voice's own mapping (tb303_dsp.h env_mod_mapping: the same constants and
// the same octaves-above-the-cutoff law), with a 4-pole ladder's response for the shape: the real filter adds its soft clip, its feedback high-pass and the fit
// of the TB_303's cutoff, which a plot of a linear ladder does not claim to show. Float only, no libm: the two logarithms and the power are short polynomials
// (an error of 1e-4 is a tenth of a pixel here).
constexpr uint32_t kViewPoints = 40;  // the two views share the page's 700 display-list words: FILTER 2 curves of (2 x 40 + 16) and the plot's grid, axis and marks, ENV one curve and the same

float flog2(float x) {  // x > 0: log2 by the exponent and a polynomial of the mantissa
  const uint32_t b = __builtin_bit_cast(uint32_t, x);
  const float e = static_cast<float>(static_cast<int32_t>((b >> 23) & 255u) - 127);
  const float m = __builtin_bit_cast(float, (b & 0x007FFFFFu) | 0x3F800000u);
  // the polynomial is ln(m) on [1, 2) (an error under 1e-4); the exponent and the factor make it log2
  return e + 1.442695f * (-1.7417939f + (2.8212026f + (-1.4699568f + (0.44717955f - 0.056570851f * m) * m) * m) * m);
}

float fexp2(float x) {
  x = x < -60.0f ? -60.0f : (x > 60.0f ? 60.0f : x);
  float whole = static_cast<float>(static_cast<int32_t>(x));
  whole = whole > x ? whole - 1.0f : whole;  // the floor
  const float f = x - whole;
  const float p = 1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * (0.0096181f + f * 0.0013333f))));
  return p * __builtin_bit_cast(float, static_cast<uint32_t>(static_cast<int32_t>(whole) + 127) << 23);
}

float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }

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

// The cutoff of the note's start and the law of its fall: Open303's measured mapping.
struct Sweep {
  float scaler;  // octaves of cutoff for the envelope's full range
  float offset;
};

Sweep sweep_of(float cutoff, float env_mod_percent) {
  const float c0 = 314.0f, c1 = 2394.0f;
  const float e = env_mod_percent * 0.01f;
  const float c = flog2(cutoff / c0) / flog2(c1 / c0);
  const float lo = 3.773996f * e + 0.736966f, hi = 4.194549f * e + 0.864345f;
  return {(1.0f - c) * lo + c * hi, 0.048293f * c + 0.294391f};
}

float peak_cutoff(float cutoff, const Sweep& s) { return clampf(cutoff * fexp2(s.scaler * (1.0f - s.offset)), 200.0f, 11000.0f); }

// Magnitude in dB of 1 / ((1 + jx)^4 + k), x = f / fc: four equal poles and the feedback k (4 is the edge of self-oscillation).
float ladder_db(float f, float fc, float k) {
  const float x = f / fc;
  const float x2 = x * x;
  const float re = 1.0f - 6.0f * x2 + x2 * x2 + k;
  const float im = 4.0f * x * (1.0f - x2);
  return -3.0103f * flog2(re * re + im * im);
}

// Both views are plots in the family's language (o3m_plot.h): a grid, the curve with its soft fill, and the parameters the cursor edits as marked points.
// FILTER: the 24 dB ladder's magnitude at the cutoff the knob says (the base, with a dot on its cutoff) and at the cutoff the envelope opens it to (the peak, a second dot), 20 Hz .. 16 kHz, -48 .. +24 dB; the
// resonance is a label ("Q 70%"). ENV: the cutoff against the time after a note (the envelope's decay), log Hz up, with the start (what ENV MOD sets), the decay's time on the curve (what DECAY sets) and the base
// cutoff the curve falls to (what CUTOFF sets). The parameter under the cursor has the white-filled larger point.
void draw_filter(o3m_canvas* c, const float* p) {
  const o3m_draw_api* api = c->draw;
  const float cutoff = clampf(p[tb303::kCutoff], 314.0f, 2394.0f);
  const float res = clampf(p[tb303::kResonance], 0.0f, 100.0f) * 0.01f;
  const float env_mod = clampf(p[tb303::kEnvMod], 0.0f, 100.0f);
  const Sweep sw = sweep_of(cutoff, env_mod);
  const int32_t focus = o3p_focus(c);
  const float k = 3.9f * (1.0f - fexp2(-3.0f * res * 1.442695f)) / (1.0f - 0.049787f);
  const float peak = peak_cutoff(cutoff, sw);
  const float lo = 20.0f, hi = 16000.0f, db_lo = -48.0f, db_hi = 24.0f;
  o3p_frame f;
  if (!o3p_freq_plot(c, &f, 4)) {
    return;
  }
  o3p_freq_grid(c, &f, lo, hi, db_lo, db_hi);
  // The frequencies span the plot's whole range for every cutoff, crowded round each curve's own cutoff (a resonant peak is a few percent wide, and a uniform grid of 40
  // points over ten octaves steps over it): response_grid puts lo, hi and the cutoff itself on the grid.
  float fx0[kViewPoints], fx1[kViewPoints], y0[kViewPoints], y1[kViewPoints];
  response_grid(fx0, kViewPoints, cutoff, lo, hi);
  response_grid(fx1, kViewPoints, peak, lo, hi);
  uint32_t top = 0;
  for (uint32_t i = 0; i < kViewPoints; ++i) {
    y0[i] = clampf(ladder_db(fx0[i], cutoff, k), db_lo, db_hi);
    y1[i] = clampf(ladder_db(fx1[i], peak, k), db_lo, db_hi);
    top = y0[i] > y0[top] ? i : top;
  }
  o3p_curve(c, &f, O3M_AXIS_LOG_FREQ, O3M_AXIS_DB, lo, hi, db_lo, db_hi, fx1, y1, kViewPoints, O3M_COLOR_FX, 0);  // the peak: a line over the base's fill
  o3p_curve(c, &f, O3M_AXIS_LOG_FREQ, O3M_AXIS_DB, lo, hi, db_lo, db_hi, fx0, y0, kViewPoints, O3M_COLOR_INSTR, 1);
  o3p_freq_axis(c, &f, lo, hi, 1);
  const int32_t xb = o3p_hz_x(&f, lo, hi, cutoff), xp = o3p_hz_x(&f, lo, hi, peak);
  char tb[16], tp[16];
  tb[o3p_hz_text(tb, cutoff)] = '\0';
  tp[o3p_hz_text(tp, peak)] = '\0';
  const bool near = xp - xb < 56 && xb - xp < 56;
  o3p_marker(c, &f, xb, o3p_db_y(&f, db_lo, db_hi, y0[kViewPoints / 2u]), O3M_COLOR_INSTR, focus == static_cast<int32_t>(tb303::kCutoff), tb, near ? 0 : 1);
  if (xp - xb > 2 || xb - xp > 2) {  // within 2 px the two dots would be one: the base's alone
    o3p_marker(c, &f, xp, o3p_db_y(&f, db_lo, db_hi, y1[kViewPoints / 2u]), O3M_COLOR_FX, focus == static_cast<int32_t>(tb303::kEnvMod), tp, 1);
  }
  // the resonance: its label in the corner, and the base curve's peak as a point while the cursor is on it
  const bool res_hot = focus == static_cast<int32_t>(tb303::kResonance);
  char rt[12];
  uint32_t n = o3p_strcpy(rt, "Q ");
  n += o3p_utoa(rt + n, static_cast<uint32_t>(res * 100.0f + 0.5f));
  rt[n++] = '%';
  rt[n] = '\0';
  api->text(c, f.x1 - api->text_width(c, rt, O3M_FACE_MICRO) - 4, f.y0 + 2, rt, O3M_FACE_MICRO, res_hot ? O3M_COLOR_TEXT : O3M_COLOR_TEXT_DIM);
  if (res_hot) {
    api->rect(c, o3p_hz_x(&f, lo, hi, fx0[top]) - 4, o3p_db_y(&f, db_lo, db_hi, y0[top]) - 4, 9, 9, O3M_COLOR_TEXT);
    api->rect(c, o3p_hz_x(&f, lo, hi, fx0[top]) - 3, o3p_db_y(&f, db_lo, db_hi, y0[top]) - 3, 7, 7, O3M_COLOR_INSTR);
  }
}

void draw_cutoff_envelope(o3m_canvas* c, const float* p) {
  const o3m_draw_api* api = c->draw;
  const float cutoff = clampf(p[tb303::kCutoff], 314.0f, 2394.0f);
  const float env_mod = clampf(p[tb303::kEnvMod], 0.0f, 100.0f);
  const float decay = clampf(p[tb303::kDecay], 200.0f, 2000.0f);
  const Sweep sw = sweep_of(cutoff, env_mod);
  const int32_t focus = o3p_focus(c);
  const float span = 2.0f * decay, f_lo = 100.0f, f_hi = 12000.0f;
  o3p_frame f;
  if (!o3p_time_plot(c, &f, 6, span)) {
    return;
  }
  // the grid: the time lines, and a line each decade of the cutoff (1 kHz, 10 kHz) with its label inside at the left
  o3p_time_vgrid(c, &f, span);
  for (float hz = 1000.0f; hz < f_hi; hz *= 10.0f) {
    const int32_t y = f.y1 - static_cast<int32_t>(o3p_log2f(hz / f_lo) / o3p_log2f(f_hi / f_lo) * static_cast<float>(f.y1 - f.y0) + 0.5f);
    o3p_hline(c, f.x0, y, f.x1 - f.x0 + 1, O3M_COLOR_EMPTY);
    api->text(c, f.x0 + 2, y - o3p_face_h(c, O3M_FACE_MICRO) - 1, hz < 5000.0f ? "1K" : "10K", O3M_FACE_MICRO, O3M_COLOR_TEXT_DIM);
  }
  float y0[kViewPoints];
  for (uint32_t i = 0; i < kViewPoints; ++i) {
    const float t = span * static_cast<float>(i) / static_cast<float>(kViewPoints - 1);
    const float y = fexp2(-t / decay * 1.442695f);  // the main envelope: 1 falling by e every `decay` ms
    y0[i] = clampf(cutoff * fexp2(sw.scaler * (y - sw.offset)), 200.0f, 11000.0f);
  }
  o3p_curve(c, &f, O3M_AXIS_LINEAR, O3M_AXIS_LOG_FREQ, 0.0f, span, f_lo, f_hi, nullptr, y0, kViewPoints, O3M_COLOR_INSTR, 1);
  o3p_time_axis(c, &f, span, -1.0f, 0, 1);
  const auto y_of = [&](float hz) { return f.y1 - static_cast<int32_t>(o3p_log2f(hz / f_lo) / o3p_log2f(f_hi / f_lo) * static_cast<float>(f.y1 - f.y0) + 0.5f); };
  // the base cutoff the curve falls to: a reference line to the right edge, labelled; the start (ENV MOD); the decay's own time on the curve (DECAY)
  const int32_t yb = y_of(cutoff);
  o3p_hline(c, f.x0, yb, f.x1 - f.x0 + 1, focus == static_cast<int32_t>(tb303::kCutoff) ? O3M_COLOR_TEXT : O3M_COLOR_TEXT_DIM);
  char tb[16];
  tb[o3p_hz_text(tb, cutoff)] = '\0';
  api->text(c, f.x1 - api->text_width(c, tb, O3M_FACE_MICRO) - 2, yb + 3, tb, O3M_FACE_MICRO, focus == static_cast<int32_t>(tb303::kCutoff) ? O3M_COLOR_TEXT : O3M_COLOR_TEXT_DIM);
  char tp[16];
  tp[o3p_hz_text(tp, y0[0])] = '\0';
  const int32_t xd = f.x0 + (f.x1 - f.x0) / 2;  // t = decay is the middle of the 2 x decay window
  const float yd = clampf(cutoff * fexp2(sw.scaler * (0.36787944f - sw.offset)), 200.0f, 11000.0f);  // the envelope's 1/e point: t = decay
  o3p_marker(c, &f, xd, y_of(yd), O3M_COLOR_FX, focus == static_cast<int32_t>(tb303::kDecay), "DECAY", 1);
  o3p_marker(c, &f, f.x0, y_of(y0[0]), O3M_COLOR_INSTR, focus == static_cast<int32_t>(tb303::kEnvMod), tp, 0);
}

void view_draw(void*, uint32_t view, o3m_canvas* c) {
  if (c == nullptr || c->draw == nullptr || c->params == nullptr || c->param_count < tb303::kLegato + 1u) {  // (the nine the views were written for; ids 9.. are the voice's, OS-SNDMOD S3)
    return;
  }
  if (view == 0u) {
    draw_filter(c, c->params);
  } else {
    draw_cutoff_envelope(c, c->params);
  }
}

const o3m_ui kUi = {O3M_UI_SIZE(TB303_ABI_MINOR), nullptr, nullptr, view_draw, nullptr, nullptr};

}  // namespace

extern "C" O3M_EXPORT const o3m_module o3m_entry __attribute__((section(".o3m_entry"))) = {
    TB303_ENTRY_HEAD, sizeof(Voice), TB303_ENTRY_PARAMS, init, render, set_param, note_on, note_off, shutdown, TB303_ENTRY_VIEWS(&kUi), TB303_ENTRY_TAIL(pitch), TB303_ENTRY_FX,
};
