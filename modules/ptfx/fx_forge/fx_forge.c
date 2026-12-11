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
// FX Forge: transitions and one-shot effects (GENERATOR). Sixteen Types, each its own recipe: Riser and Downer (a detuned saw
// stack plus noise through a resonant low-pass, pitch, cutoff and tremolo rate moving together, the room growing), Noise Up and
// Noise Down (noise through two sweeping band-passes), Impact (a sub boom with a fast pitch drop, a noise crash, a long room),
// Sub Drop, Rev Crash (the Drum Forge cymbal, reversed), Laser (fast exponential saw sweeps through a resonant low-pass), Siren,
// Alarm, Computer (sample-and-hold FM bleeps), Glitch (bit-crushed bursts, stutters and gaps), Wind and Vinyl (seamless loops),
// Tape Stop and Bubbles. Length is the sound's length (at most 88,200 frames: 0.92 s at 96 kHz), Pitch moves every frequency,
// Range and Curve shape the sweep, Tone, Reso, Rate and Depth act on each Type as the manual says, Drive saturates, Room adds
// a small room (a send that grows with time on the Riser), Seed picks the random parts.
//
// The whole sound is made in the first call into the scratch memory and then handed out in blocks. The heaviest Types are a few
// hundred float operations per frame plus one host tanhf for the Drive: 88,200 frames stay near 0.5 s on the unit, a quarter of
// the 2 s a call may take. Everything that moves (a pitch, a cutoff) is set every 16 frames, not every frame, to spare the host's
// powf, expf and tanf. Wind and Vinyl are circular: their filters, the room and the DC filter first run over the end of the
// loop, so the state at frame 0 is the state after the last frame and the join has no seam.
//
// PTFX_NAME: FX Forge
// PTFX_AUTHOR: track3r-os
// PTFX_FLAGS: GENERATOR
// PTFX_SCRATCH: 404800

#include "../forge_drums.h"

#define PEAK_OUT   0.891f   // -1 dBFS
#define FADE_MS    5.0f
#define CR         16u      // frames between two updates of pitch, cutoff and gain

enum { T_RISER, T_DOWNER, T_NOISE_UP, T_NOISE_DOWN, T_IMPACT, T_SUB_DROP, T_REV_CRASH, T_LASER, T_SIREN, T_ALARM, T_COMPUTER,
       T_GLITCH, T_WIND, T_VINYL, T_TAPE_STOP, T_BUBBLES, T_COUNT };

const PluginParam PLUGIN_PARAMS[12] = {
    PTFX_PARAM_LIST ("Type",   0, "Riser|Downer|Noise Up|Noise Down|Impact|Sub Drop|Rev Crash|Laser|Siren|Alarm|Computer|Glitch|Wind|Vinyl|Tape Stop|Bubbles"),
    PTFX_PARAM_LIST ("Length", 3, "0.25 s|0.5 s|1 s|2 s"),
    PTFX_PARAM_INT  ("Pitch",  -24.0f, 24.0f, 0.0f, 1.0f, "st"),
    PTFX_PARAM_INT  ("Range",  0.0f, 100.0f, 60.0f, 1.0f, "%"),
    PTFX_PARAM_LIST ("Curve",  0, "Linear|Exp|Log|S"),
    PTFX_PARAM_INT  ("Tone",   0.0f, 100.0f, 50.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Reso",   0.0f, 100.0f, 40.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Rate",   0.0f, 100.0f, 40.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Depth",  0.0f, 100.0f, 50.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Drive",  0.0f, 100.0f, 20.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Room",   0.0f, 100.0f, 30.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Seed",   0.0f, 999.0f, 1.0f, 1.0f, "")
};

static float*   s_mem = 0;   // the room's delay lines, FD_ROOM_FLOATS
static float*   s_buf = 0;   // the sound, up to 88,200 floats (the largest buffer last, so that an overrun shows in the guard bytes)
static uint8_t  s_ok = 0, s_ready = 0;
static uint32_t s_len = 0, s_pos = 0;
static float    s_val[12];   // the knobs as given

// the knobs of the sound being made (0..1 unless noted)
static uint32_t s_n, s_curve;
static float    s_T, s_m, s_oct;   // seconds, the Pitch factor, the sweep range in octaves (0..6)
static float    k_tone, k_reso, k_rate, k_depth, k_drive, k_room;

static inline float ex2(float x) { return g_host->expf(x * 0.69314718f); }
static inline float rnd(void) { return 0.5f + 0.5f * fd_noise(); }
static inline float turns(float x) { return g_host->sinf(FD_TWO_PI * x); }   // sin of x turns
static inline float inc_of(float f) { f *= g_dt; return f > 0.45f ? 0.45f : f; }
static inline float tri(float u) { return u < 0.5f ? u + u : 2.0f - u - u; }
static inline float knob(uint32_t i) { return fd_clamp(s_val[i] * 0.01f, 0.0f, 1.0f); }

// The shape of a sweep in time, 0..1 to 0..1: Linear, Exp (the change comes late), Log (it comes early), S.
static float curve(float u) {
    u = fd_clamp(u, 0.0f, 1.0f);
    switch (s_curve) {
    case 1: return (g_host->expf(3.0f * u) - 1.0f) * (1.0f / 19.0855f);
    case 2: return (1.0f - g_host->expf(-3.0f * u)) * (1.0f / 0.950213f);
    case 3: return u * u * (3.0f - 2.0f * u);
    default: return u;
    }
}

// A filter whose coefficients move: fd_svf resets the state, this keeps it.
static void fx_svf(FdSvf* s, float fc, float q) {
    const float i1 = s->ic1, i2 = s->ic2;
    fd_svf(s, fc, q);
    s->ic1 = i1; s->ic2 = i2;
}
static inline float fx_saw(float p, float dt) { return 2.0f * p - 1.0f - fd_blep(p, dt); }
static inline void  fx_adv(float* p, float inc) { *p += inc; if (*p >= 1.0f) *p -= 1.0f; }

// A rotating phasor: sin and cos of a frequency that changes every block, no sinf per frame.
typedef struct { float re, im; } FxPh;
static inline float ph_step(FxPh* p, float c, float s) {
    const float r = p->re * c - p->im * s;
    p->im = p->re * s + p->im * c; p->re = r;
    return p->im;
}
static inline void ph_norm(FxPh* p) { const float g = 1.5f - 0.5f * (p->re * p->re + p->im * p->im); p->re *= g; p->im *= g; }

static inline uint32_t hsh(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return x;
}

// Linear gain ramp over one block: g moves to gt in CR frames.
#define BLOCK_END(s, n) ((s) + CR < (n) ? (s) + CR : (n))

// ---- Riser, Downer, Noise Up, Noise Down ----
// The saw stack (Riser, Downer) is four PolyBLEP saws a few cents apart plus noise through a resonant low-pass; the noise Types are noise through
// two band-passes an octave apart. Pitch, cutoff and tremolo rate move with the Curve; Tone is the cutoff the sweep reaches, Range the octaves it
// covers, Reso the Q. The Riser and Noise Up grow to full level, the Downer and Noise Down fade.
static void fx_rise(float* o, uint32_t n, int down, int noisy) {
    static const float kDet[4] = { 0.99195f, 0.99712f, 1.00348f, 1.00870f };
    float ph[4] = { 0.0f, 0.27f, 0.51f, 0.78f }, inc[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    const float top = (noisy ? s_m : 1.0f) * 3000.0f * g_host->powf(8.0f, k_tone), f0 = 110.0f * s_m;
    const float qq = noisy ? 1.0f + 24.0f * k_reso * k_reso : 0.6f + 6.0f * k_reso;
    FdSvf a, b;
    fd_svf(&a, 1000.0f, 1.0f); fd_svf(&b, 2000.0f, 1.0f);
    float gain = 0.0f, trp = rnd(), lp, bp, hp, lp2, bp2, hp2;
    int first = 1;
    for (uint32_t s = 0; s < n; s += CR) {
        const uint32_t e = BLOCK_END(s, n);
        const float u = ((float)s + 0.5f * (float)CR) / (float)n, pp = curve(u), q = down ? 1.0f - pp : pp;
        const float f = f0 * ex2(s_oct * q);
        const float fc = fd_clamp(top * ex2(-s_oct * (1.0f - q)), 80.0f, 0.4f * g_fs);
        fx_svf(&a, fc, qq);
        if (noisy) fx_svf(&b, fd_clamp(fc * 2.0f, 80.0f, 0.45f * g_fs), qq);
        for (uint32_t k = 0; k < 4u; k++) inc[k] = inc_of(f * kDet[k]);
        trp += (2.0f + 14.0f * k_rate) * (1.0f + 3.0f * q) * (float)CR * g_dt;
        if (trp >= 1.0f) trp -= 1.0f;
        const float dfade = u > 0.9f ? (1.0f - u) * 10.0f : 1.0f;   // the tremolo fades out over the last tenth: the Riser ends at full level
        const float trem = 1.0f - 0.7f * k_depth * dfade * (0.5f + 0.5f * turns(trp));
        const float lvl = down ? (1.0f - pp) * (1.0f - pp) : 0.2f + 0.8f * pp;
        const float gt = lvl * trem;
        if (first) { gain = gt; first = 0; }
        const float gs = (gt - gain) * (1.0f / (float)CR);
        for (uint32_t i = s; i < e; i++) {
            float v;
            if (noisy) {
                const float x = fd_noise();
                fd_svf_run(&a, x, &lp, &bp, &hp);
                fd_svf_run(&b, x, &lp2, &bp2, &hp2);
                v = bp + 0.6f * bp2;
            } else {
                float x = 0.0f;
                for (uint32_t k = 0; k < 4u; k++) { x += fx_saw(ph[k], inc[k]); fx_adv(&ph[k], inc[k]); }
                x = 0.25f * x + 0.5f * fd_noise();
                fd_svf_run(&a, x, &lp, &bp, &hp);
                v = lp;
            }
            o[i] = gain * v;
            gain += gs;
        }
    }
}

// ---- Impact ----
// A sub boom (a sine whose pitch falls from a few times its resting pitch with a 70 ms time constant, a touch of 2nd harmonic), a noise crash through
// a low-pass that falls (the sine starts at its crest, so the hit is at frame 0; the room sees only what is above 150 Hz and its send swells in from 0.15,
// so that it does not build up ahead of the hit). The Curve shapes the decay of the whole thing, Range the depth of the pitch drop, Tone the crash's brightness, Reso its
// resonance, Rate and Depth a wobble of the boom.
static void fx_impact(float* o, uint32_t n) {
    const float fend = g_host->fmaxf(36.0f * s_m, 20.0f), fst = fend * ex2(1.0f + 0.45f * s_oct);
    const float fchi = 1500.0f * ex2(5.0f * k_tone), qq = 0.6f + 3.0f * k_reso;
    FxPh ph = { 0.0f, 1.0f };   // starts at the crest of the sine: the hit is at frame 0
    FdSvf lp; float l, bp, hp;
    fd_svf(&lp, 1000.0f, 1.0f);
    float wp = rnd(), gs_ = 0.0f, ga = 0.0f, gn = 0.0f, gsn = 0.0f;
    int first = 1;
    for (uint32_t s = 0; s < n; s += CR) {
        const uint32_t e = BLOCK_END(s, n);
        const float u = (float)s / (float)n, t = (float)s * g_dt;
        const float env = g_host->expf(-5.5f * curve(u));
        const float f = fend + (fst - fend) * g_host->expf(-t * (1.0f / 0.07f));
        const float w = f * FD_TWO_PI * g_dt, c = g_host->cosf(w), sn = g_host->sinf(w);
        wp += (3.0f + 15.0f * k_rate) * (float)CR * g_dt;
        if (wp >= 1.0f) wp -= 1.0f;
        fx_svf(&lp, fd_clamp(fchi * g_host->expf(-4.0f * u) + 200.0f, 100.0f, 0.4f * g_fs), qq);
        const float at = env * (1.0f - 0.5f * k_depth * (0.5f + 0.5f * turns(wp)));
        const float nt = 0.6f * g_host->expf(-9.0f * u);
        const float hb = 0.8f * g_host->expf(-t * (1.0f / 0.12f));   // the knock: a 2nd harmonic (cos 2x, in phase at frame 0) that dies in 0.12 s
        if (first) { ga = at; gn = nt; first = 0; }
        gs_ = (at - ga) * (1.0f / (float)CR); gsn = (nt - gn) * (1.0f / (float)CR);
        for (uint32_t i = s; i < e; i++) {
            const float sv = ph_step(&ph, c, sn);
            fd_svf_run(&lp, fd_noise(), &l, &bp, &hp);
            o[i] = ga * (sv + hb * (sv * sv - ph.re * ph.re)) + gn * l;
            ga += gs_; gn += gsn;
        }
        ph_norm(&ph);
    }
}

// ---- Sub Drop ----
// A sine that falls from fend * 2^Range to 30 Hz (times Pitch) with the Curve, level 1 and a fade over the last third. Tone adds the 2nd and 3rd
// harmonics, Reso a detuned twin that beats against it, a touch of low noise rides with it; Rate and Depth are a tremolo.
static void fx_subdrop(float* o, uint32_t n) {
    const float fend = g_host->fmaxf(30.0f * s_m, 20.0f), fst = fend * ex2(s_oct);
    FxPh a = { 1.0f, 0.0f }, b = { 1.0f, 0.0f };
    float tp = rnd(), nz = 0.0f, ga = 0.0f, gs_ = 0.0f;
    int first = 1;
    for (uint32_t s = 0; s < n; s += CR) {
        const uint32_t e = BLOCK_END(s, n);
        const float u = ((float)s + 0.5f * (float)CR) / (float)n;
        const float f = g_host->fminf(fst * ex2(-s_oct * curve(u)), 0.2f * g_fs);
        const float w = f * FD_TWO_PI * g_dt, c = g_host->cosf(w), sn = g_host->sinf(w);
        const float w2 = w * 1.012f, c2 = g_host->cosf(w2), sn2 = g_host->sinf(w2);
        const float lc = fd_clamp(FD_TWO_PI * 3.0f * f * g_dt, 0.001f, 0.5f);
        tp += (1.0f + 11.0f * k_rate) * (float)CR * g_dt;
        if (tp >= 1.0f) tp -= 1.0f;
        const float fade = u < 0.66f ? 1.0f : 1.0f - (u - 0.66f) * (1.0f / 0.34f) * (u - 0.66f) * (1.0f / 0.34f);
        const float gt = fade * (1.0f - 0.5f * k_depth * (0.5f + 0.5f * turns(tp)));
        if (first) { ga = gt; first = 0; }
        gs_ = (gt - ga) * (1.0f / (float)CR);
        for (uint32_t i = s; i < e; i++) {
            const float sv = ph_step(&a, c, sn), s2 = ph_step(&b, c2, sn2);
            nz += lc * (fd_noise() - nz);
            const float h3 = sv * (3.0f - 4.0f * sv * sv);
            float x = sv + k_reso * 0.7f * s2 + k_tone * (0.5f * 2.0f * a.re * sv + 0.3f * h3) + 0.25f * nz;
            const float att = i < 132u ? (float)i * (1.0f / 132.0f) : 1.0f;   // a 3 ms start
            o[i] = ga * att * x;
            ga += gs_;
        }
        ph_norm(&a); ph_norm(&b);
    }
}

// ---- Rev Crash ----
// The Drum Forge cymbal (a long decay, so that the reversed swell is slow) rendered into the first nd frames and reversed, so that it swells to full level
// and stops; Range is the depth of an added swell in dB (0 to 60), the Curve shapes it in time. Pitch tunes the metal, Tone is the high-pass corner, Reso the body, Rate the hiss, Depth the burst at the cymbal's attack (which ends the swell).
static void fx_revcrash(float* o, uint32_t nd) {
    FdHit h;
    h.type = FD_CYMBAL;
    h.m = s_m;
    h.decay = fd_clamp(1.5f * (float)nd * g_dt, 0.05f, 4.0f);
    h.tone = k_tone; h.punch = k_depth; h.bend = 0.3f; h.snap = k_rate; h.body = k_reso; h.color = 0.3f; h.drive = 0.0f;
    fd_metal(&h, o, nd);
    const float depth = 60.0f * s_oct * (1.0f / 6.0f);   // the swell Range adds, in dB, shaped by the Curve
    for (uint32_t i = 0, j = nd - 1u; i < j; i++, j--) { const float t = o[i]; o[i] = o[j]; o[j] = t; }
    for (uint32_t s = 0; s < nd; s += CR) {
        const float g = g_host->expf(-0.115129f * depth * (1.0f - curve(((float)s + 0.5f * (float)CR) / (float)nd)));
        const uint32_t e = BLOCK_END(s, nd);
        for (uint32_t i = s; i < e; i++) o[i] *= g;
    }
}

// ---- Laser ----
// Zaps (Rate: from one to many in the Length, each at most 0.3 s): a PolyBLEP saw sweeps from 1.8 kHz down by Range octaves with the Curve through a resonant
// low-pass that follows it (Reso is its Q, Tone how far above the pitch it sits); Depth is a 60 Hz vibrato on the pitch.
static void fx_laser(float* o, uint32_t n) {
    const float per = 1.0f / (0.8f + 10.0f * k_rate * k_rate);
    int32_t k = (int32_t)(s_T / per + 0.5f);
    if (k < 1) k = 1;
    const uint32_t lz = n / (uint32_t)k;
    uint32_t ls = (uint32_t)(0.3f * g_fs);
    if (ls > lz) ls = lz;
    const float fhi = 1800.0f * s_m, qq = 0.6f + 14.0f * k_reso;
    float p = 0.0f, vp = rnd();
    FdSvf lp; float l, bp, hp;
    fd_svf(&lp, 3000.0f, 1.0f);
    for (int32_t z = 0; z < k; z++) {
        const uint32_t b0 = (uint32_t)z * lz;
        for (uint32_t s = 0; s < ls; s += CR) {
            const uint32_t e = s + CR < ls ? s + CR : ls;
            const float u = ((float)s + 0.5f * (float)CR) / (float)ls;
            vp += 60.0f * (float)CR * g_dt; if (vp >= 1.0f) vp -= 1.0f;
            const float f = fd_clamp(fhi * ex2(-s_oct * curve(u)) * (1.0f + 0.08f * k_depth * turns(vp)), 20.0f, 0.45f * g_fs);
            const float ic = inc_of(f);
            fx_svf(&lp, fd_clamp(f * (1.2f + 3.6f * k_tone), 50.0f, 0.45f * g_fs), qq);
            const float amp = g_host->powf(g_host->fmaxf(1.0f - u, 0.0f), 1.3f);
            for (uint32_t i = s; i < e; i++) {
                fd_svf_run(&lp, fx_saw(p, ic), &l, &bp, &hp);
                fx_adv(&p, ic);
                const float att = i < 44u ? (float)i * (1.0f / 44.0f) : 1.0f;
                o[b0 + i] = amp * att * l;
            }
        }
    }
}

// ---- Siren ----
// Two detuned (Depth) saws whose pitch follows a wail of Rate Hz, bent by the Curve (Linear is a triangle) and Range octaves wide, through a resonant
// low-pass that follows the pitch: Tone sets how far above it, Reso its Q. A 20 ms attack and a release over the last tenth.
static void fx_siren(float* o, uint32_t n) {
    const float f0 = 600.0f * s_m, octw = g_host->fminf(0.4f * s_oct, 2.4f);
    const float wr = 0.3f + 3.5f * k_rate, qq = 0.6f + 8.0f * k_reso;
    const float d2 = ex2(k_depth * 30.0f / 1200.0f), d1 = 1.0f / d2;
    float p1 = rnd(), p2 = rnd(), wp = rnd(), ga = 0.0f, gs_ = 0.0f, lp, bp, hp;
    FdSvf f; fd_svf(&f, 2000.0f, 1.0f);
    int first = 1;
    for (uint32_t s = 0; s < n; s += CR) {
        const uint32_t e = BLOCK_END(s, n);
        const float u = (float)s / (float)n;
        wp += wr * (float)CR * g_dt; if (wp >= 1.0f) wp -= 1.0f;
        const float fr = f0 * ex2(octw * (curve(tri(wp)) - 0.5f));
        const float i1 = inc_of(fr * d1), i2 = inc_of(fr * d2);
        fx_svf(&f, fd_clamp(fr * (1.5f + 7.0f * k_tone), 50.0f, 0.45f * g_fs), qq);
        float gt = u < 0.9f ? 1.0f : (1.0f - u) * 10.0f;
        const float at = (float)s * g_dt * 50.0f;
        if (at < 1.0f) gt *= at;
        if (first) { ga = gt; first = 0; }
        gs_ = (gt - ga) * (1.0f / (float)CR);
        for (uint32_t i = s; i < e; i++) {
            const float x = 0.5f * (fx_saw(p1, i1) + fx_saw(p2, i2));
            fx_adv(&p1, i1); fx_adv(&p2, i2);
            fd_svf_run(&f, x, &lp, &bp, &hp);
            o[i] = ga * lp;
            ga += gs_;
        }
    }
}

// ---- Alarm ----
// Two PolyBLEP squares a few cents apart that alternate between two pitches Rate times a second (the interval is a fifth of Range octaves) and are gated
// off for the last Depth*70 % of each beep. The pair climbs by a quarter of Range octaves over the Length along the Curve. Tone and Reso are the output low-pass.
static void fx_alarm(float* o, uint32_t n) {
    const float br = 1.5f + 10.0f * k_rate, on = 1.0f - 0.7f * k_depth, f1 = 700.0f * s_m;
    float p1 = rnd(), p2 = rnd(), ga = 0.0f, gs_ = 0.0f;
    const uint32_t par = rnd() < 0.5f ? 0u : 1u;
    int first = 1;
    for (uint32_t s = 0; s < n; s += CR) {
        const uint32_t e = BLOCK_END(s, n);
        const float bt = (float)s * g_dt * br, u = (float)s / (float)n;
        const uint32_t idx = (uint32_t)bt;
        const float fr = bt - (float)idx;
        const float f = f1 * ex2(0.25f * s_oct * curve(u)) * (((idx + par) & 1u) ? ex2(0.2f * s_oct) : 1.0f);
        const float i1 = inc_of(f), i2 = inc_of(f * 1.006f), gt = fr < on ? 1.0f : 0.0f;
        if (first) { ga = gt; first = 0; }
        gs_ = (gt - ga) * (1.0f / (float)CR);
        for (uint32_t i = s; i < e; i++) {
            o[i] = ga * 0.5f * (fd_square(p1, i1) + fd_square(p2, i2));
            fx_adv(&p1, i1); fx_adv(&p2, i2);
            ga += gs_;
        }
    }
}

// ---- Computer ----
// Sample and hold: every step (Rate steps a second, some held for two or three) draws a pitch from Range octaves (the Curve lifts the centre over the Length)
// and plays it as a two-operator FM bleep (Reso is the index) with a short decay, or rests (Depth is the chance that it plays). Tone is the output low-pass.
static void fx_computer(float* o, uint32_t n) {
    const float sr = 3.0f + 33.0f * k_rate, idx = 4.0f * k_reso, pg = 0.35f + 0.65f * k_depth;
    uint32_t pos = 0;
    while (pos < n) {
        const float rr = rnd(), vv = rnd(), lg = 0.5f + 0.5f * rnd(), gate = pos == 0u ? 0.0f : rnd();  // the first step always plays
        uint32_t len = (uint32_t)(g_fs / sr * (rr < 0.55f ? 1.0f : (rr < 0.85f ? 2.0f : 3.0f)));
        if (len < 16u) len = 16u;
        if (gate < pg) {
            const float f = fd_clamp(220.0f * s_m * ex2(0.7f * s_oct * vv + 0.3f * s_oct * curve((float)pos / (float)n)), 40.0f, 0.2f * g_fs);
            uint32_t lb = (uint32_t)((float)len * lg);
            if (lb < 8u) lb = 8u;
            if (pos + lb > n) lb = n - pos;
            const float dec = g_host->expf(-2.5f / (float)lb), ic = f * g_dt;
            float env = 1.0f, th = 0.0f;
            for (uint32_t j = 0; j < lb; j++) {
                th += ic; if (th >= 1.0f) th -= 1.0f;
                float a = env;
                if (j < 44u) a *= (float)j * (1.0f / 44.0f);
                if (lb - j < 132u) a *= (float)(lb - j) * (1.0f / 132.0f);
                o[pos + j] = a * g_host->sinf(FD_TWO_PI * th + idx * turns(2.0f * th));
                env *= dec;
            }
        }
        pos += len;
    }
}

// ---- Glitch ----
// Events of 20-80 ms (Rate: shorter and more of them): a gap, a stutter (the last slice of sound repeated two to six times) or a burst of a PolyBLEP square
// whose pitch is random and climbs along the Curve, optionally ring-modulated (Reso), then bit-reduced and sample-rate reduced (Depth). Tone is the output low-pass.
static void fx_glitch(float* o, uint32_t n) {
    const float lev = ex2(11.0f - 10.0f * k_depth);
    const uint32_t hold = 1u + (uint32_t)(k_depth * k_depth * 12.0f), efd = (uint32_t)(0.0003f * g_fs), eb = (uint32_t)(0.001f * g_fs);
    const float slmax = 80.0f - 60.0f * k_rate;
    uint32_t pos = 0;
    while (pos < n) {
        float ms = slmax * (0.5f + 0.5f * rnd());
        if (ms < 20.0f) ms = 20.0f;
        const uint32_t sl = (uint32_t)(ms * 0.001f * g_fs);
        const float r = pos == 0u ? 0.3f : rnd();  // it starts with a burst
        if (r < 0.25f) { pos += sl * (1u + (uint32_t)(rnd() * 2.0f)); continue; }
        if (r >= 0.62f && pos >= sl) {
            const uint32_t reps = 2u + (uint32_t)(rnd() * 5.0f), src = pos - sl;
            for (uint32_t k = 0; k < reps; k++) {
                for (uint32_t j = 0; j < sl; j++) {
                    const uint32_t d = pos + k * sl + j;
                    if (d >= n) break;
                    float g = 1.0f;
                    if (j < efd) g = (float)j / (float)efd; else if (sl - j <= efd) g = (float)(sl - j) / (float)(efd + 1u);
                    o[d] = o[src + j] * g;
                }
            }
            pos += reps * sl;
            continue;
        }
        const float f = fd_clamp(110.0f * s_m * ex2(rnd() * (1.0f + 0.4f * s_oct) + 0.4f * s_oct * curve((float)pos / (float)n)), 30.0f, 0.2f * g_fs);
        const float ic = inc_of(f), ir = inc_of(f * 1.41f);
        float p = rnd(), pr = rnd(), held = 0.0f;
        uint32_t c = 0;
        for (uint32_t j = 0; j < sl && pos + j < n; j++) {
            float x = fd_square(p, ic);
            fx_adv(&p, ic); fx_adv(&pr, ir);
            x *= 1.0f - k_reso + k_reso * fd_square(pr, ir);
            if (c == 0u) held = (float)(int32_t)(x * lev + (x < 0.0f ? -0.5f : 0.5f)) / lev;
            if (++c >= hold) c = 0;
            float a = 1.0f;
            if (j < eb) a = (float)j / (float)eb; else if (sl - j <= eb) a = (float)(sl - j) / (float)(eb + 1u);
            o[pos + j] = 0.5f * held * a;
        }
        pos += sl;
    }
}

// ---- Wind ----
// Noise through two resonant band-passes (the second 2.3 times higher) whose centre wanders with two slow sines that fit a whole number of times in the loop
// (Rate: how many), warped by the Curve (Exp: long calms and sharp peaks) and Range octaves wide; Depth gusts the level, Reso is the Q, Tone the centre.
// Circular: the filters first run over the end of the loop, so frame 0 follows the last frame.
static void fx_wind(float* o, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) o[i] = fd_noise();
    const uint32_t c1 = 1u + (uint32_t)(k_rate * 6.99f), c2 = 2u * c1 + 1u, c3 = c1 + 2u;
    const float p1 = rnd(), p2 = rnd(), p3 = rnd();
    const float base = 400.0f * s_m * ex2(2.0f * k_tone), qq = 1.2f + 25.0f * k_reso * k_reso;
    FdSvf a, b;
    fd_svf(&a, 1000.0f, 1.0f); fd_svf(&b, 2000.0f, 1.0f);
    const uint32_t i0 = 0;   // the pre-roll is the whole loop: a high Reso at a low Pitch rings for longer than any fixed lead-in
    float gain = 0.0f, lp, bp, hp, lp2, bp2, hp2;
    int first = 1;
    for (uint32_t pass = 0; pass < 2u; pass++) {
        for (uint32_t s = pass ? 0u : i0; s < n; s += CR) {
            const uint32_t e = BLOCK_END(s, n);
            const float u = (float)s / (float)n;
            const float l = 0.6f * turns((float)c1 * u + p1) + 0.4f * turns((float)c2 * u + p2);
            const float fc = fd_clamp(base * ex2(s_oct * (curve(0.5f + 0.5f * l) - 0.5f)), 60.0f, 0.4f * g_fs);
            fx_svf(&a, fc, qq); fx_svf(&b, fd_clamp(fc * 2.3f, 60.0f, 0.45f * g_fs), qq);
            const float gt = 1.0f - 0.85f * k_depth * (0.5f - 0.5f * turns((float)c3 * u + p3));
            if (first) { gain = gt; first = 0; }
            const float gs = (gt - gain) * (1.0f / (float)CR);
            for (uint32_t i = s; i < e; i++) {
                const float x = o[i];
                fd_svf_run(&a, x, &lp, &bp, &hp);
                fd_svf_run(&b, x, &lp2, &bp2, &hp2);
                if (pass) o[i] = gain * (bp + 0.5f * bp2);
                gain += gs;
            }
        }
    }
}

// ---- Vinyl ----
// Crackle (sparse random clicks, found by hashing the frame number, so that they are the same on every pass, through a resonator; Rate is the density, the Curve
// shapes its swell over the loop, Range the spread of their sizes, Reso how long they ring, Tone their pitch, a rare pop also thumps a low one) over a hum that
// fits whole cycles in the loop and a low-passed hiss (Depth is the level of both). Circular, like Wind.
static float hum(uint32_t hc, uint32_t j, uint32_t n) {
    const float t = (float)((hc * j) % n) / (float)n;
    return 0.57f * (turns(t) + 0.5f * turns(2.0f * t + 0.11f) + 0.25f * turns(3.0f * t));
}
static void fx_vinyl(float* o, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) o[i] = fd_noise();
    const uint32_t mix = hsh((uint32_t)s_val[11] * 7919u + 12345u);
    const float rg = s_oct * (1.0f / 6.0f);
    uint32_t hc = (uint32_t)(50.0f * s_m * s_T + 0.5f);
    if (hc < 1u) hc = 1u;
    FdRes r1, r2;
    fd_res(&r1, fd_clamp(2600.0f * s_m * ex2(2.0f * k_tone - 1.0f), 300.0f, 0.4f * g_fs), 0.0002f + 0.0025f * k_reso * k_reso);
    fd_res(&r2, fd_clamp(150.0f * s_m, 40.0f, 600.0f), 0.012f);
    const float hcf = 1.0f - g_host->expf(-FD_TWO_PI * fd_clamp(1200.0f * ex2(4.0f * k_tone), 200.0f, 0.4f * g_fs) * g_dt);
    const float gh = 0.03f + 0.2f * k_depth, gu = 0.02f + 0.12f * k_depth;
    uint32_t pre = (uint32_t)(0.3f * g_fs);
    if (pre > n) pre = n;
    const uint32_t i0 = ((n - pre) / CR) * CR;
    float hl = 0.0f, hm0 = 0.0f, hm1;
    for (uint32_t pass = 0; pass < 2u; pass++) {
        hm0 = hum(hc, pass ? 0u : i0, n);
        for (uint32_t s = pass ? 0u : i0; s < n; s += CR) {
            const uint32_t e = BLOCK_END(s, n);
            const float u = (float)s / (float)n;
            const float prob = (6.0f + 150.0f * k_rate * k_rate) * (0.45f + 1.1f * curve(tri(u))) * g_dt, inv = 1.0f / prob;
            hm1 = hum(hc, s + CR, n);
            const float hs = (hm1 - hm0) * (1.0f / (float)CR);
            float hv = hm0;
            for (uint32_t i = s; i < e; i++) {
                const uint32_t hh = hsh((uint32_t)i * 0x9E3779B1u ^ mix);
                const float fu = (float)(hh >> 8) * (1.0f / 16777216.0f);
                float x1 = 0.0f, x2 = 0.0f;
                if (fu < prob) {
                    const float a2 = fu * inv, sg = (hh & 1u) ? 1.0f : -1.0f;
                    float a = (1.0f - rg) + rg * a2 * a2;
                    if (a2 > 0.99f) { a = 1.6f; x2 = 2.0f * sg; }
                    x1 = sg * a;
                }
                const float y = 0.7f * fd_res_run(&r1, x1) + 0.5f * fd_res_run(&r2, x2);
                hl += hcf * (o[i] - hl);
                if (pass) o[i] = y + gh * hl + gu * hv;
                hv += hs;
            }
            hm0 = hm1;
        }
    }
}

// ---- Tape Stop ----
// A chord of four PolyBLEP saws (a minor seventh, a few cents off from the seed) whose playback speed falls to 0 along the Curve during the last 20 to 100 % of the
// Length (Range); the level falls with the square root of the speed and a low-pass follows it (Tone, Reso). Rate and Depth are the wow of the tape.
static void fx_tape(float* o, uint32_t n) {
    static const float kRat[4] = { 1.0f, 1.1892f, 1.4983f, 2.0f };
    float ph[4], det[4], inc[4];
    for (uint32_t k = 0; k < 4u; k++) { ph[k] = rnd(); det[k] = 1.0f + (rnd() - 0.5f) * 0.01f; inc[k] = 0.0f; }
    const float f0 = 98.0f * s_m, r = 0.2f + 0.8f * s_oct * (1.0f / 6.0f), u0 = 1.0f - r;
    const float top = 1500.0f * ex2(4.0f * k_tone), qq = 0.6f + 5.0f * k_reso;
    FdSvf f; float lp, bp, hp, wp = rnd(), ga = 0.0f, gs_ = 0.0f;
    fd_svf(&f, 2000.0f, 1.0f);
    int first = 1;
    for (uint32_t s = 0; s < n; s += CR) {
        const uint32_t e = BLOCK_END(s, n);
        const float u = ((float)s + 0.5f * (float)CR) / (float)n;
        const float sp = g_host->fmaxf(1.0f - curve(u < u0 ? 0.0f : (u - u0) / r), 0.0f);
        wp += (0.5f + 5.0f * k_rate) * (float)CR * g_dt; if (wp >= 1.0f) wp -= 1.0f;
        const float fr = f0 * sp * (1.0f + 0.02f * k_depth * turns(wp));
        for (uint32_t k = 0; k < 4u; k++) inc[k] = inc_of(fr * kRat[k] * det[k]);
        fx_svf(&f, fd_clamp(top * (0.1f + 0.9f * sp), 50.0f, 0.45f * g_fs), qq);
        const float gt = g_host->sqrtf(sp);
        if (first) { ga = gt; first = 0; }
        gs_ = (gt - ga) * (1.0f / (float)CR);
        for (uint32_t i = s; i < e; i++) {
            float x = 0.0f;
            for (uint32_t k = 0; k < 4u; k++) { x += fx_saw(ph[k], inc[k]); fx_adv(&ph[k], inc[k]); }
            fd_svf_run(&f, 0.25f * x, &lp, &bp, &hp);
            o[i] = ga * lp;
            ga += gs_;
        }
    }
}

// ---- Bubbles ----
// Random blips (Rate a second on average, more or fewer along the Curve): a sine that rises by 0.3 + Range/4 octaves in the first third of its life and
// dies away over 12-72 ms (Reso makes them longer), from a pitch that spreads over Depth*3 octaves around 250 Hz. Tone is the output low-pass.
static void fx_bubbles(float* o, uint32_t n) {
    float pos = 0.0f;
    for (int first = 1;; first = 0) {
        const float u = pos / (float)n, dens = (4.0f + 40.0f * k_rate) * (0.5f + 1.0f * curve(u));
        pos += first ? rnd() * 0.15f * (float)n : (0.3f + 1.4f * rnd()) / dens * g_fs;   // the first bubble comes early
        if (pos >= (float)n) break;
        const uint32_t b0 = (uint32_t)pos;
        const float f0 = fd_clamp(250.0f * s_m * ex2(rnd() * k_depth * 3.0f), 50.0f, 0.1f * g_fs);
        const float td = (0.012f + 0.04f * rnd()) * (0.4f + 1.2f * k_reso), rise = 0.3f + 0.25f * s_oct;
        uint32_t len = (uint32_t)(3.1f * td * g_fs);   // 60 dB of decay
        if (b0 + len > n) len = n - b0;
        const float dec = g_host->expf(-g_dt / (0.45f * td)), dr = g_host->expf(-(float)CR * g_dt / (0.35f * td));
        const float ph0 = FD_TWO_PI * rnd();
        FxPh ph = { g_host->cosf(ph0), g_host->sinf(ph0) };
        float env = 1.0f, re = 1.0f;
        for (uint32_t j = 0; j < len; j += CR) {   // a phasor turning at the pitch of the block: no sinf per frame, so that 40 overlapping bubbles stay cheap
            const float w = f0 * ex2(rise * (1.0f - re)) * FD_TWO_PI * g_dt, c = g_host->cosf(w), sn = g_host->sinf(w);
            const uint32_t e = j + CR < len ? j + CR : len;
            for (uint32_t i = j; i < e; i++) {
                float a = env;
                if (i < 44u) a *= (float)i * (1.0f / 44.0f);
                o[b0 + i] += 0.6f * a * ph_step(&ph, c, sn);
                env *= dec;
            }
            ph_norm(&ph); re *= dr;
        }
    }
}

// ---- common ----

// The tonal Types' output low-pass: Tone sets the corner from 1.5 kHz to 24 kHz.
static void fx_post_lp(float* o, uint32_t n, float q) {
    FdSvf f; float lp, bp, hp;
    fd_svf(&f, 1500.0f * g_host->powf(16.0f, k_tone), q);
    for (uint32_t i = 0; i < n; i++) { fd_svf_run(&f, o[i], &lp, &bp, &hp); o[i] = lp; }
}

// The room of fd_room (four damped combs, two all-passes) with a send that moves from s0 to s1 over the sound, and `passes` runs over the buffer: only the last
// one writes, the earlier ones bring the delay lines to the state they have after the end of a loop (a one-shot uses one pass).
// hpf > 0 is a one-pole high-pass (Hz) on the room's input: the Impact and the Sub Drop keep their boom out of it (the combs ring at 32-40 Hz).
static void fx_room(float* buf, uint32_t n, float amount, float s0, float s1, uint32_t passes, float* mem, float hpf) {
    float sc = g_fs * (1.0f / 44100.0f);
    if (sc > 2.18f) sc = 2.18f;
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
    const float damp = 0.28f, wet = 1.3f * amount, ds = (s1 - s0) / (float)n;
    const float ha = hpf > 0.0f ? 1.0f - g_host->expf(-FD_TWO_PI * hpf * g_dt) : 1.0f;
    for (uint32_t pass = 0; pass < passes; pass++) {
        const int w = pass + 1u == passes;
        float send = s0, hl = 0.0f;
        for (uint32_t i = 0; i < n; i++, send += ds) {
            float xin = buf[i];
            if (hpf > 0.0f) { hl += ha * (xin - hl); xin -= hl; }
            const float x = xin * 0.5f * send;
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
            if (w) buf[i] += wet * r;
        }
    }
}

void plugin_init(void* scratch_mem, uint32_t scratch_size, const PtfxHostApi* host) {
    s_ok = 0; s_ready = 0; s_len = 0; s_pos = 0;
    for (uint32_t i = 0; i < 12u; i++) s_val[i] = PLUGIN_PARAMS[i].default_val;
    if (!host || !scratch_mem || scratch_size < (FD_MAXLEN + FD_ROOM_FLOATS) * 4u) return;
    fd_init(host);
    s_mem = (float*)scratch_mem;
    s_buf = s_mem + FD_ROOM_FLOATS;
    s_ok = 1;
}

void plugin_set_param(uint8_t index, float value) {
    if (index < 12u) s_val[index] = value;
}

// Make the whole sound: the Type, the Drive, the room, a 20 Hz DC filter, the scale to -1 dBFS and (a one-shot, not the Riser) the closing fade.
static void prepare(void) {
    static const float kLen[4] = { 0.25f, 0.5f, 1.0f, 2.0f };
    const uint32_t typ = (uint32_t)fd_clamp(s_val[0] + 0.5f, 0.0f, (float)(T_COUNT - 1));
    uint32_t n = (uint32_t)(kLen[(uint32_t)fd_clamp(s_val[1] + 0.5f, 0.0f, 3.0f)] * g_fs);
    if (n > FD_MAXLEN) n = FD_MAXLEN;
    s_n = n; s_T = (float)n * g_dt;
    s_m = g_host->powf(2.0f, fd_clamp(s_val[2], -24.0f, 24.0f) * (1.0f / 12.0f));
    s_oct = 0.06f * fd_clamp(s_val[3], 0.0f, 100.0f);
    s_curve = (uint32_t)fd_clamp(s_val[4] + 0.5f, 0.0f, 3.0f);
    k_tone = knob(5); k_reso = knob(6); k_rate = knob(7); k_depth = knob(8); k_drive = knob(9); k_room = knob(10);
    fd_seed((uint32_t)fd_clamp(s_val[11] + 0.5f, 0.0f, 999.0f));
    for (uint32_t i = 0; i < n; i++) s_buf[i] = 0.0f;

    const int loop = typ == T_WIND || typ == T_VINYL, riser = typ == T_RISER;
    float amount = k_room, s0 = 1.0f, s1 = 1.0f;
    switch (typ) {
    case T_RISER:      fx_rise(s_buf, n, 0, 0); s0 = 0.1f; break;
    case T_DOWNER:     fx_rise(s_buf, n, 1, 0); s1 = 0.5f; break;
    case T_NOISE_UP:   fx_rise(s_buf, n, 0, 1); s0 = 0.2f; break;
    case T_NOISE_DOWN: fx_rise(s_buf, n, 1, 1); s1 = 0.5f; break;
    case T_IMPACT:     fx_impact(s_buf, n); amount = g_host->fminf(1.0f, 0.3f + k_room); s0 = 0.15f; break;
    case T_SUB_DROP:   fx_subdrop(s_buf, n); break;
    case T_REV_CRASH: {
        const uint32_t nd = n - (uint32_t)(0.12f * k_room * (float)n);
        fx_revcrash(s_buf, nd); break;
    }
    case T_LASER:      fx_laser(s_buf, n); break;
    case T_SIREN:      fx_siren(s_buf, n); break;
    case T_ALARM:      fx_alarm(s_buf, n); fx_post_lp(s_buf, n, 0.6f + 5.0f * k_reso); break;
    case T_COMPUTER:   fx_computer(s_buf, n); fx_post_lp(s_buf, n, 0.7f); break;
    case T_GLITCH:     fx_glitch(s_buf, n); fx_post_lp(s_buf, n, 0.7f); break;
    case T_WIND:       fx_wind(s_buf, n); break;
    case T_VINYL:      fx_vinyl(s_buf, n); break;
    case T_TAPE_STOP:  fx_tape(s_buf, n); break;
    default:           fx_bubbles(s_buf, n); fx_post_lp(s_buf, n, 0.7f); break;
    }
    if (k_drive > 0.0f) {  // tanh, kept at the level it came with
        float pk = 1e-9f;
        for (uint32_t i = 0; i < n; i++) { const float a = g_host->fabsf(s_buf[i]); if (a > pk) pk = a; }
        const float g = 1.0f + 9.0f * k_drive * k_drive, k = pk / g_host->tanhf(g), gi = g / pk;
        for (uint32_t i = 0; i < n; i++) s_buf[i] = k * g_host->tanhf(gi * s_buf[i]);
    }
    if (amount > 0.0f) {
        uint32_t passes = 1u;
        if (loop) { passes = 1u + (uint32_t)((0.2f + 0.4f * amount) / s_T + 0.999f); if (passes > 6u) passes = 6u; }
        fx_room(s_buf, n, amount, s0, s1, passes, s_mem, typ == T_IMPACT || typ == T_SUB_DROP ? 150.0f : 0.0f);
    }
    uint32_t total = n;
    if (!loop && !riser) total = fd_trim(s_buf, n);  // the room's end is a long fall: cut it at 66 dB

    const float r = 1.0f - FD_TWO_PI * 20.0f * g_dt;  // DC filter; a loop first runs over its end, so that the state at frame 0 is the state after the last frame
    float x1 = 0.0f, y1 = 0.0f, pk = 1e-9f;
    if (loop) {
        uint32_t pre = (uint32_t)(0.1f * g_fs);
        if (pre > n) pre = n;
        for (uint32_t i = n - pre; i < n; i++) { const float y = s_buf[i] - x1 + r * y1; x1 = s_buf[i]; y1 = y; }
    }
    for (uint32_t i = 0; i < total; i++) {
        const float y = s_buf[i] - x1 + r * y1;
        x1 = s_buf[i]; y1 = y; s_buf[i] = y;
        const float a = g_host->fabsf(y);
        if (a > pk) pk = a;
    }
    const float gain = PEAK_OUT * 32767.0f / pk;
    uint32_t fade = loop || riser ? 0u : (uint32_t)(FADE_MS * 0.001f * g_fs);
    if (fade > total) fade = total;
    for (uint32_t i = 0; i < total; i++) {
        float g = gain;
        if (fade && i + fade >= total) g *= (float)(total - i) * (1.0f / (float)(fade + 1u));
        s_buf[i] *= g;
    }
    s_len = total; s_pos = 0; s_ready = 1;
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
