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
// Synth Forge: one synth note or chord (GENERATOR). Twelve Models: Saw, Square, PWM, SuperSaw (seven voices), Reese (three
// beating saws), Hoover (PWM pulses with the pitch fall-in and a chorus), Sync Lead (a hard-synced slave swept by the filter
// envelope), FM Bass (a decaying index), Organ (drawbars, key click, vibrato), Fifth (saws on the root, the fifth and the octave),
// Sub Bass (sines) and Noise Tone (noise through one resonant filter per note). Each Model maps the twelve knobs in its own way
// (a cutoff offset, an envelope depth, a decay scale), so the defaults sound right on all of them.
//
// Signal: oscillators at twice the host rate (PolyBLEP saws, pulses and hard sync), a 4-pole zero-delay ladder with tanh at twice
// the host rate (cutoff and resonance per block, the filter envelope exponential), a 63-tap half-band decimator, the amplitude
// shape, a 6 Hz DC filter, the Hoover chorus, a scale to -1 dBFS and a 5 ms closing fade.
//
// Cost. The whole note is made in the first call: its level must be known before the first frame can be handed out (a call
// that returned fewer than one frame would end the run). A note is at most 88,200 frames, so 176,400 samples at twice the rate.
// A SuperSaw chord of three notes has 21 saws (four notes: 20, the thinned voicing): about 4 M voice samples at about 12 cycles,
// plus the ladder at about 80 cycles a sample, plus about five host libm calls per block of 16 frames (5,500 blocks): about
// 70 M cycles. The worst case is a four-note FM Bass or Sub Bass chord: 12 sine evaluations per sample at about 12 cycles
// each, plus the ladder: about 0.7 s for the first call (range 0.5 to 1.0 s) of the 2 s a call may take. Everything per
// sample is a polynomial; the host libm is used once per block only.
// Unit measurement owed: FM Bass + Min9, Sub Bass + Stack5.
//
// PTFX_NAME: Synth Forge
// PTFX_AUTHOR: track3r-os
// PTFX_FLAGS: GENERATOR
// PTFX_SCRATCH: 369184

#include "tracker_plugin.h"

#pragma GCC optimize ("O2", "no-tree-loop-distribute-patterns")

#define SF_PI     3.14159265359f
#define SF_LN2    0.69314718056f
#define SF_MAXLEN 88200u
#define SF_RING   4096u        // the chorus delay line, in frames
#define SF_BLK    32u          // samples at twice the rate per block (16 frames)
#define SF_MAXV   28u          // four notes of seven voices
#define SF_HT     63u          // half-band taps
#define PEAK_OUT  0.891f       // -1 dBFS
#define FADE_MS   5.0f

enum { M_SAW, M_SQUARE, M_PWM, M_SUPER, M_REESE, M_HOOVER, M_SYNC, M_FM, M_ORGAN, M_FIFTH, M_SUB, M_NOISE };
enum { V_SAW, V_PULSE, V_SINE, V_SYNC, V_FM, V_ORGAN };

const PluginParam PLUGIN_PARAMS[12] = {
    PTFX_PARAM_LIST ("Model", 3, "Saw|Square|PWM|SuperSaw|Reese|Hoover|Sync Lead|FM Bass|Organ|Fifth|Sub Bass|Noise Tone"),
    PTFX_PARAM_LIST ("Note", 0, "C|C#|D|D#|E|F|F#|G|G#|A|A#|B"),
    PTFX_PARAM_INT  ("Octave", 0.0f, 6.0f, 2.0f, 1.0f, ""),
    PTFX_PARAM_LIST ("Chord", 0, "Single|Octave|Fifth|Major|Minor|Maj7|Min7|Sus4|Min9|Dim|Stack5"),
    PTFX_PARAM_INT  ("Cutoff", 0.0f, 100.0f, 40.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Reso", 0.0f, 100.0f, 30.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("EnvAmt", -100.0f, 100.0f, 60.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("FltDcy", 0.0f, 100.0f, 35.0f, 1.0f, "%"),
    PTFX_PARAM_LIST ("Amp", 2, "Pluck|Stab|Bass|Hold|Swell|Gate"),
    PTFX_PARAM_INT  ("Detune", 0.0f, 100.0f, 30.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Drive", 0.0f, 100.0f, 20.0f, 1.0f, "%"),
    PTFX_PARAM_LIST ("Length", 2, "0.25 s|0.5 s|1 s|2 s")
};

static const int8_t CHORD[11][4] = {
    {0, 0, 0, 0}, {0, 12, 0, 0}, {0, 7, 0, 0}, {0, 4, 7, 0}, {0, 3, 7, 0}, {0, 4, 7, 11}, {0, 3, 7, 10}, {0, 5, 7, 0}, {0, 3, 10, 14}, {0, 3, 6, 0}, {0, 7, 14, 21}
};
static const uint8_t CHORD_N[11] = {1, 2, 2, 3, 3, 4, 4, 3, 4, 3, 4};
static const float SUPER[7] = {-0.11002313f, -0.06288439f, -0.01952356f, 0.0f, 0.01991221f, 0.06216538f, 0.10745242f};
static const float LENGTHS[4] = {0.25f, 0.5f, 1.0f, 2.0f};

static const PtfxHostApi* g_host = 0;
static float g_fs = 44100.0f, g_dt = 1.0f / 44100.0f, g_dt2 = 0.5f / 44100.0f;
static float*   s_buf = 0;    // the note, up to 88,200 floats
static float*   s_ring = 0;   // the chorus' delay line
static uint8_t  s_ok = 0, s_ready = 0;
static uint32_t s_len = 0, s_pos = 0, s_rng = 1;
static float    s_val[12];

// ---- the note's voices (set up by setup(), advanced by osc_block()) ----
static uint32_t s_model = 0, s_nv = 0, s_nn = 0;
static uint8_t  vt[SF_MAXV];
static uint32_t vu[SF_MAXV];              // the 32-bit phase of the saws and the pulses
static float    vp[SF_MAXV], vq[SF_MAXV], vy[SF_MAXV], vi[SF_MAXV], vg[SF_MAXV], vx[SF_MAXV];  // phases, increment, gain, lfo offset, pend
static float    s_fn[4];                  // the note frequencies
static float    s_g2 = 0.0f;              // sum of the squared voice gains
static float    s_pm = 1.0f, s_lfo = 0.0f, s_lfoRate = 0.0f, s_lfoStep = 0.0f, s_pwm = 0.0f;
static float    s_sync = 1.5f, s_fmIdx = 1.0f, s_fmRatio = 1.0f, s_percG = 0.3f;

// ---- the ladder ----
typedef struct { float s[4]; } Lad;
static Lad   s_lad[4];
static float s_fcb[4];                    // base cutoffs (Hz), one per ladder
static float s_k = 0.0f, s_pre = 1.0f, s_fmax = 20000.0f;

// ---- the amplitude shape ----
static float s_ta = 0.002f, s_th = 1.0f, s_rr = 0.0f;
static uint8_t s_swell = 0;

static float s_hist[94];
static float s_hb[17];                    // half-band: centre then the 16 odd taps
static float s_acc[SF_BLK], s_tmp[SF_BLK], s_sum[SF_BLK];

static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline float knob(uint32_t i) { return clampf(s_val[i] * 0.01f, 0.0f, 1.0f); }

static inline float rnd_s(void) {         // white, -1..1
    s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5;
    return (float)(int32_t)s_rng * (1.0f / 2147483648.0f);
}
static inline float rnd_u(void) { return rnd_s() * 0.5f + 0.5f; }

// sin(2 pi x), x in turns, any sign; a fifth-degree-in-x^2 Taylor series on [-1/4, 1/4], error under 4e-6
static inline float sinp(float x) {
    x -= (float)(int32_t)x;
    if (x > 0.5f) x -= 1.0f; else if (x < -0.5f) x += 1.0f;
    if (x > 0.25f) x = 0.5f - x; else if (x < -0.25f) x = -0.5f - x;
    const float x2 = x * x;
    return x * (6.28318531f + x2 * (-41.3417022f + x2 * (81.6052493f + x2 * (-76.7058598f + x2 * 42.0586939f))));
}

static inline float tnh(float x) {        // rational tanh, exact at 0 and +-3 (1.0), under 2 % off in between
    x = clampf(x, -3.0f, 3.0f);
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

static inline float blep(float t, float dt) {   // two-sample PolyBLEP residual of a unit step at phase 0
    if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
    if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
    return 0.0f;
}

static inline float blep_u(uint32_t t, uint32_t du, float inv) {   // the same with the phase since the edge as an integer (2^32 = one turn)
    if (t < du) { const float x = (float)t * inv; return x + x - x * x - 1.0f; }
    const float x = -(float)(0u - t) * inv;
    return x * x + x + x + 1.0f;
}

static inline float ratio_c(float cents) { return g_host->expf(cents * 5.7762265e-4f); }

static void add_voice(uint8_t type, float f, float gain, float lfo, float ph) {
    if (s_nv >= SF_MAXV) return;
    vt[s_nv] = type; vi[s_nv] = f * g_dt2; vg[s_nv] = gain; vx[s_nv] = lfo; vp[s_nv] = ph; vu[s_nv] = (uint32_t)(ph * 4294967296.0f);
    vq[s_nv] = 0.0f; vy[s_nv] = 0.0f;
    s_g2 += gain * gain;
    s_nv++;
}

// ---- the oscillators: one block of n samples at twice the rate into s_acc ----
static void osc_block(uint32_t n) {
    for (uint32_t i = 0; i < n; i++) s_acc[i] = 0.0f;
    if (s_model == M_NOISE) {
        for (uint32_t i = 0; i < n; i++) s_acc[i] = 0.5f * rnd_s();
        return;
    }
    for (uint32_t v = 0; v < s_nv; v++) {
        const float d = vi[v] * s_pm, g = vg[v];
        float p = vp[v];
        switch (vt[v]) {
        case V_SAW: {             // the phase is a 32-bit integer: the wrap is free and the edge test is one compare
            uint32_t u = vu[v];
            const uint32_t du = (uint32_t)(d * 4294967296.0f), du2 = du + du;
            const float inv = 1.0f / (float)du;
            for (uint32_t i = 0; i < n; i++) {
                float sv = (float)(int32_t)(u ^ 0x80000000u) * 4.65661287e-10f;
                if ((uint32_t)(u + du) < du2) sv -= blep_u(u, du, inv);
                s_acc[i] += g * sv;
                u += du;
            }
            vu[v] = u;
            continue;
        }
        case V_PULSE: {
            const float w0 = 0.5f + s_pwm * sinp(s_lfo + vx[v]);
            const float w1 = 0.5f + s_pwm * sinp(s_lfo + s_lfoStep + vx[v]);
            const float dw = (w1 - w0) * (1.0f / (float)SF_BLK);
            uint32_t u = vu[v], wu = (uint32_t)(w0 * 4294967296.0f);
            const uint32_t du = (uint32_t)(d * 4294967296.0f), du2 = du + du, dwu = (uint32_t)(int32_t)(dw * 4294967296.0f);
            const float inv = 1.0f / (float)du;
            float w = w0;
            for (uint32_t i = 0; i < n; i++) {
                float sv = (u < wu ? 1.0f : -1.0f) - (w + w - 1.0f);
                if ((uint32_t)(u + du) < du2) sv += blep_u(u, du, inv);
                const uint32_t t2 = u - wu;
                if ((uint32_t)(t2 + du) < du2) sv -= blep_u(t2, du, inv);
                s_acc[i] += g * sv;
                w += dw; wu += dwu; u += du;
            }
            vu[v] = u;
            continue;
        }
        case V_SINE:
            for (uint32_t i = 0; i < n; i++) { s_acc[i] += g * sinp(p); p += d; if (p >= 1.0f) p -= 1.0f; }
            break;
        case V_SYNC: {            // vp the master, vq the slave, vy the correction owed to the next sample
            float ps = vq[v], pend = vy[v];
            const float ds = d * s_sync;
            for (uint32_t i = 0; i < n; i++) {
                float y = 2.0f * ps - 1.0f - blep(ps, ds) + pend;
                pend = 0.0f;
                float pn = p + d, sn = ps + ds;
                if (pn >= 1.0f) {   // the master wraps in this step: the slave restarts, a step of -2 psw
                    const float u = (1.0f - p) / d;
                    float psw = ps + u * ds; if (psw >= 1.0f) psw -= 1.0f;
                    const float dl = -2.0f * psw;
                    y += 0.5f * dl * (1.0f - u) * (1.0f - u);
                    pend = -0.5f * dl * u * u;
                    pn -= 1.0f; sn = (1.0f - u) * ds;
                } else if (sn >= 1.0f) sn -= 1.0f;
                s_acc[i] += g * y;
                p = pn; ps = sn;
            }
            vq[v] = ps; vy[v] = pend;
            break;
        }
        case V_FM: {              // vp the carrier, vq the modulator, vy the sub octave
            float pq = vq[v], py = vy[v];
            const float dq = d * s_fmRatio, dy = d * 0.5f, idx = s_fmIdx * 0.15915494f;
            for (uint32_t i = 0; i < n; i++) {
                s_acc[i] += g * (sinp(p + idx * sinp(pq)) + 0.35f * sinp(py));
                p += d; if (p >= 1.0f) p -= 1.0f;
                pq += dq; if (pq >= 1.0f) pq -= 1.0f;
                py += dy; if (py >= 1.0f) py -= 1.0f;
            }
            vq[v] = pq; vy[v] = py;
            break;
        }
        default: {                // V_ORGAN: drawbars on the harmonics 1 2 3 4 6 8 of a note an octave down: one rotating (sin, cos) pair
            const float dd = d * 0.5f, gp = s_percG;                // renewed from the phase every block (32 steps cannot drift), then the Chebyshev recurrence
            const float sd = sinp(dd), cd = sinp(dd + 0.25f);
            float sn = sinp(p), cs = sinp(p + 0.25f);
            for (uint32_t i = 0; i < n; i++) {
                const float c2 = cs + cs, s2 = c2 * sn;
                const float s3 = c2 * s2 - sn, s4 = c2 * s3 - s2, s5 = c2 * s4 - s3, s6 = c2 * s5 - s4, s7 = c2 * s6 - s5, s8 = c2 * s7 - s6;
                s_acc[i] += g * (0.6f * sn + 1.0f * s2 + 0.5f * s3 + 0.7f * s4 + gp * s6 + 0.3f * s8);
                const float sn2 = sn * cd + cs * sd;
                cs = cs * cd - sn * sd; sn = sn2;
            }
            p += dd * (float)n; p -= (float)(int32_t)p;
            break;
        }
        }
        vp[v] = p;
    }
}

// ---- the ladder: x in s_acc (scaled), y in out; G (g / (1 + g)) moves linearly from g0 to g1 ----
static void ladder_run(Lad* L, float* out, uint32_t n, float g0, float g1) {
    float s0 = L->s[0], s1 = L->s[1], s2 = L->s[2], s3 = L->s[3];
    float G = g0;
    const float dG = (g1 - g0) * (1.0f / (float)SF_BLK), k = s_k, pre = s_pre;
    for (uint32_t i = 0; i < n; i++) {
        G += dG;
        const float G2 = G * G, G3 = G2 * G, G4 = G2 * G2;
        const float sig = (1.0f - G) * (G3 * s0 + G2 * s1 + G * s2 + s3);
        const float u = tnh((s_acc[i] * pre - k * sig) / (1.0f + k * G4));
        float v = (u - s0) * G; const float y1 = v + s0; s0 = y1 + v;
        v = (y1 - s1) * G; const float y2 = v + s1; s1 = y2 + v;
        v = (y2 - s2) * G; const float y3 = v + s2; s2 = y3 + v;
        v = (y3 - s3) * G; const float y4 = v + s3; s3 = y4 + v;
        out[i] = y4;
    }
    L->s[0] = s0; L->s[1] = s1; L->s[2] = s2; L->s[3] = s3;
}

static float lad_coef(float fc) {
    fc = clampf(fc, 12.0f, s_fmax);
    const float g = g_host->tanf(SF_PI * fc * g_dt2);
    return g / (1.0f + g);
}

static float amp_at(float t) {
    if (t < s_ta) { const float x = t / s_ta; return s_swell ? x * x * (3.0f - 2.0f * x) : x; }
    if (t < s_th) return 1.0f;
    return s_rr > 0.0f ? g_host->expf(-(t - s_th) * s_rr) : 1.0f;
}

void plugin_init(void* scratch_mem, uint32_t scratch_size, const PtfxHostApi* host) {
    s_ok = 0; s_ready = 0; s_len = 0; s_pos = 0;
    for (uint32_t i = 0; i < 12u; i++) s_val[i] = PLUGIN_PARAMS[i].default_val;
    if (!host || !scratch_mem || scratch_size < (SF_MAXLEN + SF_RING) * 4u) return;
    g_host = host;
    g_fs = host->sample_rate != 0u ? (float)host->sample_rate : 44100.0f;
    g_dt = 1.0f / g_fs; g_dt2 = 0.5f * g_dt;
    s_buf = (float*)scratch_mem;
    s_ring = s_buf + SF_MAXLEN;
    s_ok = 1;
}

void plugin_set_param(uint8_t index, float value) {
    if (index < 12u) s_val[index] = value;
}

// Each Model's own mapping of the knobs and its voices. Returns by globals; see render().
static float s_cutOct, s_envMul, s_fdMul, s_driveMul, s_holdBias;

static void setup(void) {
    const uint32_t model = (uint32_t)clampf(s_val[0] + 0.5f, 0.0f, 11.0f);
    const uint32_t note = (uint32_t)clampf(s_val[1] + 0.5f, 0.0f, 11.0f);
    const uint32_t oct = (uint32_t)clampf(s_val[2] + 0.5f, 0.0f, 6.0f);
    const uint32_t chord = (uint32_t)clampf(s_val[3] + 0.5f, 0.0f, 10.0f);
    const float det = knob(9);
    s_model = model;
    s_rng = 2166136261u;
    for (uint32_t i = 0; i < 4u; i++) {
        const uint32_t k = (uint32_t)(s_val[i] + 0.5f);
        s_rng = (s_rng ^ k) * 16777619u;
    }
    s_rng |= 1u;
    for (uint32_t i = 0; i < 8u; i++) (void)rnd_s();

    s_nv = 0; s_g2 = 0.0f; s_nn = CHORD_N[chord];
    s_pm = 1.0f; s_lfo = 0.0f; s_lfoRate = 0.0f; s_pwm = 0.0f; s_sync = 1.5f; s_fmRatio = 1.0f; s_fmIdx = 1.0f; s_percG = 0.3f;
    s_cutOct = 1.0f; s_envMul = 1.0f; s_fdMul = 1.0f; s_driveMul = 1.0f; s_holdBias = 1.0f;

    const float root = (float)(12u * (oct + 1u) + note);
    for (uint32_t n = 0; n < s_nn; n++)
        s_fn[n] = 440.0f * g_host->powf(2.0f, (root + (float)CHORD[chord][n] - 69.0f) * (1.0f / 12.0f));

    for (uint32_t n = 0; n < s_nn; n++) {
        const float f = s_fn[n];
        switch (model) {
        case M_SAW:
            s_cutOct = 1.0f;
            add_voice(V_SAW, f * ratio_c(-det * 18.0f), 1.0f, 0.0f, n ? rnd_u() : 0.0f);
            add_voice(V_SAW, f * ratio_c(det * 18.0f), 1.0f, 0.0f, rnd_u());
            break;
        case M_SQUARE:
            s_cutOct = 1.2f;
            add_voice(V_PULSE, f * ratio_c(-det * 18.0f), 1.0f, 0.0f, n ? rnd_u() : 0.0f);
            add_voice(V_PULSE, f * ratio_c(det * 18.0f), 1.0f, 0.0f, rnd_u());
            break;
        case M_PWM:
            s_cutOct = 1.6f; s_envMul = 0.6f; s_fdMul = 1.5f;
            s_pwm = 0.38f; s_lfoRate = 0.8f * g_host->powf(12.0f, det);
            add_voice(V_PULSE, f * ratio_c(-5.0f), 1.0f, 0.0f, rnd_u());
            add_voice(V_PULSE, f * ratio_c(5.0f), 1.0f, 0.5f, rnd_u());
            break;
        case M_SUPER:
            s_cutOct = 2.6f; s_fdMul = 1.6f;
            for (uint32_t j = 0; j < 7u; j++)   // a chord of four notes has five voices a note: 20 saws keep the call short
                if (s_nn < 4u || (j != 2u && j != 4u)) add_voice(V_SAW, f * (1.0f + SUPER[j] * det), j == 3u ? 1.0f : 0.8f, 0.0f, rnd_u());
            break;
        case M_REESE:
            s_cutOct = 0.8f; s_envMul = 0.55f; s_fdMul = 3.0f; s_driveMul = 1.6f; s_holdBias = 1.3f;
            add_voice(V_SAW, f * ratio_c(-det * 40.0f), 1.0f, 0.0f, rnd_u());
            add_voice(V_SAW, f * ratio_c(det * 32.0f), 1.0f, 0.0f, rnd_u());
            add_voice(V_SAW, f * ratio_c(det * 7.0f), 0.7f, 0.0f, rnd_u());
            break;
        case M_HOOVER: {
            const float d = 0.004f + 0.03f * det;
            s_cutOct = 2.0f; s_envMul = 0.8f; s_fdMul = 2.0f; s_holdBias = 0.8f;
            s_pwm = 0.36f; s_lfoRate = 2.2f + 6.0f * det;
            add_voice(V_PULSE, f * (1.0f - d), 1.0f, 0.0f, rnd_u());
            add_voice(V_PULSE, f * (1.0f + d), 1.0f, 0.31f, rnd_u());
            add_voice(V_SAW, f * 0.5f * (1.0f + 0.5f * d), 0.9f, 0.0f, rnd_u());
            break;
        }
        case M_SYNC:
            s_cutOct = 1.6f; s_fdMul = 2.0f;
            add_voice(V_SYNC, f * ratio_c(-det * 12.0f), 1.0f, 0.0f, 0.0f);
            add_voice(V_SYNC, f * ratio_c(det * 12.0f), 1.0f, 0.0f, rnd_u());
            break;
        case M_FM:
            s_cutOct = 2.2f; s_envMul = 0.5f; s_fdMul = 2.5f; s_holdBias = 1.1f;
            s_fmRatio = 1.0f + det * 0.01f;
            add_voice(V_FM, f, 1.0f, 0.0f, 0.0f);
            break;
        case M_ORGAN:
            s_cutOct = 2.2f; s_envMul = 0.5f; s_holdBias = 1.3f;
            add_voice(V_ORGAN, f, 1.0f, 0.0f, 0.0f);
            break;
        case M_FIFTH:
            s_cutOct = 1.6f; s_fdMul = 1.4f;
            add_voice(V_SAW, f * ratio_c(-det * 10.0f), 1.0f, 0.0f, rnd_u());
            add_voice(V_SAW, f * 1.4983071f * ratio_c(det * 6.0f), 0.8f, 0.0f, rnd_u());
            add_voice(V_SAW, f * 2.0f * ratio_c(det * 12.0f), 0.55f, 0.0f, rnd_u());
            break;
        case M_SUB:
            s_cutOct = 0.3f; s_envMul = 0.6f; s_fdMul = 1.5f; s_holdBias = 1.25f;
            add_voice(V_SINE, f * (1.0f - det * 0.004f), 1.0f, 0.0f, 0.0f);
            add_voice(V_SINE, f * (1.0f + det * 0.004f), 1.0f, 0.0f, 0.0f);
            add_voice(V_SINE, f * 2.0f, 0.14f, 0.0f, 0.0f);
            break;
        default:                  // M_NOISE: one ladder per note, tuned to it
            s_envMul = 0.5f; s_fdMul = 1.5f;
            add_voice(V_SINE, f, 1.0f, 0.0f, 0.0f);
            break;
        }
    }
    if (model == M_NOISE) s_g2 = 1.0f;
}

// Make the whole note: the voices, the ladder and the amplitude shape into s_buf, the Hoover chorus, the DC filter, the scale and the fade.
static void prepare(void) {
    setup();
    const float cut = knob(4), reso = knob(5), amt = clampf(s_val[6] * 0.01f, -1.0f, 1.0f), fd = knob(7), det = knob(9), drive = knob(10);
    const uint32_t amp = (uint32_t)clampf(s_val[8] + 0.5f, 0.0f, 5.0f);
    const uint32_t li = (uint32_t)clampf(s_val[11] + 0.5f, 0.0f, 3.0f);
    uint32_t N = (uint32_t)(LENGTHS[li] * g_fs + 0.5f);
    if (N > SF_MAXLEN) N = SF_MAXLEN;
    const float L = (float)N * g_dt;
    s_fmax = 0.45f * 2.0f * g_fs;
    if (s_fmax > 20000.0f * 2.0f) s_fmax = 40000.0f;

    // the amplitude shape: attack ta (a smoothstep for Swell), a steady part to th, then a release that is 70 dB down at the end
    s_swell = 0; s_ta = 0.002f; s_th = L;
    switch (amp) {
    case 0: s_ta = 0.001f; s_th = 0.001f; break;
    case 1: s_th = 0.25f * L; break;
    case 2: s_ta = 0.003f; s_th = clampf(0.6f * s_holdBias, 0.1f, 0.9f) * L; break;
    case 3: s_ta = 0.004f; s_th = 0.85f * L; break;
    case 4: s_ta = 0.4f * L; s_th = 0.75f * L; s_swell = 1; break;
    default: break;
    }
    s_rr = s_th < L ? 8.06f / (L - s_th) : 0.0f;

    // the filter: base cutoff 30 Hz..18 kHz (a Model offset and half key tracking), resonance, the exponential envelope
    const float decay = 0.01f * g_host->powf(200.0f, fd) * s_fdMul;
    const float tauF = 0.5f * decay;
    const float D = 7.0f * amt * s_envMul * SF_LN2;
    const float fbase = 30.0f * g_host->powf(600.0f, cut) * g_host->powf(2.0f, s_cutOct) * g_host->sqrtf(s_fn[0] * (1.0f / 65.41f));
    uint32_t nl = 1;
    if (s_model == M_NOISE) {
        nl = s_nn;
        for (uint32_t n = 0; n < nl; n++) s_fcb[n] = s_fn[n] * g_host->powf(2.0f, 4.0f * (cut - 0.4f));
        s_k = 3.6f + 0.35f * reso;      // narrow enough to hear a pitch at every setting
    } else {
        s_fcb[0] = fbase;
        s_k = 3.9f * reso;
    }
    s_pre = (s_model == M_NOISE ? 1.0f : 0.6f / g_host->sqrtf(s_g2 > 0.01f ? s_g2 : 1.0f)) * (1.0f + 9.0f * drive * drive * s_driveMul);
    const float pwmStep = s_lfoRate * (float)SF_BLK * g_dt2;
    s_lfoStep = pwmStep;

    // the half-band decimator: windowed (Blackman-Harris) sinc at a quarter of the double rate, normalised to unity at DC
    float tot = 0.5f;
    for (uint32_t j = 0; j < 16u; j++) {
        const float kk = (float)(2u * j + 1u);
        const float a = 2.0f * SF_PI * (kk + 31.0f) * (1.0f / 62.0f);
        const float w = 0.35875f - 0.48829f * g_host->cosf(a) + 0.14128f * g_host->cosf(2.0f * a) - 0.01168f * g_host->cosf(3.0f * a);
        s_hb[1 + j] = ((j & 1u) ? -1.0f : 1.0f) / (SF_PI * kk) * w;
        tot += 2.0f * s_hb[1 + j];
    }
    s_hb[0] = 0.5f / tot;
    for (uint32_t j = 0; j < 16u; j++) s_hb[1 + j] /= tot;
    for (uint32_t i = 0; i < 94u; i++) s_hist[i] = 0.0f;
    for (uint32_t n = 0; n < 4u; n++) for (uint32_t j = 0; j < 4u; j++) s_lad[n].s[j] = 0.0f;

    float Gp[4];
    for (uint32_t l = 0; l < nl; l++) Gp[l] = lad_coef(s_fcb[l] * g_host->expf(D));
    const float blkT = (float)SF_BLK * g_dt2;
    int32_t outq = -15;
    const int32_t Ni = (int32_t)N;
    for (uint32_t b = 0; outq < Ni; b++) {
        const float t = (float)b * blkT, te = t + blkT, tm = t + 0.5f * blkT;
        // per-block modulators
        s_pm = 1.0f;
        if (s_model == M_HOOVER) s_pm = 1.0f + 0.1225f * g_host->expf(-tm * 50.0f);
        else if (s_model == M_ORGAN) s_pm = 1.0f + 0.012f * det * sinp(6.1f * tm);
        else if (s_model == M_SYNC) s_sync = 1.25f + 6.0f * (amt < 0.0f ? -amt : amt) * g_host->expf(-tm / tauF);
        else if (s_model == M_FM) {
            s_fmIdx = 1.0f + 7.0f * (amt < 0.0f ? -amt : amt) * g_host->expf(-tm / (1.2f * tauF));
        }
        if (s_model == M_ORGAN) s_percG = 0.3f + 0.5f * g_host->expf(-tm * (1.0f / 0.12f));
        const float ie = g_host->expf(-te / tauF);
        const float mod = g_host->expf(D * ie);

        osc_block(SF_BLK);
        if (s_model != M_NOISE) {
            const float Gn = lad_coef(s_fcb[0] * mod);
            ladder_run(&s_lad[0], s_tmp, SF_BLK, Gp[0], Gn);
            Gp[0] = Gn;
        } else {
            for (uint32_t i = 0; i < SF_BLK; i++) s_sum[i] = 0.0f;
            for (uint32_t l = 0; l < nl; l++) {
                const float Gn = lad_coef(s_fcb[l] * mod * ratio_c(det * 40.0f * sinp(5.3f * tm + 0.21f * (float)l)));
                ladder_run(&s_lad[l], s_tmp, SF_BLK, Gp[l], Gn);
                Gp[l] = Gn;
                for (uint32_t i = 0; i < SF_BLK; i++) s_sum[i] += s_tmp[i];
            }
            const float inv = 1.0f / g_host->sqrtf((float)nl);
            for (uint32_t i = 0; i < SF_BLK; i++) s_tmp[i] = s_sum[i] * inv;
        }
        s_lfo += pwmStep; if (s_lfo >= 1.0f) s_lfo -= 1.0f;

        // decimate by two: slide the history, take 16 centres
        for (uint32_t i = 0; i < 62u; i++) s_hist[i] = s_hist[i + SF_BLK];
        for (uint32_t i = 0; i < SF_BLK; i++) s_hist[62u + i] = s_tmp[i];
        const float q0 = (float)(outq < 0 ? 0 : outq) * g_dt;
        const float a0 = amp_at(q0), a1 = amp_at(q0 + 16.0f * g_dt);
        for (uint32_t j = 0; j < 16u; j++) {
            const uint32_t c = 32u + 2u * j;
            float y = s_hb[0] * s_hist[c];
            for (uint32_t m = 0; m < 16u; m++) y += s_hb[1 + m] * (s_hist[c - 2u * m - 1u] + s_hist[c + 2u * m + 1u]);
            if (outq >= 0 && outq < Ni) s_buf[outq] = y * (a0 + (a1 - a0) * (float)j * (1.0f / 16.0f));
            outq++;
        }
    }

    // the Organ's key click: a 2 ms burst of highpassed noise at the start
    if (s_model == M_ORGAN) {
        float prev = 0.0f;
        const float tc = 1.0f / (0.0015f * g_fs);
        float e = 1.0f;
        for (uint32_t i = 0; i < N && e > 0.002f; i++) {
            const float nz = rnd_s();
            s_buf[i] += 0.5f * e * (nz - prev);
            prev = nz; e *= 1.0f - tc;
        }
    }
    // the Hoover's chorus: one slowly moving tap, summed with the dry
    if (s_model == M_HOOVER) {
        for (uint32_t i = 0; i < SF_RING; i++) s_ring[i] = 0.0f;
        for (uint32_t i = 0; i < N; i++) {
            const float x = s_buf[i];
            s_ring[i & (SF_RING - 1u)] = x;
            const float d = (0.011f + 0.004f * sinp(0.6f * (float)i * g_dt)) * g_fs;
            const uint32_t di = (uint32_t)d;
            const float fr = d - (float)di;
            const float a = s_ring[(i - di) & (SF_RING - 1u)], b2 = s_ring[(i - di - 1u) & (SF_RING - 1u)];
            s_buf[i] = x + 0.8f * (a + fr * (b2 - a));
        }
    }
    // a 6 Hz DC filter, the peak
    const float r = 1.0f - 2.0f * SF_PI * 6.0f * g_dt;
    float x1 = 0.0f, y1 = 0.0f, pk = 1e-9f;
    for (uint32_t i = 0; i < N; i++) {
        const float y = s_buf[i] - x1 + r * y1;
        x1 = s_buf[i]; y1 = y; s_buf[i] = y;
        const float a = g_host->fabsf(y);
        if (a > pk) pk = a;
    }
    float mean = 0.0f;                // slow content leaves a little DC over the whole note: take it out, ramped in over 2 ms
    for (uint32_t i = 0; i < N; i++) mean += s_buf[i];
    mean /= (float)N;
    const float ramp = 1.0f / (0.002f * g_fs);
    pk = 1e-9f;
    for (uint32_t i = 0; i < N; i++) {
        const float w = (float)i * ramp;
        s_buf[i] -= mean * (w < 1.0f ? w : 1.0f);
        const float a = g_host->fabsf(s_buf[i]);
        if (a > pk) pk = a;
    }
    const float gain = PEAK_OUT * 32767.0f / pk;
    uint32_t fade = (uint32_t)(FADE_MS * 0.001f * g_fs);
    if (fade > N) fade = N;
    for (uint32_t i = 0; i < N; i++) {
        float g = gain;
        if (i + fade >= N) g *= (float)(N - i) * (1.0f / (float)(fade + 1u));
        s_buf[i] *= g;
    }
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
