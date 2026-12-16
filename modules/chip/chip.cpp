// SPDX-License-Identifier: MIT
//
// The Chip module (OS-012c): the descriptor and the glue around chip_dsp.h (the voice), and the two views. Written from scratch against the SDK (module/sdk/o3module.h), except waves 4..11,
// a port of tracker-ce's CHIP engine (chip_ce.h; its MIT notice is LICENSE-tracker-ce.txt); the
// descriptor, the parameter table and the view ids come from module.json through chip_gen.h (tools/o3m_gen.py). One mono voice an instance.
#include <o3module.h>
#include <o3m_plot.h>

#include "chip_dsp.h"
#include "chip_gen.h"

namespace {

using chip::Voice;

static_assert(sizeof(Voice) <= CHIP_STATE_BYTES, "module.json: state_bytes is too small for the voice");

int init(void* raw, const o3m_host* host) {
  if (host->size < sizeof(o3m_host)) {
    return 1;
  }
  chip::voice_init(*static_cast<Voice*>(raw), host);
  return 0;
}

void set_param(void* raw, uint32_t id, float value) { chip::voice_set_param(*static_cast<Voice*>(raw), id, value); }

void note_on(void* raw, uint32_t note, uint32_t velocity, uint32_t flags) {
  // A live legato key retriggers like any other: the voice is a chip's, not a slide synth's. A note the HOST ramps over the one that sounds (a Glide or Slide of the pattern, OS-MODPITCH) keeps
  // the envelope and only moves the pitch.
  const uint32_t ramp = O3M_NOTE_LEGATO | O3M_NOTE_RAMP;
  chip::voice_note_on(*static_cast<Voice*>(raw), note, velocity, (flags & ramp) == ramp);
}

// ABI 1.8: the Slide and Glide FX of a pattern (module.json "pitch").
void pitch(void* raw, float semitones, float per_frame) { chip::voice_pitch(*static_cast<Voice*>(raw), semitones, per_frame); }

void note_off(void* raw, uint32_t note) {
  (void)note;  // one voice: any note-off releases it
  chip::voice_note_off(*static_cast<Voice*>(raw));
}

void shutdown(void*) {}

O3M_HOT uint32_t render(void* raw, const float* in, float* out, uint32_t frames) {
  (void)in;
  return chip::voice_render(*static_cast<Voice*>(raw), out, frames);
}

// ---- the views (ABI 1.1), drawn from the parameter values the page hands over (canvas->params), never from the voice --------------------------------------------------
// WAVE: two periods of the pulse (with its duty), the triangle, or 48 steps of the LFSR noise, and its name; for waves 4..11 (OS-CECHIP C7) 96 samples of the wave's own kernel (policy Fast, the
// module's) at the Shape, Sub Osc and PWM Depth of the page, the PWM at its centre. ENVELOPE: the level against the time for the note held a while and released (in 4-bit steps when Vol Steps
// is on) and, when Env Amt is not 0, which way the filter's cutoff follows it. Budget: the wave is one polyline (at most 97 points) and two texts; the envelope is one curve with axes
// (64 points) and a text. All views of a page share 700 estimated display-list words (module/view.h): this module's two cost at most 500 together (chip_test.cpp checks every wave).

using chip::detail::clampf;

constexpr uint32_t kEnvPoints = 64;
constexpr uint32_t kNoiseSteps = 48;

const char* wave_label(uint32_t wave, uint32_t duty) {
  static const char* const kPulse[4] = {"PULSE 12.5%", "PULSE 25%", "PULSE 50%", "PULSE 75%"};
  static const char* const kNew[8] = {"2A03 PULSE", "SID SAW/TRI", "NOISE/LFSR", "FM BELL", "SUPER SQR", "ZAP/LASER", "ARP CHORD", "CHIP DRUM"};
  switch (wave) {
    case chip::kPulse: return kPulse[duty & 3u];
    case chip::kTriangle: return "TRIANGLE";
    case chip::kNoiseLong: return "NOISE LONG";
    case chip::kNoiseShort: return "NOISE SHORT";
    default: return kNew[(wave - 4u) & 7u];
  }
}

constexpr uint32_t kTracePoints = 96;  // two periods of the main phase, so that the sub oscillator (an octave down) shows one

// 2^(semitones / 12) for a sketch (a degree-4 polynomial on the fraction, scaled by the octave): the views have no host maths. Good to 0.2 %.
float semis_ratio(float semis) {
  const float x = semis * (1.0f / 12.0f);
  int32_t n = static_cast<int32_t>(x);
  if (static_cast<float>(n) > x) {
    --n;
  }
  const float f = x - static_cast<float>(n);
  float m = 1.0f + f * (0.693147f + f * (0.240227f + f * (0.055504f + f * 0.009618f)));
  for (; n > 0; --n) {
    m *= 2.0f;
  }
  for (; n < 0; ++n) {
    m *= 0.5f;
  }
  return m;
}

// The output of the new waves' kernels (chip_ce.h, policy Fast: the module's own code), kTracePoints samples from phase 0 at the page's Shape, Sub Osc and PWM Depth, scaled to -1..1, with the
// post chain's sub oscillator mixed in as the voice does (its phase steps with the main one's, an octave down). ZAP/LASER shows its pitch drop over the trace, ARP CHORD its four chord steps (the
// page's Chord, Major when Off), CHIP DRUM a hit with its time stretched 30 times, so that the pitch fall shows in 96 samples.
// Built -Os: the kernels are inlined here a second time (the engine's own loops hold the first); at -O2 that copy was 1 KB bigger, and a view is not a hot path.
__attribute__((optimize("Os"))) void kernel_trace(uint32_t wave, const float* p, float* y) {
  using namespace chip::ce;
  const float shape = clampf(p[CHIP_PARAM_SHAPE], 0.0f, 100.0f) * 0.01f;
  const float sub = clampf(p[CHIP_PARAM_SUB_OSC], 0.0f, 100.0f) * 0.01f;
  const float depth = clampf(p[CHIP_PARAM_PWM_DEPTH], 0.0f, 100.0f) * 0.01f;
  const float duty = clampf(0.125f + 0.75f * shape, 0.06f, 0.94f);  // the PWM's centre (lfo = 0)
  const uint32_t chord = wave == kArpChord ? static_cast<uint32_t>(clampf(p[CHIP_PARAM_CHORD], 0.0f, 7.0f) + 0.5f) : 0u;
  const int8_t* steps = kChords[chord != 0u ? chord : kChordMajor];
  const float dt0 = wave == kZap ? 1.0f / 12.0f : (wave == kDrum ? 1.0f / 24.0f : (wave == kArpChord ? 1.0f / 32.0f : 1.0f / 48.0f));
  chip::Osc o{};
  o.lfsr = kLfsrSeed;
  o.drum_d = 1.0f;
  const float xd = 30.0f / (kDrumTau * 44100.0f);
  o.drum_k = 1.0f - xd + 0.5f * xd * xd;  // exp(-30 / tau): the decay of one stretched step
  for (uint32_t k = 0; k < chip::kNoisePreroll && wave == kNoise; ++k) {
    o.lfsr = chip::lfsr_step(o.lfsr, shape >= 0.5f);
  }
  const float ratio = fm_ratio(shape), index_k = 0.4f + 3.5f * (0.35f + 0.65f * depth);
  const float spread = 0.002f + 0.018f * shape;
  float phase = 0.0f, sph = 0.0f;
  for (uint32_t i = 0; i < kTracePoints; ++i) {
    float dt = dt0;
    if (wave == kZap) {
      dt *= semis_ratio(zap_semitones(shape, i, static_cast<float>(kTracePoints)));
    } else if (wave == kArpChord) {
      dt *= semis_ratio(static_cast<float>(steps[(i * 4u) / kTracePoints]));
    }
    const float inv = 1.0f / dt;
    float x;
    switch (wave) {
      case kSid: x = sid<Fast>(phase, sph, dt, inv, duty); break;
      case kNoise: x = noise(o, dt, 2.0f + 14.0f * (1.0f - depth), shape >= 0.5f); break;
      case kFmBell: x = fm_bell<Fast>(o, phase, dt, ratio, index_k, 1.0f, 0.0f); break;
      case kSuperSquare: {
        const float dt2 = dt * (1.0f + spread), dt3 = dt * (1.0f - spread);
        x = super_square<Fast>(o, phase, dt, inv, dt2, 1.0f / dt2, dt3, 1.0f / dt3, duty);
        break;
      }
      case kDrum: x = drum<Fast>(o, advance_phase(phase, dt), i * 30u, dt, 1.0f, shape, 0.0f); break;
      default: x = pulse<Fast>(phase, dt, inv, duty); break;  // 2A03 PULSE, ZAP/LASER, ARP CHORD
    }
    sub_advance(sph, dt);
    if (sub > 0.001f) {
      x = sub_mix<Fast>(x, sph, sub);
    }
    y[i] = clampf(x, -1.0f, 1.0f);
  }
}

void draw_wave(o3m_canvas* c, const float* p) {
  const o3m_draw_api* api = c->draw;
  const uint32_t wave = static_cast<uint32_t>(clampf(p[CHIP_PARAM_WAVE], 0.0f, 11.0f) + 0.5f);
  const uint32_t duty = static_cast<uint32_t>(clampf(p[CHIP_PARAM_DUTY], 0.0f, 3.0f) + 0.5f);
  const bool duty_edit = wave == chip::kPulse && o3p_focus(c) == static_cast<int32_t>(CHIP_PARAM_DUTY);  // the cursor is on the width: its edges are marked
  // the name on top (the pulse's own width in it), the oscillator frame under it: the trace is inset so that its first and last edges never sit on the frame
  api->text(c, 4, 0, wave_label(wave, duty), O3M_FACE_LABEL, duty_edit ? O3M_COLOR_ACCENT : O3M_COLOR_TEXT);
  o3p_frame f;
  if (!o3p_wave_frame(c, &f, o3p_face_h(c, O3M_FACE_LABEL) + 4)) {
    return;
  }
  const int32_t left = f.x0, right = f.x1, top = f.y0, bottom = f.y1;
  const int32_t mid = (top + bottom) / 2;
  int16_t xy[2u * (2u * kNoiseSteps + 1u)];
  static_assert(2u * kTracePoints <= sizeof(xy) / sizeof(xy[0]), "the sampled trace fits the point buffer");
  uint32_t n = 0;
  const auto pt = [&](int32_t x, int32_t y) {
    xy[n++] = static_cast<int16_t>(x);
    xy[n++] = static_cast<int16_t>(y);
  };
  int32_t edge[2] = {-1, -1};  // the pulse's falling edges
  if (wave >= 4u) {
    float y[kTracePoints];
    kernel_trace(wave, p, y);
    const int32_t amp = (bottom - top) / 2;
    for (uint32_t k = 0; k < kTracePoints; ++k) {
      pt(left + (right - left) * static_cast<int32_t>(k) / static_cast<int32_t>(kTracePoints - 1u), mid - static_cast<int32_t>(y[k] * static_cast<float>(amp) + (y[k] < 0.0f ? -0.5f : 0.5f)));
    }
  } else if (wave == chip::kPulse) {
    const int32_t pw = (right - left) / 2;  // two periods
    const int32_t dw = static_cast<int32_t>(static_cast<float>(pw) * (duty == 3u ? 0.75f : 0.125f * static_cast<float>(1u << duty)));
    for (int32_t k = 0; k < 2; ++k) {  // the high part of each period is tinted: the duty is an area as well as an edge
      api->rect(c, left + k * pw + 1, top + 1, dw - 1, mid - top - 1, O3M_COLOR_EMPTY);
    }
    pt(left, bottom);
    for (int32_t k = 0; k < 2; ++k) {
      const int32_t x0 = left + k * pw;
      pt(x0, top);
      pt(x0 + dw, top);
      pt(x0 + dw, bottom);
      edge[k] = x0 + dw;
      if (k == 0) {
        pt(x0 + pw, bottom);
      }
    }
    pt(right, bottom);
  } else if (wave == chip::kTriangle) {
    const int32_t pw = (right - left) / 2;
    pt(left, top);  // the voice's triangle is 4 |phase - 0.5| - 1: the peak at phase 0, the trough at a half
    pt(left + pw / 2, bottom);
    pt(left + pw, top);
    pt(left + pw + pw / 2, bottom);
    pt(right, top);
  } else {  // the LFSR's steps after a pre-roll (the seed starts with a flat run), each held for one cell
    uint32_t r = 1;
    for (uint32_t k = 0; k < chip::kNoisePreroll; ++k) {
      r = chip::lfsr_step(r, wave == chip::kNoiseShort);
    }
    const int32_t span = right - left;
    for (uint32_t k = 0; k < kNoiseSteps; ++k) {
      r = chip::lfsr_step(r, wave == chip::kNoiseShort);
      const int32_t y = (r & 1u) != 0u ? bottom : top;
      pt(left + span * static_cast<int32_t>(k) / static_cast<int32_t>(kNoiseSteps), y);
      pt(left + span * static_cast<int32_t>(k + 1u) / static_cast<int32_t>(kNoiseSteps), y);
    }
  }
  api->polyline(c, xy, n / 2u, O3M_COLOR_INSTR);
  if (duty_edit) {  // the width under the cursor: both falling edges thick in the accent colour
    for (int32_t k = 0; k < 2; ++k) {
      api->rect(c, edge[k] - 1, top, 3, bottom - top + 1, O3M_COLOR_ACCENT);
    }
  }
}

// The envelope the voice runs (linear segments: the attack up to 1, the decay down to the sustain, the sustain held, the release down to 0), drawn in the family's language (o3m_plot.h): a frame
// with a time axis in ms, the key-up line, the curve thick, the points A (end of the attack), D (end of the decay), S (key-up), R (end of the release) and the segment the cursor edits in the text
// colour. Without Vol Steps the curve is its five exact corners; with it the 4-bit staircase is sampled (64 points, the corners among them).
void draw_envelope(o3m_canvas* c, const float* p) {
  const float a = clampf(p[CHIP_PARAM_ATTACK], 0.0f, 500.0f);
  const float d = clampf(p[CHIP_PARAM_DECAY], 0.0f, 2000.0f);
  const float sus = clampf(p[CHIP_PARAM_SUSTAIN], 0.0f, 100.0f) * 0.01f;
  const float r = clampf(p[CHIP_PARAM_RELEASE], 0.0f, 2000.0f);
  const bool steps = p[CHIP_PARAM_VOL_STEPS] >= 0.5f;
  // the attack and release the voice really has (it never goes below 1 ms), the sustain held for a quarter of the rest, at least 50 ms
  const float am = a > chip::kMinRampMs ? a : chip::kMinRampMs;
  const float rm = r > chip::kMinRampMs ? r : chip::kMinRampMs;
  float hold = 0.25f * (am + d + rm);
  hold = hold < 50.0f ? 50.0f : (hold > 600.0f ? 600.0f : hold);
  const float t_off = am + d + hold;  // the note ends here (ms)
  const float total = t_off + rm;
  const int32_t focus = o3p_focus(c);
  const int32_t lh = o3p_face_h(c, O3M_FACE_LABEL);
  // the filter's cutoff follows the envelope by Env Amt (cutoff x 2^(4 amt level)): up with it above 0, down below; nothing while it is 0
  const float amt = p[CHIP_PARAM_ENV_AMT];
  int32_t label_end = 4;
  if (amt != 0.0f && c->width >= 160) {
    const char* word = amt > 0.0f ? "FILTER OPENS" : "FILTER CLOSES";
    c->draw->text(c, 4, 0, word, O3M_FACE_LABEL, O3M_COLOR_FX);
    label_end = 4 + c->draw->text_width(c, word, O3M_FACE_LABEL);
  }
  o3p_frame f;
  if (!o3p_time_plot(c, &f, lh + 6, total)) {
    return;
  }
  o3p_time_grid(c, &f, total);
  float t[kEnvPoints], y[kEnvPoints];
  uint32_t n = 0;
  if (steps) {  // 64 sample times: 61 uniform over 0..total plus the three corners, ascending
    constexpr uint32_t kBreaks = 3;
    for (uint32_t i = 0; i < kEnvPoints - kBreaks; ++i) {
      t[i] = total * static_cast<float>(i) / static_cast<float>(kEnvPoints - kBreaks - 1u);
    }
    t[kEnvPoints - 3u] = am;
    t[kEnvPoints - 2u] = am + d;
    t[kEnvPoints - 1u] = t_off;
    for (uint32_t i = 1; i < kEnvPoints; ++i) {  // insertion sort, ascending (control rate)
      const float v = t[i];
      uint32_t j = i;
      while (j > 0u && t[j - 1u] > v) {
        t[j] = t[j - 1u];
        --j;
      }
      t[j] = v;
    }
    t[0] = 0.0f;
    t[kEnvPoints - 1u] = total;
    n = kEnvPoints;
    for (uint32_t i = 0; i < n; ++i) {
      const float ms = t[i];
      float level;
      if (ms <= am) {  // <=: a sample exactly at the attack's end is the peak (with decay 0 the two corners coincide and < would drop it to the sustain)
        level = ms / am;
      } else if (ms < am + d) {
        level = 1.0f - (1.0f - sus) * (ms - am) / d;  // (d > 0 here)
      } else if (ms < t_off) {
        level = sus;
      } else {
        level = sus * (1.0f - (ms - t_off) / rm);
      }
      y[i] = static_cast<float>(static_cast<int32_t>(level * 15.0f + 0.5f)) * (1.0f / 15.0f);
    }
  } else {  // the five corners
    t[0] = 0.0f, y[0] = 0.0f;
    t[1] = am, y[1] = 1.0f;
    t[2] = am + d, y[2] = sus;
    t[3] = t_off, y[3] = sus;
    t[4] = total, y[4] = 0.0f;
    n = 5;
  }
  const int32_t hot = focus == static_cast<int32_t>(CHIP_PARAM_ATTACK) ? 0 : (focus == static_cast<int32_t>(CHIP_PARAM_DECAY) ? 1 : (focus == static_cast<int32_t>(CHIP_PARAM_SUSTAIN) ? 2 : (focus == static_cast<int32_t>(CHIP_PARAM_RELEASE) ? 3 : -1)));
  o3p_fill(c, &f, total, t, y, n, O3M_COLOR_VOL);
  o3p_time_axis(c, &f, total, t_off, label_end + 8, 1);
  const int thick = n <= 8u ? 1 : 0;  // (the 64-point staircase is drawn thin: fill 64 + line 64 + the highlight's at most 64 stay inside the view's 256 points)
  o3p_series(c, &f, total, t, y, n, O3M_COLOR_VOL, thick, 0.0f, 0.0f);
  const float lo[4] = {0.0f, am, am + d, t_off}, hi[4] = {am, am + d, t_off, total};
  if (hot >= 0 && hi[hot] > lo[hot]) {  // the segment the cursor edits, over the curve in the text colour (none when it has no length)
    o3p_series(c, &f, total, t, y, n, O3M_COLOR_TEXT, thick, lo[hot], hi[hot]);
  }
  const float pt_t[4] = {am, am + d, t_off, total}, pt_v[4] = {1.0f, sus, sus, 0.0f};
  static const char* const kPhase[4] = {"A", "D", "S", "R"};
  for (uint32_t k = 0; k < 4u; ++k) {
    if (k == 1u && d < 0.02f * total) {
      continue;  // no decay: D falls on A
    }
    o3p_phase_mark(c, &f, total, pt_t[k], pt_v[k], O3M_COLOR_VOL, kPhase[k], hot == static_cast<int32_t>(k), k == 0u ? O3P_BELOW_RIGHT : (k == 2u ? O3P_ABOVE_LEFT : O3P_ABOVE_RIGHT));
  }
}

void view_draw(void*, uint32_t view, o3m_canvas* c) {
  if (c == nullptr || c->draw == nullptr || c->params == nullptr || c->param_count < CHIP_PARAM_COUNT) {
    return;
  }
  if (view == CHIP_VIEW_WAVE) {
    draw_wave(c, c->params);
  } else if (view == CHIP_VIEW_ENVELOPE) {
    draw_envelope(c, c->params);
  }
}

const o3m_ui kUi = {O3M_UI_SIZE(CHIP_ABI_MINOR), nullptr, nullptr, view_draw, nullptr, nullptr};

}  // namespace

extern "C" O3M_EXPORT const o3m_module o3m_entry __attribute__((section(".o3m_entry"))) = {
    CHIP_ENTRY_HEAD, sizeof(Voice), CHIP_ENTRY_PARAMS, init, render, set_param, note_on, note_off, shutdown, CHIP_ENTRY_VIEWS(&kUi), CHIP_ENTRY_TAIL(pitch), CHIP_ENTRY_FX,
};
