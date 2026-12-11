// SPDX-License-Identifier: MIT
//
// A track3r-os file of its own: not taken or rebuilt from any other source.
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
// The drum voices of Drum Forge (and of Break Forge, which plays them in a pattern). One header both plugins include: it lives in
// modules/ptfx/ itself, not in a plugin folder, so that the folder-per-plugin checks of the pack still see only plugins.
//
// A voice renders ONE hit of an FdHit into a zeroed float buffer, at a level that is about right against the other voices (a kick
// near 1, a hat near 0.3); the plugin scales the whole result. Everything here is offline float work: a hit is made in one go, the
// plugin hands it out in blocks. Per frame the heaviest voice (Cymbal: six PolyBLEP squares, three zero-delay filters, a drive) is
// about 150 float operations plus one host tanhf; the room is about 45 more. A 2 s hit is 88,200 frames, so about 17 M operations.
//
// The recipes are the classic analogue ones (a swept sine for kick and tom; noise through a band-pass for snare, clap and shaker;
// six squares of unrelated pitch through band-passes and a high-pass for the metal voices), built with PolyBLEP oscillators and
// zero-delay state-variable filters, so nothing aliases and nothing depends on the sample rate being 44.1 kHz.

#ifndef FORGE_DRUMS_H_
#define FORGE_DRUMS_H_

#include "tracker_plugin.h"

// The packer builds at -O3, which unrolls and inlines these voices to 25 KB (17 KB at -O2); the work is offline, so size is what counts (32 KiB limit, and
// Break Forge carries the same voices).
#pragma GCC optimize ("O2", "no-tree-loop-distribute-patterns")

#define FD_PI     3.14159265359f
#define FD_TWO_PI  6.28318530718f
#define FD_MAXLEN  88200u

enum { FD_KICK, FD_KICK_HARD, FD_SNARE, FD_SNARE_RIM, FD_CLAP, FD_RIMSHOT, FD_HAT_CLOSE, FD_HAT_OPEN, FD_CYMBAL, FD_RIDE,
       FD_TOM, FD_CONGA, FD_COWBELL, FD_CLAVE, FD_SHAKER, FD_ZAP, FD_TYPES };

// One hit. The knobs are 0..1 (Tune is the factor 2^(st/12), Decay the factor 0.25..4).
typedef struct {
    uint32_t type;
    float m, decay, tone, punch, bend, snap, body, color, drive;
} FdHit;

static const PtfxHostApi* g_host = 0;
static float    g_fs = 44100.0f, g_dt = 1.0f / 44100.0f;
static uint32_t g_rng = 1;

static void fd_init(const PtfxHostApi* host) {
    g_host = host;
    g_fs = host->sample_rate != 0u ? (float)host->sample_rate : 44100.0f;
    g_dt = 1.0f / g_fs;
}

static void fd_seed(uint32_t seed) { g_rng = (seed + 1u) * 2654435761u | 1u; }

static inline float fd_noise(void) {  // white, -1..1
    g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5;
    return (float)(int32_t)g_rng * (1.0f / 2147483648.0f);
}

static inline float fd_clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
// One pole per sample for a time constant tau (s): x *= fd_coef(tau) each frame.
static inline float fd_coef(float tau) { return g_host->expf(-g_dt / (tau > 1e-5f ? tau : 1e-5f)); }
static inline float fd_sin(float turns) { return g_host->sinf(FD_TWO_PI * turns); }
// 0..1 to 3 ms .. 120 ms, exponentially: the time of a pitch envelope.
static inline float fd_bend(float b) { return 0.003f * g_host->powf(40.0f, b); }

// ---- zero-delay state-variable filter (Zavalishin's TPT form), one per use ----
typedef struct { float a1, a2, a3, k, ic1, ic2; } FdSvf;
static void fd_svf(FdSvf* s, float fc, float q) {
    fc = fd_clamp(fc, 20.0f, 0.46f * g_fs);
    const float g = g_host->tanf(FD_PI * fc * g_dt);
    s->k = 1.0f / q;
    s->a1 = 1.0f / (1.0f + g * (g + s->k));
    s->a2 = g * s->a1;
    s->a3 = g * s->a2;
    s->ic1 = 0.0f; s->ic2 = 0.0f;
}
// lp, bp (peak gain 1) and hp of x.
static inline void fd_svf_run(FdSvf* s, float x, float* lp, float* bp, float* hp) {
    const float v3 = x - s->ic2;
    const float v1 = s->a1 * s->ic1 + s->a2 * v3;
    const float v2 = s->ic2 + s->a2 * s->ic1 + s->a3 * v3;
    s->ic1 = 2.0f * v1 - s->ic1;
    s->ic2 = 2.0f * v2 - s->ic2;
    *lp = v2;
    *bp = s->k * v1;
    *hp = x - s->k * v1 - v2;
}

// ---- PolyBLEP square, phase in turns ----
static inline float fd_blep(float t, float dt) {
    if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
    if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
    return 0.0f;
}
static inline float fd_square(float p, float dt) {
    float q = p + 0.5f;
    if (q >= 1.0f) q -= 1.0f;
    return (p < 0.5f ? 1.0f : -1.0f) + fd_blep(p, dt) - fd_blep(q, dt);
}

// A damped sine, from an impulse: y' = 2 r cos(w) y - r^2 y_prev. Used for the wooden and rim voices.
typedef struct { float c, r2, g, y1, y2; } FdRes;
static void fd_res(FdRes* r, float f, float tau) {
    const float rr = g_host->expf(-g_dt / tau);
    r->c = 2.0f * rr * g_host->cosf(FD_TWO_PI * f * g_dt);
    r->r2 = rr * rr;
    r->g = g_host->sinf(FD_TWO_PI * f * g_dt);  // an impulse then gives a sine of peak about 1
    r->y1 = 0.0f; r->y2 = 0.0f;
}
static inline float fd_res_run(FdRes* r, float x) {
    const float y = r->c * r->y1 - r->r2 * r->y2 + r->g * x;
    r->y2 = r->y1; r->y1 = y;
    return y;
}

// ---- the voices ----

static void fd_kick(const FdHit* h, float* o, uint32_t n) {
    const int hard = h->type == FD_KICK_HARD;
    const float f0 = (hard ? 56.0f : 50.0f) * h->m;
    const float a = (hard ? 4.5f : 7.0f) * h->punch;
    const float b = (hard ? 1.6f : 0.8f) * (0.4f + h->punch);
    const float cp = fd_coef(fd_bend(h->bend) * (hard ? 0.55f : 1.0f)), cb = fd_coef(0.0015f), cc = fd_coef(0.0006f);
    const float tau = (hard ? 0.06f : 0.09f) * h->decay;
    const float ca = fd_coef(tau), cs = fd_coef(tau * 1.4f);
    const uint32_t hold = (uint32_t)(0.004f * g_fs);
    const float fsub = fd_clamp(0.5f * f0, 32.0f, 400.0f);
    const float lsub = 0.6f * h->body * h->body, k = 1.0f + 4.0f * h->color;
    const float kinv = 1.0f / g_host->tanhf(k);
    const float lclick = h->snap * (hard ? 1.6f : 1.1f);
    const float fcl = 1400.0f + 1800.0f * h->punch;
    const uint32_t cyc = (uint32_t)(g_fs / fcl);
    FdSvf bp; fd_svf(&bp, 3200.0f, 0.8f);
    float ep = 1.0f, eb = 1.0f, ea = 1.0f, es = 1.0f, ec = 1.0f, ph = 0.0f, ps = 0.0f, lp, bpo, hp;
    for (uint32_t i = 0; i < n; i++) {
        const float f = f0 * (1.0f + a * ep + b * eb);
        ph += f * g_dt; if (ph >= 1.0f) ph -= 1.0f;
        float s;
        if (hard) {
            const float t = ph < 0.25f ? 4.0f * ph : (ph < 0.75f ? 2.0f - 4.0f * ph : 4.0f * ph - 4.0f);
            s = g_host->tanhf((2.5f + 4.0f * h->color) * t) * (1.0f / 0.99f);
        } else {
            s = fd_sin(ph);
            if (h->color > 0.0f) {
                const float w = g_host->tanhf(k * s) * kinv;
                s += h->color * (w - s) + 0.3f * h->color * fd_sin(2.0f * ph);
            }
        }
        float v = s * ea;
        ps += fsub * g_dt; if (ps >= 1.0f) ps -= 1.0f;
        v += lsub * es * fd_sin(ps);
        fd_svf_run(&bp, fd_noise(), &lp, &bpo, &hp);
        v += lclick * ec * 1.4f * bpo;
        if (i < cyc) v += lclick * 0.6f * fd_sin((float)i * (1.0f / (float)cyc)) * (0.5f - 0.5f * fd_sin(((float)i + 0.5f) * (0.5f / (float)cyc) + 0.25f));
        o[i] += v;
        ep *= cp; eb *= cb; ec *= cc;
        if (i >= hold) { ea *= ca; es *= cs; }
    }
}

// The two shell modes and the noise wires of the snare; the rim version adds the rimshot's two resonators and a shorter, brighter noise.
static void fd_snare(const FdHit* h, float* o, uint32_t n) {
    const int rim = h->type == FD_SNARE_RIM;
    const float f1 = 180.0f * h->m * (rim ? 1.25f : 1.0f), f2 = f1 * (1.83f + 0.8f * h->color);
    const float cd = fd_coef(fd_bend(h->bend));
    const float tt = (rim ? 0.030f : 0.052f) * h->decay;
    const float c1 = fd_coef(tt), c2 = fd_coef(tt * 0.7f);
    const float tn = (rim ? 0.060f : 0.095f) * h->decay;
    const float cn = fd_coef(tn), cs = fd_coef(0.0035f);
    const float fc = (2200.0f + 3400.0f * h->tone) * (rim ? 1.3f : 1.0f);
    const float lt = 0.7f + 1.6f * h->body, ln = 1.9f - 1.0f * h->body;
    const float lsnap = 0.4f + 1.4f * h->snap;
    FdSvf bp; fd_svf(&bp, fc, 0.9f);
    FdRes r1, r2;
    fd_res(&r1, 480.0f * h->m, 0.012f); fd_res(&r2, 1700.0f * h->m, 0.006f);
    float p1 = 0.0f, p2 = 0.0f, ed = 1.0f, e1 = 1.0f, e2 = 1.0f, en = 1.0f, es = 1.0f, lp, bpo, hp;
    for (uint32_t i = 0; i < n; i++) {
        const float dp = 1.0f + 0.6f * h->punch * ed;
        p1 += f1 * dp * g_dt; if (p1 >= 1.0f) p1 -= 1.0f;
        p2 += f2 * dp * g_dt; if (p2 >= 1.0f) p2 -= 1.0f;
        float v = lt * (e1 * fd_sin(p1) + 0.6f * e2 * fd_sin(p2));
        fd_svf_run(&bp, fd_noise(), &lp, &bpo, &hp);
        v += ln * (en + lsnap * es) * (bpo + 0.06f * hp);
        if (rim) v += 0.9f * h->punch * (fd_res_run(&r1, i == 0 ? 0.08f : 0.0f) + 0.8f * fd_res_run(&r2, i == 0 ? 0.08f : 0.0f));
        o[i] += v * 0.6f;
        ed *= cd; e1 *= c1; e2 *= c2; en *= cn; es *= cs;
    }
}

// Noise through a band-pass, in 3 to 5 quick bursts and then a tail.
static void fd_clap(const FdHit* h, float* o, uint32_t n) {
    const uint32_t nb = 3u + (uint32_t)(h->color * 2.99f);
    const float gap = (0.008f + 0.006f * h->color) * g_fs;
    float at[6];
    float t = 0.0f;
    for (uint32_t k = 0; k <= nb; k++) {
        at[k] = t;
        t += gap * (1.0f + 0.45f * h->snap * fd_noise());
    }
    const float cb = fd_coef(0.31f * fd_bend(h->bend)), ct = fd_coef(0.045f * h->decay);  // Bend: how long a burst rings
    FdSvf bp, bp2, bp3; fd_svf(&bp, (700.0f + 1800.0f * h->tone) * h->m, 2.0f); fd_svf(&bp2, (1500.0f + 3500.0f * h->tone) * h->m, 1.5f);
    fd_svf(&bp3, 450.0f * h->m, 1.2f);
    const float lb = 0.35f + 0.8f * h->punch, lbody = 1.6f * h->body;  // Punch: the bursts against the tail; Body: a low band under it
    float e[6] = { 0, 0, 0, 0, 0, 0 };
    uint32_t next = 0;
    float lp, bpo, bpo2, bpo3, hp;
    for (uint32_t i = 0; i < n; i++) {
        while (next <= nb && (float)i >= at[next]) {  // a burst starts: the last one is the tail
            e[next] = next == nb ? 1.0f : lb * (1.0f + 0.33f * fd_noise());
            next++;
        }
        float env = 0.0f;
        for (uint32_t k = 0; k < next; k++) {
            env += e[k];
            e[k] *= k == nb ? ct : cb;
        }
        const float x = fd_noise();
        fd_svf_run(&bp, x, &lp, &bpo, &hp);
        fd_svf_run(&bp2, x, &lp, &bpo2, &hp);
        fd_svf_run(&bp3, x, &lp, &bpo3, &hp);
        o[i] += env * (1.5f * bpo + 0.5f * h->snap * bpo2 + lbody * bpo3);
    }
}

// An impulse into high-Q resonators: the rimshot (480 Hz and 1.7 kHz) and the clave (about 2.5 kHz).
static void fd_wood(const FdHit* h, float* o, uint32_t n) {
    const int clave = h->type == FD_CLAVE;
    FdRes r[3];
    const float d = h->decay;
    if (clave) {
        fd_res(&r[0], 2500.0f * h->m, 0.022f * d); fd_res(&r[1], 2500.0f * 2.62f * (0.75f + 0.83f * h->bend) * h->m, 0.008f * d); fd_res(&r[2], 1000.0f * h->m, 0.010f * d);
    } else {
        fd_res(&r[0], 480.0f * h->m, 0.020f * d); fd_res(&r[1], 1700.0f * (0.75f + 0.83f * h->bend) * h->m, 0.014f * d); fd_res(&r[2], 3300.0f * (1.0f + 0.6f * h->color) * h->m, 0.005f * d);
    }
    const float g0 = clave ? 1.0f : 0.15f + 0.7f * h->body, g1 = clave ? 0.55f + 0.5f * h->color : 1.1f, g2 = clave ? 0.3f * h->body : 0.3f + 0.9f * h->snap;
    const float wide = (0.12f + 0.5f * (1.0f - h->tone)) * (1.4f - 0.8f * h->punch) * 0.001f * g_fs;  // exciter width, frames
    const float ce = fd_coef(0.0004f);
    float en = 1.0f, ly = 0.0f;
    for (uint32_t i = 0; i < n; i++) {
        float x = 0.0f;
        if ((float)i < wide) x = 0.5f - 0.5f * fd_sin(((float)i + 0.5f) / wide + 0.25f);
        const float nz = h->snap * 0.4f * fd_noise() * en;
        x = (x + nz) * (0.7f + 0.9f * h->punch);
        ly += 0.35f * (x - ly);
        const float xx = h->tone > 0.5f ? x : ly;
        o[i] += g0 * fd_res_run(&r[0], xx) * 0.07f + g1 * fd_res_run(&r[1], xx) * 0.07f + g2 * fd_res_run(&r[2], xx) * 0.07f;
        en *= ce;
    }
}

static const float kMetal[6] = { 205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f };

// Hat Close, Hat Open, Cymbal, Ride: six PolyBLEP squares of unrelated pitch (the classic analogue set), a band-pass at about 3.4 kHz and one at
// 7.1 kHz, a high-pass whose corner is Tone, and high-passed noise (Snap). Color crossfades the squares to three ring-modulated pairs.
static void fd_metal(const FdHit* h, float* o, uint32_t n) {
    const uint32_t kind = h->type;
    const float base = kind == FD_CYMBAL ? 0.86f : (kind == FD_RIDE ? 1.18f : 1.0f);
    float inc[6], ph[6];
    for (uint32_t i = 0; i < 6; i++) { inc[i] = kMetal[i] * base * h->m * g_dt; ph[i] = (float)i * 0.137f; }
    float thi, tlo;  // decay time constants (s) of the high band and the low band
    switch (kind) {
    case FD_HAT_CLOSE: thi = 0.0085f * h->decay; tlo = 0.8f * thi; break;
    case FD_HAT_OPEN:  thi = 0.075f * h->decay;  tlo = 0.6f * thi; break;
    case FD_CYMBAL:    thi = 0.19f * h->decay;   tlo = 0.22f * thi; break;
    default:           thi = 0.13f * h->decay;   tlo = 0.30f * thi; break;
    }
    const float chi = fd_coef(thi), clo = fd_coef(tlo), cpu = fd_coef(0.15f * fd_bend(h->bend));
    const float c2 = fd_coef(thi * 2.4f);  // the slow shoulder of the high band
    const float hpc = 5000.0f * g_host->powf(2.0f, h->tone);
    FdSvf b1, b2, hpf, nhp, lpf;
    fd_svf(&b1, 3440.0f, 2.2f); fd_svf(&b2, 7100.0f, 2.0f); fd_svf(&hpf, hpc, 0.75f); fd_svf(&nhp, 8500.0f, 0.8f); fd_svf(&lpf, 12500.0f, 0.7f);
    const float cm = h->color, sq = 1.0f - 0.35f * cm;
    const float lsn = h->snap * (kind == FD_HAT_CLOSE ? 0.9f : 0.5f);
    const float lpu = 3.0f * h->punch;
    float ph1 = 0.0f, ph2 = 0.0f;
    const float fb = 820.0f * h->m;
    const float cbell = fd_coef(0.30f * h->decay), cclick = fd_coef(0.002f);
    float eh = 1.0f, es = 1.0f, el = 1.0f, ep = 1.0f, eb = 1.0f, ek = 1.0f;
    float lp, bp, hp;
    for (uint32_t i = 0; i < n; i++) {
        float s[6];
        for (uint32_t k = 0; k < 6; k++) {
            s[k] = fd_square(ph[k], inc[k]);
            ph[k] += inc[k]; if (ph[k] >= 1.0f) ph[k] -= 1.0f;
        }
        const float sum = (s[0] + s[1] + s[2] + s[3] + s[4] + s[5]) * (1.0f / 6.0f);
        const float ring = (s[0] * s[1] + s[2] * s[3] + s[4] * s[5]) * (1.0f / 3.0f);
        const float x = sq * (sum + cm * (ring - sum));
        float xl, xh;
        fd_svf_run(&b1, x, &lp, &xl, &hp);
        fd_svf_run(&b2, x, &lp, &xh, &hp);
        fd_svf_run(&hpf, x, &lp, &bp, &hp);
        float nz = 0.0f;
        if (lsn > 0.0f) { fd_svf_run(&nhp, fd_noise(), &lp, &nz, &bp); nz *= lsn; }
        const float env_h = 0.75f * eh + 0.25f * es;
        float hi = env_h * (0.6f * hp + 0.9f * xh + nz) + (0.3f + 1.0f * h->body) * el * xl;
        fd_svf_run(&lpf, hi, &hi, &bp, &lp);
        float v = (1.0f + lpu * ep) * hi;
        if (kind == FD_RIDE) {  // the bell: two inharmonic partials, and the click of the stick
            ph1 += fb * g_dt; if (ph1 >= 1.0f) ph1 -= 1.0f;
            ph2 += fb * 2.76f * g_dt; if (ph2 >= 1.0f) ph2 -= 1.0f;
            v += h->body * 0.09f * eb * (fd_sin(ph1) + 0.5f * fd_sin(ph2));
            v += 0.8f * h->punch * ek * fd_noise();
            eb *= cbell; ek *= cclick;
        }
        if (kind == FD_CYMBAL) v *= 1.0f - 0.9f * (i < 130u ? (float)(130u - i) * (1.0f / 130.0f) : 0.0f);  // a 3 ms swell
        o[i] += v * 0.65f;
        eh *= chi; es *= c2; el *= clo; ep *= cpu;
    }
}

static void fd_tom(const FdHit* h, float* o, uint32_t n) {
    const int conga = h->type == FD_CONGA;
    const float f0 = (conga ? 260.0f : 100.0f) * h->m;
    const float a = conga ? 0.9f * h->punch : 7.0f * h->punch * h->punch;
    const float cp = fd_coef(fd_bend(h->bend) * (conga ? 0.7f : 2.0f));
    const float ca = fd_coef((conga ? 0.06f : 0.10f) * h->decay), c2 = fd_coef((conga ? 0.03f : 0.05f) * h->decay);
    const float cn = fd_coef(conga ? 0.004f : 0.030f);
    const float lnoise = conga ? 0.9f * h->snap : (0.7f - 0.5f * h->body) * (0.3f + h->snap);
    const float l2 = conga ? 0.35f * (0.4f + h->body) : 0.18f * (0.3f + h->body);
    FdSvf nz; fd_svf(&nz, conga ? 1900.0f + 3000.0f * h->tone : 500.0f + 1500.0f * h->tone, conga ? 1.2f : 0.7f);
    FdSvf out; fd_svf(&out, 600.0f * g_host->powf(40.0f, h->tone), 0.7f);
    const float k = 1.0f + 3.0f * h->color, kinv = 1.0f / g_host->tanhf(k);
    float ep = 1.0f, ea = 1.0f, e2 = 1.0f, en = 1.0f, p1 = 0.0f, p2 = 0.0f, lp, bp, hp;
    for (uint32_t i = 0; i < n; i++) {
        const float f = f0 * (1.0f + a * ep);
        p1 += f * g_dt; if (p1 >= 1.0f) p1 -= 1.0f;
        p2 += f * (conga ? 1.62f : 1.52f) * g_dt; if (p2 >= 1.0f) p2 -= 1.0f;
        float s = fd_sin(p1);
        if (h->color > 0.0f) s += h->color * (g_host->tanhf(k * s) * kinv - s);
        float v = s * ea + l2 * e2 * fd_sin(p2);
        fd_svf_run(&nz, fd_noise(), &lp, &bp, &hp);
        v += lnoise * en * (conga ? 2.0f * bp : 2.4f * lp);
        o[i] += v * 0.8f;
        ep *= cp; ea *= ca; e2 *= c2; en *= cn;
    }
    // Tone is the output low-pass here (the voice itself is dull).
    for (uint32_t i = 0; i < n; i++) { fd_svf_run(&out, o[i], &lp, &bp, &hp); o[i] = lp; }
}

static void fd_cowbell(const FdHit* h, float* o, uint32_t n) {
    const float f1 = 540.0f * h->m, f2 = 800.0f * h->m * (1.0f + 0.45f * h->color);
    const float d1 = f1 * g_dt, d2 = f2 * g_dt;
    const float c1 = fd_coef(1.2f * fd_bend(h->bend)), c2 = fd_coef(0.06f * h->decay), cc = fd_coef(0.0015f);
    const float l2 = 0.25f + 0.6f * h->body;
    FdSvf bp; fd_svf(&bp, 1500.0f + 2400.0f * h->tone, 1.3f);
    float p1 = 0.0f, p2 = 0.0f, e1 = 1.0f, e2 = 1.0f, ec = 1.0f, lp, b, hp;
    for (uint32_t i = 0; i < n; i++) {
        float x = fd_square(p1, d1) + fd_square(p2, d2);
        p1 += d1; if (p1 >= 1.0f) p1 -= 1.0f;
        p2 += d2; if (p2 >= 1.0f) p2 -= 1.0f;
        x += h->snap * 1.2f * ec * fd_noise();
        fd_svf_run(&bp, x, &lp, &b, &hp);
        o[i] += (0.8f * e1 + l2 * e2) * (1.0f + 1.5f * h->punch * ec) * b * 0.7f;
        e1 *= c1; e2 *= c2; ec *= cc;
    }
}

static void fd_shaker(const FdHit* h, float* o, uint32_t n) {
    const float swell = 3.9f * fd_bend(h->bend) * (1.0f - 0.8f * h->snap) * g_fs;
    const float ct = fd_coef(0.004f);
    const float ca = fd_coef(0.05f * h->decay), cg = fd_coef(0.0007f);
    FdSvf bp; fd_svf(&bp, (5000.0f + 4000.0f * h->tone) * h->m, 1.1f);
    float ea = 1.0f, eg = 0.0f, et = 1.0f, lp, b, hp;
    const float rate = (200.0f + 900.0f * h->body) * g_dt;  // beads a second, as a chance a frame
    for (uint32_t i = 0; i < n; i++) {
        if ((fd_noise() * 0.5f + 0.5f) < rate) eg += 0.6f + 0.4f * (fd_noise() * 0.5f + 0.5f);
        const float up = (float)i < swell ? (float)i / swell : 1.0f;
        const float env = (up * up * (3.0f - 2.0f * up) + 1.2f * h->punch * et) * ea;  // Punch: a tick at the start
        fd_svf_run(&bp, fd_noise(), &lp, &b, &hp);
        o[i] += env * (1.0f + h->color * (4.0f * eg - 1.0f)) * (1.2f * b + 0.5f * hp) * 0.5f;
        ea *= ca; eg *= cg; et *= ct;
    }
}

static void fd_zap(const FdHit* h, float* o, uint32_t n) {
    const float fend = 40.0f * h->m, fstart = fd_clamp(500.0f * g_host->powf(16.0f, h->punch), fend, 0.45f * g_fs);
    const float lr = g_host->logf(fstart / fend);
    const float cp = fd_coef(0.018f * g_host->powf(12.0f, h->bend));
    const float ca = fd_coef(0.09f * h->decay), idx = 7.0f * h->color;
    const float hold = 0.01f * g_fs;
    const float ce = fd_coef(0.004f), lsub = 0.7f * h->body;
    float ep = 1.0f, ea = 1.0f, ec = 1.0f, p = 0.0f, pm = 0.0f, ps = 0.0f;
    for (uint32_t i = 0; i < n; i++) {
        const float f = fend * g_host->expf(lr * ep);
        p += f * g_dt; if (p >= 1.0f) p -= 1.0f;
        pm += f * 1.414f * g_dt; if (pm >= 1.0f) pm -= 1.0f;
        float v = fd_sin(p + (idx > 0.0f ? idx * ep * 0.3f * fd_sin(pm) : 0.0f));
        if (lsub > 0.0f) { ps += 0.5f * f * g_dt; if (ps >= 1.0f) ps -= 1.0f; v += lsub * fd_sin(ps); }  // Body: the octave below
        o[i] += (v + 1.2f * h->snap * ec * fd_noise()) * ea;  // Snap: a burst of noise at the start
        ep *= cp; ec *= ce;
        if ((float)i >= hold) ea *= ca;
    }
}

// An upper bound of the frames the dry hit needs: about 66 dB of decay of its slowest part. fd_trim cuts it to what is audible.
static uint32_t fd_frames(const FdHit* h) {
    const float d = h->decay;
    float t;
    switch (h->type) {
    case FD_KICK: t = 0.09f * 1.4f * d + 0.03f; break;
    case FD_KICK_HARD: t = 0.06f * 1.4f * d + 0.03f; break;
    case FD_SNARE: t = 0.125f * d + 0.02f; break;
    case FD_SNARE_RIM: t = 0.075f * d + 0.02f; break;
    case FD_CLAP: t = 0.045f * d + 0.04f; break;
    case FD_RIMSHOT: case FD_CLAVE: t = 0.02f * d + 0.01f; break;
    case FD_HAT_CLOSE: t = 0.0085f * 2.4f * d; break;
    case FD_HAT_OPEN: t = 0.075f * 2.4f * d; break;
    case FD_CYMBAL: t = 0.19f * 2.4f * d; break;
    case FD_RIDE: t = 0.13f * 2.4f * d; break;
    case FD_TOM: t = 0.10f * d + 0.03f; break;
    case FD_CONGA: t = 0.06f * d + 0.02f; break;
    case FD_COWBELL: t = 0.06f * d + 0.02f; break;
    case FD_SHAKER: t = 0.05f * d + 0.04f; break;
    default: t = 0.16f * d + 0.02f; break;
    }
    t *= 7.6f;
    if (t < 0.02f) t = 0.02f;
    const uint32_t n = (uint32_t)(t * g_fs);
    return n > FD_MAXLEN ? FD_MAXLEN : n;
}

// The length of o[0..n) without its quiet end: the last frame above 66 dB under the peak, at least 64 frames.
static uint32_t fd_trim(const float* o, uint32_t n) {
    float pk = 0.0f;
    for (uint32_t i = 0; i < n; i++) { const float a = g_host->fabsf(o[i]); if (a > pk) pk = a; }
    const float th = pk * 0.0005f;
    while (n > 64u && g_host->fabsf(o[n - 1u]) < th) n--;
    return n;
}

// The dry hit, n frames (a zeroed buffer), the drive at the end. Types that have no Tone of their own get it as the output low-pass.
static void fd_render(const FdHit* h, float* o, uint32_t n) {
    switch (h->type) {
    case FD_KICK: case FD_KICK_HARD: fd_kick(h, o, n); break;
    case FD_SNARE: case FD_SNARE_RIM: fd_snare(h, o, n); break;
    case FD_CLAP: fd_clap(h, o, n); break;
    case FD_RIMSHOT: case FD_CLAVE: fd_wood(h, o, n); break;
    case FD_HAT_CLOSE: case FD_HAT_OPEN: case FD_CYMBAL: case FD_RIDE: fd_metal(h, o, n); break;
    case FD_TOM: case FD_CONGA: fd_tom(h, o, n); break;
    case FD_COWBELL: fd_cowbell(h, o, n); break;
    case FD_SHAKER: fd_shaker(h, o, n); break;
    default: fd_zap(h, o, n); break;
    }
    if (h->type == FD_KICK || h->type == FD_KICK_HARD || h->type == FD_ZAP) {  // Tone: the output low-pass of the tonal voices
        FdSvf lpf; fd_svf(&lpf, 500.0f * g_host->powf(40.0f, h->tone), 0.7f);
        float lp, bp, hp;
        for (uint32_t i = 0; i < n; i++) { fd_svf_run(&lpf, o[i], &lp, &bp, &hp); o[i] = lp; }
    }
    if (h->drive > 0.0f) {  // tanh, kept at the level it came with
        float pk = 1e-9f;
        for (uint32_t i = 0; i < n; i++) { const float a = g_host->fabsf(o[i]); if (a > pk) pk = a; }
        const float g = 1.0f + 9.0f * h->drive * h->drive * (h->type == FD_KICK_HARD ? 2.0f : 1.0f);
        const float k = pk / g_host->tanhf(g), gi = g / pk;
        for (uint32_t i = 0; i < n; i++) o[i] = k * g_host->tanhf(gi * o[i]);
    }
}

// ---- a small room: four damped combs and two all-passes (the Schroeder/Freeverb shape), 0.2 to 0.6 s long ----
#define FD_ROOM_FLOATS 13000u  // the memory fd_room needs: 4 combs and 2 all-passes (5934 floats at 44.1 kHz) at up to 96 kHz (x2.18)
static const uint16_t kComb[4] = { 1116, 1188, 1277, 1356 };
static const uint16_t kAllp[2] = { 556, 441 };

// buf holds the dry hit in its first `dry` frames and zeros up to `total`; the room is added in place. amount 0..1; mem: FD_ROOM_FLOATS floats.
static void fd_room(float* buf, uint32_t dry, uint32_t total, float amount, float* mem) {
    float sc = g_fs * (1.0f / 44100.0f);
    if (sc > 2.18f) sc = 2.18f;  // the delay lines never outgrow FD_ROOM_FLOATS, whatever rate the host runs at
    const float t60 = 0.2f + 0.4f * amount;
    float* cb[4]; float* ab[2];
    uint32_t cl[4], al[2], ci[4] = { 0, 0, 0, 0 }, ai[2] = { 0, 0 };
    float cg[4], st[4] = { 0, 0, 0, 0 };
    float* p = mem;
    for (uint32_t k = 0; k < 4; k++) {
        cl[k] = (uint32_t)((float)kComb[k] * sc); cb[k] = p; p += cl[k];
        cg[k] = g_host->expf(-6.9078f * (float)cl[k] * g_dt / t60);
    }
    for (uint32_t k = 0; k < 2; k++) { al[k] = (uint32_t)((float)kAllp[k] * sc); ab[k] = p; p += al[k]; }
    for (float* q = mem; q < p; q++) *q = 0.0f;
    const float damp = 0.28f, wet = 1.3f * amount;
    for (uint32_t i = 0; i < total; i++) {
        const float x = i < dry ? buf[i] * 0.5f : 0.0f;
        float r = 0.0f;
        for (uint32_t k = 0; k < 4; k++) {
            const float y = cb[k][ci[k]];
            st[k] = y + (st[k] - y) * damp;
            cb[k][ci[k]] = x + st[k] * cg[k];
            if (++ci[k] >= cl[k]) ci[k] = 0;
            r += y;
        }
        for (uint32_t k = 0; k < 2; k++) {
            const float y = ab[k][ai[k]];
            ab[k][ai[k]] = r + y * 0.5f;
            if (++ai[k] >= al[k]) ai[k] = 0;
            r = y - r;
        }
        buf[i] += wet * r;
    }
}

#endif  // FORGE_DRUMS_H_
