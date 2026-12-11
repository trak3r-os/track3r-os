// SPDX-License-Identifier: MIT
//
// A track3r-os plugin of its own: not taken or rebuilt from any other source.
// Copyright (c) 2026 the track3r-os contributors
//
// Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
// documentation files (the "Software"), to deal in the Software without restriction, including without limitation
// the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and
// to permit persons to whom the Software is furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all copies or substantial portions of
// the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO
// THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF
// CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
// IN THE SOFTWARE.
//
// Pluck Forge: one plucked or struck note, or a strummed chord (GENERATOR). Fourteen Models: six strings (Nylon, Steel, Harp,
// Koto, Bass, Clav: a Karplus-Strong loop each), six mallet and bell Models (Kalimba, Marimba, Vibes, Glock, Bell, Tubular, Steel
// Drum: modal, a bank of damped resonators with the instrument's own partial ratios and decay times) and an E-Piano (an FM tine).
//
// Strings. A delay line holds one period of the excitation (a sawtooth with a little noise, low-passed by Hard, with the pick-position
// comb of Pos on it). Each round trip goes through a one-pole loss filter (Bright), a chain of first-order all-pass sections that
// stretch the upper partials (Steel, Koto, Bass, Clav) and one all-pass that makes the loop exactly one period long at the note: the
// phase delay of every part is computed at the note's own frequency, so the note is in tune to within a tenth of a cent (measured, Octave 0 to 6) whatever the
// parts do. The loop gain is set from the Decay time of the fundamental. Detune runs a second string a few cents above.
//
// Mallets and bells. Each partial is a "magic circle" resonator (exact frequency at any pitch in single precision, no libm per
// sample), struck by a half-sine pulse whose width is Hard. Pos picks which partials the strike excites, Bright tilts the partial
// levels, Body adds three or four fixed resonances (the box, the tube, the pickup), Detune adds a second set a few cents off.
//
// Cost. The whole sound is made in the first call (its level must be known before the first frame can be handed out). Per sample
// a string costs about 35 cycles, a resonator about 8, an FM voice (three polynomial sines) about 60. The worst case is a four-note
// chord with Detune: 8 strings x 88,200 x 35 = 25 M cycles, or 8 voices x 8 partials x 88,200 x 8 = 45 M cycles, or 8 FM voices
// x 88,200 x 60 = 42 M cycles (about 40 after the modulator's 100 ms: two sines a voice-sample, not three); the body is 4 resonators x
// 88,200 x 10 = 3.5 M, the click limiter one host tanhf a frame on the strings: about 0.3 to 0.6 s on the unit for the first call, inside the 2 s limit.
// Everything per sample is a polynomial or a recursion; the host libm is called a few times per voice, not per sample.
// Unit measurement owed: E-Piano + Maj7 with Detune, Bell + Maj7 with Detune.
//
// PTFX_NAME: Pluck Forge
// PTFX_AUTHOR: track3r-os
// PTFX_FLAGS: GENERATOR
// PTFX_SCRATCH: 418336

#include "tracker_plugin.h"

#pragma GCC optimize ("O2", "no-tree-loop-distribute-patterns")

#define PF_PI     3.14159265359f
#define PF_LN2    0.69314718056f
#define PF_MAXLEN 88200u
#define PF_RING   8192u         // a string delay line: the lowest note (C0 = 16.35 Hz) at 96 kHz is 5,871 frames
#define PF_MAXPW  640u          // the mallet pulse, in frames
#define PEAK_OUT  0.891f        // -1 dBFS
#define T60K      6.9077553f    // ln(1000): the amplitude factor of 60 dB

enum { M_NYLON, M_STEEL, M_HARP, M_KOTO, M_BASS, M_CLAV, M_KALIMBA, M_MARIMBA, M_VIBES, M_GLOCK, M_BELL, M_TUBULAR, M_EPIANO, M_DRUM };

const PluginParam PLUGIN_PARAMS[12] = {
    PTFX_PARAM_LIST ("Model", 0, "Nylon|Steel|Harp|Koto|Bass|Clav|Kalimba|Marimba|Vibes|Glock|Bell|Tubular|E-Piano|Steel Drum"),
    PTFX_PARAM_LIST ("Note", 0, "C|C#|D|D#|E|F|F#|G|G#|A|A#|B"),
    PTFX_PARAM_INT  ("Octave", 0.0f, 6.0f, 3.0f, 1.0f, ""),
    PTFX_PARAM_LIST ("Chord", 0, "Single|Octave|Fifth|Major|Minor|Maj7|Min7|Sus4"),
    PTFX_PARAM_INT  ("Strum", 0.0f, 100.0f, 0.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Decay", 0.0f, 100.0f, 50.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Bright", 0.0f, 100.0f, 50.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Hard", 0.0f, 100.0f, 50.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Pos", 0.0f, 100.0f, 20.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Body", 0.0f, 100.0f, 30.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Detune", 0.0f, 100.0f, 10.0f, 1.0f, "%"),
    PTFX_PARAM_LIST ("Length", 2, "0.5 s|1 s|2 s")
};

static const int8_t CHORD[8][4] = { {0, 0, 0, 0}, {0, 12, 0, 0}, {0, 7, 0, 0}, {0, 4, 7, 0}, {0, 3, 7, 0}, {0, 4, 7, 11}, {0, 3, 7, 10}, {0, 5, 7, 0} };
static const uint8_t CHORD_N[8] = {1, 2, 2, 3, 3, 4, 4, 3};
static const float LENGTHS[3] = {0.5f, 1.0f, 2.0f};

// Per Model: the decay time of the fundamental at C4 (s), the hardness shift, the strike noise (level, decay in ms), the semitones the
// Model is sounded above the written Octave (the instrument's own register), the width of the mallet pulse (x)
typedef struct { float t60, hs, tick, tickMs; int8_t semi; float pw; } Common;
static const Common COMMON[14] = {
    { 3.6f, -0.20f, 0.00f, 0.0f,  0, 1.0f},   // Nylon
    { 3.2f,  0.15f, 0.10f, 0.5f,  0, 1.0f},   // Steel
    { 3.5f,  0.00f, 0.03f, 0.7f,  0, 1.0f},   // Harp
    { 2.0f,  0.20f, 0.12f, 0.5f,  0, 1.0f},   // Koto
    { 2.6f, -0.10f, 0.03f, 1.0f,  0, 1.0f},   // Bass
    { 1.4f,  0.30f, 0.18f, 0.4f,  0, 1.0f},   // Clav
    { 2.4f,  0.00f, 0.30f, 0.6f, 12, 0.25f},  // Kalimba
    { 1.3f,  0.00f, 0.10f, 0.8f,  0, 0.8f},   // Marimba
    { 6.0f,  0.00f, 0.05f, 0.5f,  0, 0.6f},   // Vibes
    { 3.2f,  0.20f, 0.30f, 0.3f, 24, 0.2f},   // Glock
    { 8.0f,  0.00f, 0.08f, 0.7f,  0, 0.3f},   // Bell
    { 6.0f,  0.00f, 0.08f, 0.6f,  0, 0.3f},   // Tubular
    { 3.8f,  0.00f, 0.00f, 0.0f,  0, 1.0f},   // E-Piano
    { 2.4f, -0.20f, 0.04f, 1.0f, 12, 1.0f}    // Steel Drum
};

// The strings: how long the partial at fx (Hz) lasts as a fraction of the fundamental (the loss filter is made to give that), the
// stiffness all-pass (coefficient, sections), the attack ramp (ms), the noise in the excitation
typedef struct { float hr, fx, stA; uint8_t stK; float onset, nz, pre; } StrP;
static const StrP STR[6] = {
    {0.040f, 2000.0f,  0.00f, 0, 4.0f, 0.10f,  0.0f},   // Nylon
    {0.300f, 2000.0f, -0.10f, 2, 0.8f, 0.20f, 3.0f},   // Steel
    {0.120f, 2000.0f,  0.00f, 0, 2.0f, 0.12f,  0.6f},   // Harp
    {0.150f, 2000.0f, -0.18f, 3, 0.7f, 0.22f, 4.0f},   // Koto
    {0.100f, 1000.0f, -0.05f, 1, 2.0f, 0.08f,  0.0f},   // Bass
    {0.250f, 2000.0f, -0.28f, 3, 0.4f, 0.25f, 6.0f}    // Clav
};

// The modal Models, one flat table (no pointers): the ratio to the note (a negative number is a fixed frequency in Hz), the level, the
// decay time as a fraction of the Model's
typedef struct { float r, a, d; } Mode;
static const Mode MODES[38] = {
    {1.0f, 1.00f, 1.00f}, {6.27f, 0.35f, 0.07f}, {17.55f, 0.12f, 0.02f}, {-2900.0f, 0.12f, 0.012f}, {-4300.0f, 0.08f, 0.008f}, {-1250.0f, 0.15f, 0.02f},   // Kalimba
    {1.0f, 1.00f, 1.00f}, {3.9f, 0.45f, 0.07f}, {9.2f, 0.14f, 0.04f}, {15.5f, 0.05f, 0.02f},                                                           // Marimba
    {1.0f, 1.00f, 1.00f}, {4.0f, 0.30f, 0.30f}, {10.0f, 0.08f, 0.08f}, {16.5f, 0.03f, 0.03f},                                                          // Vibes
    {1.0f, 1.00f, 1.00f}, {2.76f, 0.35f, 0.30f}, {5.40f, 0.25f, 0.15f}, {8.93f, 0.15f, 0.07f}, {13.34f, 0.08f, 0.04f},                                 // Glock
    {0.5f, 0.50f, 1.00f}, {1.0f, 1.00f, 0.85f}, {1.2f, 0.65f, 0.60f}, {1.5f, 0.45f, 0.50f}, {2.0f, 0.75f, 0.40f}, {2.5f, 0.30f, 0.25f},
    {3.0f, 0.25f, 0.20f}, {4.1f, 0.12f, 0.10f},                                                                                                         // Bell
    {2.0f, 1.00f, 1.00f}, {3.0f, 0.90f, 0.80f}, {4.16f, 0.65f, 0.60f}, {5.43f, 0.45f, 0.40f}, {6.79f, 0.30f, 0.30f}, {8.21f, 0.20f, 0.20f},           // Tubular
    {1.0f, 1.00f, 1.00f}, {2.0f, 0.75f, 0.75f}, {3.02f, 0.50f, 0.50f}, {4.1f, 0.20f, 0.30f}, {5.3f, 0.10f, 0.20f}                                      // Steel Drum
};
static const uint8_t MODE_N[7] = {6, 4, 4, 5, 8, 6, 5};

// The body: four resonances a Model, each {Hz, Q, level}; a level of 0 is unused
static const float BODY[14][4][3] = {
    {{105, 6, 1.0f}, {210, 7, 0.8f}, {420, 5, 0.5f}, {1200, 4, 0.3f}},
    {{98, 5, 0.9f}, {205, 6, 0.8f}, {520, 5, 0.6f}, {2400, 3, 0.3f}},
    {{120, 5, 0.8f}, {250, 6, 0.7f}, {600, 5, 0.4f}, {0, 1, 0.0f}},
    {{160, 6, 0.8f}, {320, 6, 0.7f}, {900, 4, 0.5f}, {2000, 3, 0.3f}},
    {{60, 6, 1.0f}, {110, 7, 0.8f}, {220, 5, 0.5f}, {500, 4, 0.3f}},
    {{150, 4, 0.5f}, {450, 4, 0.6f}, {1400, 3, 0.6f}, {3200, 3, 0.5f}},
    {{250, 8, 0.9f}, {500, 8, 0.8f}, {1000, 6, 0.6f}, {0, 1, 0.0f}},
    {{90, 10, 1.0f}, {180, 10, 0.9f}, {360, 8, 0.6f}, {0, 1, 0.0f}},
    {{130, 8, 0.8f}, {260, 8, 0.7f}, {520, 6, 0.4f}, {0, 1, 0.0f}},
    {{800, 6, 0.5f}, {1600, 6, 0.5f}, {3200, 5, 0.4f}, {0, 1, 0.0f}},
    {{180, 10, 0.8f}, {400, 10, 0.6f}, {900, 8, 0.5f}, {1800, 6, 0.4f}},
    {{130, 10, 0.8f}, {300, 10, 0.6f}, {700, 8, 0.5f}, {0, 1, 0.0f}},
    {{180, 3, 0.8f}, {500, 3, 0.5f}, {2200, 2.5f, 0.5f}, {4500, 3, 0.4f}},
    {{200, 8, 0.9f}, {500, 8, 0.7f}, {1100, 6, 0.5f}, {0, 1, 0.0f}}
};

static const PtfxHostApi* g_host = 0;
static float g_fs = 44100.0f, g_dt = 1.0f / 44100.0f;
static float*   s_ring = 0;       // two delay lines of PF_RING floats: the string's, and the excitation's scratch copy
static float*   s_buf = 0;        // the sound, up to 88,200 floats: the largest buffer, last, so that an overrun is seen
static uint8_t  s_ok = 0, s_ready = 0;
static uint32_t s_len = 0, s_pos = 0, s_rng = 1;
static float    s_val[12];
static float    s_pulse[PF_MAXPW];

// the note being made (set by prepare())
static uint32_t s_N = 0, s_model = 0, s_pw = 1;
static float    s_dec = 1.0f, s_bright = 0.5f, s_hard = 0.5f, s_pp = 0.2f, s_det = 0.0f;

static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline float knob(uint32_t i) { return clampf(s_val[i] * 0.01f, 0.0f, 1.0f); }

static inline float rnd_s(void) {         // white, -1..1
    s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5;
    return (float)(int32_t)s_rng * (1.0f / 2147483648.0f);
}

// sin(2 pi x), x in turns, any sign; a fifth-degree-in-x^2 Taylor series on [-1/4, 1/4], error under 4e-6
static inline float sinp(float x) {
    x -= (float)(int32_t)x;
    if (x > 0.5f) x -= 1.0f; else if (x < -0.5f) x += 1.0f;
    if (x > 0.25f) x = 0.5f - x; else if (x < -0.25f) x = -0.5f - x;
    const float x2 = x * x;
    return x * (6.28318531f + x2 * (-41.3417022f + x2 * (81.6052493f + x2 * (-76.7058598f + x2 * 42.0586939f))));
}

// atan(x) for x >= 0, error under 1e-5 (the host table has no atan)
static float atan_p(float x) {
    float r = 0.0f;
    if (x > 1.0f) { x = 1.0f / x; r = 1.0f; }
    const float x2 = x * x;
    const float a = x * (0.9998660f + x2 * (-0.3302995f + x2 * (0.1801410f + x2 * (-0.0851330f + x2 * 0.0208351f))));
    return r != 0.0f ? 1.57079633f - a : a;
}

void plugin_init(void* scratch_mem, uint32_t scratch_size, const PtfxHostApi* host) {
    s_ok = 0; s_ready = 0; s_len = 0; s_pos = 0;
    for (uint32_t i = 0; i < 12u; i++) s_val[i] = PLUGIN_PARAMS[i].default_val;
    if (!host || !scratch_mem || scratch_size < (2u * PF_RING + PF_MAXLEN) * 4u) return;
    g_host = host;
    g_fs = host->sample_rate != 0u ? (float)host->sample_rate : 44100.0f;
    g_dt = 1.0f / g_fs;
    s_ring = (float*)scratch_mem;
    s_buf = s_ring + 2u * PF_RING;
    s_ok = 1;
}

void plugin_set_param(uint8_t index, float value) {
    if (index < 12u) s_val[index] = value;
}

// A burst of high-passed noise at the strike (a pick, a thumb, a mallet's knock, a clapper)
static void add_tick(uint32_t onset, float amp, float ms) {
    if (amp <= 0.0f || ms <= 0.0f) return;
    const float tau = ms * 0.001f * g_fs;
    const float dec = g_host->expf(-1.0f / tau);
    uint32_t L = (uint32_t)(tau * 7.0f);
    if (onset + L > s_N) L = onset < s_N ? s_N - onset : 0u;
    float e = amp * (0.4f + 1.2f * s_hard), prev = 0.0f;
    for (uint32_t k = 0; k < L; k++) {
        const float z = rnd_s();
        s_buf[onset + k] += e * (z - prev);
        prev = z; e *= dec;
    }
}

// The decay time of the fundamental: the Model's, the Decay knob (x 1/4 .. 4) and the register (low notes ring longer)
static float t60_of(float f0) {
    float reg = g_host->powf(261.63f / f0, 0.35f);
    reg = clampf(reg, 0.4f, 2.5f);
    return COMMON[s_model].t60 * s_dec * reg;
}

// ---- strings ----
// The RMS of x (a period of Mu frames, circular) smoothed by a boxcar of a sixth of the period: the low partials, which the string keeps.
static float box_rms(const float* x, uint32_t Mu) {
    uint32_t W = Mu / 3u;
    if (W < 1u) W = 1u;
    const uint32_t h = W / 2u;
    float sum = 0.0f, ss = 0.0f;
    for (uint32_t i = 0; i < W; i++) sum += x[(i + Mu - h) % Mu];
    for (uint32_t k = 0; k < Mu; k++) {
        const float v = sum / (float)W;
        ss += v * v;
        sum += x[(k + W + Mu - h) % Mu] - x[(k + Mu - h) % Mu];
    }
    return g_host->sqrtf(ss / (float)Mu);
}

static void string_voice(float f0, uint32_t onset, float gain) {
    const StrP* sp = &STR[s_model];
    const float t60 = t60_of(f0);
    const float w0 = 2.0f * PF_PI * f0 * g_dt, P = g_fs / f0;
    const float sw = g_host->sinf(w0), cw = g_host->cosf(w0), th = g_host->tanf(0.5f * w0);
    // the loss pole: the partial at fx falls 60 dB in hr times the fundamental's time (Bright lengthens it), from the one-pole's loss per trip
    const float fx = clampf(sp->fx, 3.0f * f0, 0.4f * g_fs);
    const float t60x = t60 * sp->hr * g_host->powf(2.0f, 4.0f * (s_bright - 0.5f));
    float D = T60K / f0 * (1.0f / t60x - 1.0f / t60);
    if (D < 0.0f) D = 0.0f;
    const float q = (g_host->expf(2.0f * D) - 1.0f) / (2.0f * (1.0f - g_host->cosf(2.0f * PF_PI * fx * g_dt)));
    const float p = clampf(q < 1e-3f ? q : (2.0f * q + 1.0f - g_host->sqrtf(4.0f * q + 1.0f)) / (2.0f * q), 0.0f, 0.93f);
    // the phase delay at the note of each part of the loop
    const float tauL = atan_p(p * sw / (1.0f - p * cw)) / w0;
    uint32_t K = sp->stK;
    const float a = sp->stA, d0s = (1.0f - a) / (1.0f + a);
    float tauS = K ? (float)K * 2.0f * atan_p(d0s * th) / w0 : 0.0f;
    int32_t M = (int32_t)(P - tauL - tauS - 1.0f);
    if (M < 2 && K) { K = 0; tauS = 0.0f; M = (int32_t)(P - tauL - 1.0f); }
    if (M < 2) M = 2;
    if (M > (int32_t)PF_RING) M = (int32_t)PF_RING;
    const float tauA = clampf(P - tauL - tauS - (float)M, 0.1f, 2.5f);
    const float d0t = g_host->tanf(0.5f * tauA * w0) / th;
    const float eta = (1.0f - d0t) / (1.0f + d0t);
    // the loop gain: the fundamental falls 60 dB in t60
    const float hm = (1.0f - p) / g_host->sqrtf(1.0f - 2.0f * p * cw + p * p);
    float g = g_host->expf(-T60K / (f0 * t60)) / hm;
    if (g > 0.99995f) g = 0.99995f;

    // the excitation: one period of a sawtooth with noise, low-passed twice (Hard), the pick-position comb (Pos), unit RMS
    float* dl = s_ring;
    float* tmp = s_ring + PF_RING;
    const uint32_t Mu = (uint32_t)M;
    // the Model's hardness shift bends the range, it does not clip it: Hard 0 is the shift itself, Hard 100 is full, so Hard is audible all along
    const float hs = COMMON[s_model].hs;
    const float he = clampf(s_hard + hs * (hs > 0.0f ? 1.0f - s_hard : s_hard), 0.0f, 1.0f);
    const float pe = 0.9f * (1.0f - he) * (1.0f - he);
    float s1 = 0.0f, s2 = 0.0f, xp = 1.0f;
    const float pre = sp->pre * he * 2.0f;      // pre-emphasis: a harder pick has more upper partials than the 1/k of a sawtooth
    for (uint32_t k = 0; k < Mu; k++) {
        const float x0 = 2.0f * (float)k / (float)Mu - 1.0f + sp->nz * rnd_s();
        const float x = x0 + pre * (x0 - xp);
        xp = x0;
        s1 = (1.0f - pe) * x + pe * s1;
        s2 = (1.0f - pe) * s1 + pe * s2;
        tmp[k] = s2;
    }
    uint32_t j = (uint32_t)((0.04f + 0.46f * s_pp) * (float)Mu + 0.5f);
    if (j < 1u) j = 1u;
    if (j > Mu / 2u) j = Mu / 2u > 0u ? Mu / 2u : 1u;
    for (uint32_t k = 0; k < Mu; k++) dl[k] = tmp[k] - tmp[k >= j ? k - j : k + Mu - j];
    // The body of the strike is what the string keeps (its low partials): the excitation smoothed over a sixth of the period. The click above it
    // (a hard pick is mostly click) is soft-limited to about twice the body, since a spike would set the peak and leave the note quiet,
    // and the body is set to unit RMS, whatever the click.
    const float rb0 = box_rms(dl, Mu);
    const float T = 2.0f * rb0 + 1e-9f, Ti = 1.0f / T;
    for (uint32_t k = 0; k < Mu; k++) dl[k] = T * g_host->tanhf(dl[k] * Ti);
    const float sc = 1.0f / (box_rms(dl, Mu) + 1e-9f);
    for (uint32_t k = 0; k < Mu; k++) dl[k] *= sc;

    uint32_t Nact = (uint32_t)(t60 * 1.7f * g_fs) + 1u;
    if (Nact > s_N - onset) Nact = s_N - onset;
    const uint32_t Ron = (uint32_t)(sp->onset * (1.5f - he) * 0.001f * g_fs) + 1u;
    const float invR = 1.0f / (float)Ron, c1 = 1.0f - p;
    float lp = 0.0f, ax = 0.0f, ay = 0.0f, sx[3] = {0.0f, 0.0f, 0.0f}, sy[3] = {0.0f, 0.0f, 0.0f};
    uint32_t pos = 0;
    float* out = s_buf + onset;
    for (uint32_t n = 0; n < Nact; n++) {
        const float y = dl[pos];
        float o = y;
        if (n < Ron) { const float u = (float)n * invR; o *= u * u * (3.0f - 2.0f * u); }
        out[n] += gain * o;
        lp = c1 * y + p * lp;
        float v = lp;
        for (uint32_t k = 0; k < K; k++) { const float z = a * v + sx[k] - a * sy[k]; sx[k] = v; sy[k] = z; v = z; }
        const float z = eta * v + ax - eta * ay;
        ax = v; ay = z;
        dl[pos] = g * z;
        if (++pos == Mu) pos = 0u;
    }
}

// ---- mallets and bells ----
static void make_pulse(void) {
    const float he = clampf(s_hard + COMMON[s_model].hs, 0.0f, 1.0f);
    const float ms = COMMON[s_model].pw * 6.0f * g_host->powf(0.04f, he);
    uint32_t W = (uint32_t)(ms * 0.001f * g_fs + 0.5f);
    if (W < 2u) W = 2u;
    if (W > PF_MAXPW) W = PF_MAXPW;
    float sum = 0.0f;
    for (uint32_t n = 0; n < W; n++) { s_pulse[n] = sinp(0.5f * ((float)n + 0.5f) / (float)W); sum += s_pulse[n]; }
    for (uint32_t n = 0; n < W; n++) s_pulse[n] /= sum;
    s_pw = W;
}

static void modal_voice(float f0, uint32_t onset, float gain) {
    const uint32_t mi = s_model - M_KALIMBA - (s_model > M_EPIANO ? 1u : 0u);   // the modal Models are 6-11 and 13
    uint32_t first = 0;
    for (uint32_t m = 0; m < mi; m++) first += MODE_N[m];
    const float t60 = t60_of(f0);
    const float sh = 0.4f * s_pp;
    for (uint32_t i = 0; i < MODE_N[mi]; i++) {
        const Mode* md = &MODES[first + i];
        const float fr = md->r < 0.0f ? -md->r : f0 * md->r;
        if (fr > 0.45f * g_fs || fr > 19000.0f) continue;
        float amp = md->a * gain;
        const float r = fr / f0 > 1.0f ? fr / f0 : 1.0f;
        amp *= g_host->powf(r, 1.6f * (s_bright - 0.5f));
        amp *= 0.2f + 0.8f * g_host->fabsf(sinp(0.25f + sh * (float)(i + 1u) * 0.5f));
        float t = t60 * md->d;
        if (t < 0.004f) t = 0.004f;
        const float R = g_host->expf(-T60K / (t * g_fs));
        const float eps = 2.0f * g_host->sinf(PF_PI * fr * g_dt);
        uint32_t Nact = (uint32_t)(t * 1.7f * g_fs) + s_pw;
        if (Nact > s_N - onset) Nact = s_N - onset;
        float x = 0.0f, y = 0.0f;
        float* out = s_buf + onset;
        for (uint32_t n = 0; n < Nact; n++) {
            if (n < s_pw) y += amp * s_pulse[n];
            x += eps * y;
            y -= eps * x;
            x *= R; y *= R;
            out[n] += y;
        }
    }
}

// ---- E-Piano: an FM tine ----
static void fm_voice(float f0, uint32_t onset, float gain) {
    const float t60 = t60_of(f0);
    const float tr = f0 * g_dt;
    const float bs = g_host->powf(2.0f, 2.0f * (s_bright - 0.5f));
    const float IA0 = (0.5f + 2.2f * s_hard) * bs, IB0 = (0.8f + 1.6f * s_hard) * bs * (0.6f + 1.0f * s_pp);
    const float mA = g_host->expf(-1.0f / (0.010f * g_fs)), mB = g_host->expf(-1.0f / (0.45f * s_dec * g_fs)), mE = g_host->expf(-T60K / (t60 * g_fs));
    const float inv2pi = 0.15915494f;
    uint32_t Nact = (uint32_t)(t60 * 1.7f * g_fs) + 1u;
    if (Nact > s_N - onset) Nact = s_N - onset;
    const uint32_t Ron = (uint32_t)(0.001f * g_fs) + 1u;
    float ph = 0.0f, IA = IA0, IB = IB0, e = gain;
    float* out = s_buf + onset;
    for (uint32_t n = 0; n < Nact; n++) {
        const float m1 = IA > 1e-4f ? sinp(14.0f * ph) : 0.0f, m2 = sinp(ph);   // the tine's modulator is gone after about 100 ms: no sine for it
        float y = sinp(ph + (IA * m1 + IB * m2) * inv2pi) * e;
        if (n < Ron) y *= (float)n / (float)Ron;
        out[n] += y;
        ph += tr; if (ph >= 1.0f) ph -= 1.0f;
        IA *= mA; IB *= mB; e *= mE;
    }
}

// The strike's click against the body, for the strings: the pick (and the stiffness, which brings the click back a few times over the first
// 10 ms) would set the peak that the sound is scaled to, and leave the note itself 20 dB under it. Offline, so the limiter looks ahead: its
// threshold at each 5 ms block is PF_LIMK times the RMS of the 10 to 50 ms that follow it (the body at that moment, so a fast decay stays a
// decay), and the sound goes through T * tanh(x / T) with T interpolated between the blocks. The click stays, only no longer far above.
#define PF_LIMK 2.6f
static float s_lim[512];
static void click_limit(void) {
    uint32_t Bk = (uint32_t)(0.005f * g_fs);
    if (Bk < 1u) Bk = 1u;
    uint32_t nb = (s_N + Bk - 1u) / Bk;
    if (nb > 511u) { nb = 511u; }
    float e2[512];
    for (uint32_t b = 0; b < nb; b++) {
        float ss = 0.0f;
        const uint32_t i0 = b * Bk;
        uint32_t i1 = i0 + Bk;
        if (i1 > s_N) i1 = s_N;
        for (uint32_t i = i0; i < i1; i++) ss += s_buf[i] * s_buf[i];
        e2[b] = ss / (float)Bk;
    }
    for (uint32_t b = 0; b < nb; b++) {
        float acc = 0.0f;
        uint32_t cnt = 0;
        for (uint32_t k = b + 2u; k <= b + 10u && k < nb; k++) { acc += e2[k]; cnt++; }
        if (cnt == 0u) { acc = e2[b]; cnt = 1u; }
        s_lim[b] = PF_LIMK * g_host->sqrtf(acc / (float)cnt) + 1e-6f;
    }
    s_lim[nb] = s_lim[nb - 1u];
    for (uint32_t i = 0; i < s_N; i++) {
        uint32_t b = i / Bk;
        if (b >= nb) b = nb - 1u;
        const float u = (float)(i - b * Bk) / (float)Bk;
        const float T = s_lim[b] + (s_lim[b + 1u] - s_lim[b]) * u;
        s_buf[i] = T * g_host->tanhf(s_buf[i] / T);
    }
}

// the Model's body: four fixed resonances driven by the sound, added to it
static void body_pass(float amt) {
    if (amt <= 0.0f) return;
    float x[4], y[4], R[4], eps[4], a[4];
    uint32_t nr = 0;
    for (uint32_t j = 0; j < 4u; j++) {
        const float* b = BODY[s_model][j];
        if (b[2] <= 0.0f || b[0] > 0.4f * g_fs) continue;
        R[nr] = g_host->expf(-PF_PI * b[0] / (b[1] * g_fs));
        eps[nr] = 2.0f * g_host->sinf(PF_PI * b[0] * g_dt);
        a[nr] = 2.0f * (1.0f - R[nr]) * b[2] * amt * 1.5f;
        x[nr] = 0.0f; y[nr] = 0.0f; nr++;
    }
    for (uint32_t i = 0; i < s_N; i++) {
        const float in = s_buf[i];
        float sum = 0.0f;
        for (uint32_t j = 0; j < nr; j++) {
            float yy = y[j] + a[j] * in, xx = x[j];
            xx += eps[j] * yy; yy -= eps[j] * xx;
            x[j] = xx * R[j]; y[j] = yy * R[j];
            sum += y[j];
        }
        s_buf[i] = in + sum;
    }
}

// Make the whole sound: the notes, the body, the tremolo of the Vibes, the DC, the end, the scale.
static void prepare(void) {
    const uint32_t model = (uint32_t)clampf(s_val[0] + 0.5f, 0.0f, 13.0f);
    const uint32_t note = (uint32_t)clampf(s_val[1] + 0.5f, 0.0f, 11.0f);
    const uint32_t oct = (uint32_t)clampf(s_val[2] + 0.5f, 0.0f, 6.0f);
    const uint32_t chord = (uint32_t)clampf(s_val[3] + 0.5f, 0.0f, 7.0f);
    const uint32_t li = (uint32_t)clampf(s_val[11] + 0.5f, 0.0f, 2.0f);
    s_model = model;
    s_dec = g_host->powf(4.0f, 2.0f * knob(5) - 1.0f);
    s_bright = knob(6); s_hard = knob(7); s_pp = knob(8);
    const float bodyAmt = knob(9);
    s_det = knob(10);
    uint32_t N = (uint32_t)(LENGTHS[li] * g_fs + 0.5f);
    if (N > PF_MAXLEN) N = PF_MAXLEN;
    s_N = N;
    s_rng = 2166136261u;
    for (uint32_t i = 0; i < 4u; i++) s_rng = (s_rng ^ (uint32_t)(s_val[i] + 0.5f)) * 16777619u;
    s_rng |= 1u;
    for (uint32_t i = 0; i < 8u; i++) (void)rnd_s();
    for (uint32_t i = 0; i < N; i++) s_buf[i] = 0.0f;
    if (model >= M_KALIMBA && model != M_EPIANO) make_pulse();

    const float gap = knob(4) * 0.060f * g_fs;
    const float root = (float)(12u * (oct + 1u) + note + (uint32_t)COMMON[model].semi);
    const float cents = 0.25f * s_val[10];
    const float detf = g_host->powf(2.0f, cents * (1.0f / 1200.0f));
    for (uint32_t n = 0; n < CHORD_N[chord]; n++) {
        float f = 440.0f * g_host->powf(2.0f, (root + (float)CHORD[chord][n] - 69.0f) * (1.0f / 12.0f));
        while (f > 4200.0f && f > 440.0f) f *= 0.5f;
        const uint32_t onset = (uint32_t)(gap * (float)n);
        if (onset >= N) continue;
        for (uint32_t pass = 0; pass < 2u; pass++) {
            if (pass == 1u && s_val[10] < 0.5f) break;
            const float ff = pass ? f * detf : f, gn = pass ? 0.7f : 1.0f;
            if (model <= M_CLAV) string_voice(ff, onset, gn);
            else if (model == M_EPIANO) fm_voice(ff, onset, gn);
            else modal_voice(ff, onset, gn);
        }
        add_tick(onset, COMMON[model].tick, COMMON[model].tickMs);
    }
    body_pass(bodyAmt);
    if (model <= M_CLAV && s_N > 0u) click_limit();
    if (model == M_VIBES) {           // the motor of the vibraphone: a slow tremolo of the whole mix, full at the start
        const float tr = 4.4f * g_dt;
        for (uint32_t i = 0; i < N; i++) s_buf[i] *= 1.0f - 0.18f * (1.0f - sinp(0.25f + (float)i * tr));
    }
    // a sound that has died away 60 dB before the Length ends ends there (a run of digital zeros is not an ending), 5 ms later
    uint32_t F = 0;
    {
        float pk0 = 1e-9f;
        for (uint32_t i = 0; i < N; i++) { const float a = g_host->fabsf(s_buf[i]); if (a > pk0) pk0 = a; }
        const float thr = pk0 * 1e-3f;
        uint32_t last = N;
        while (last > 1u && g_host->fabsf(s_buf[last - 1u]) <= thr) last--;
        uint32_t keep = last + (uint32_t)(0.005f * g_fs);
        const uint32_t floorN = (uint32_t)(0.05f * g_fs);
        if (keep < floorN) keep = floorN;
        if (keep < N) { N = keep; F = (uint32_t)(0.005f * g_fs); }
    }
    // the DC, ramped in over 2 ms (slow content leaves a little over the whole sound)
    float mean = 0.0f;
    for (uint32_t i = 0; i < N; i++) mean += s_buf[i];
    mean /= (float)N;
    const float ramp = 1.0f / (0.002f * g_fs);
    for (uint32_t i = 0; i < N; i++) {
        const float w = (float)i * ramp;
        s_buf[i] -= mean * (w < 1.0f ? w : 1.0f);
    }
    // the end: the last 15 % (5 to 80 ms) fall to silence on a raised cosine, so a long ring is cut without a click
    if (F == 0u) {
        F = N / 7u;
        const uint32_t Fmax = (uint32_t)(0.08f * g_fs), Fmin = (uint32_t)(0.005f * g_fs);
        if (F > Fmax) F = Fmax;
        if (F < Fmin) F = Fmin;
    }
    if (F > N) F = N;
    for (uint32_t i = N - F; i < N; i++) {
        const float u = (float)(i - (N - F) + 1u) / (float)F;
        const float s = sinp(0.25f - 0.25f * u);
        s_buf[i] *= s * s;
    }
    float pk = 1e-9f;
    for (uint32_t i = 0; i < N; i++) { const float a = g_host->fabsf(s_buf[i]); if (a > pk) pk = a; }
    const float gain = PEAK_OUT * 32767.0f / pk;
    for (uint32_t i = 0; i < N; i++) s_buf[i] *= gain;
    s_len = N; s_pos = 0; s_ready = 1;
}

int32_t plugin_process_block(const int16_t** in, int16_t** out, uint32_t samples, uint8_t channels) {
    (void)in;
    if (!s_ok || !out || !out[0]) return 0;
    if (!s_ready) prepare();
    uint32_t n = s_len - s_pos;
    if (n > samples) n = samples;
    for (uint32_t i = 0; i < n; i++) {
        const float v = s_buf[s_pos + i];
        const int16_t pcm = (int16_t)SATURATE_16BIT((int32_t)(v + (v < 0.0f ? -0.5f : 0.5f)));
        for (uint8_t ch = 0; ch < channels; ch++) if (out[ch]) out[ch][i] = pcm;
    }
    s_pos += n;
    return (int32_t)n;
}
