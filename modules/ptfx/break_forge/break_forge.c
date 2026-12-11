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
// Break Forge: one bar of drums (or its first or second half, or one beat) to slice with Beat Slice or Slice play (GENERATOR). Sixteen
// Styles are our own 16-step tables of kick, snare, closed hat, open hat and one percussion voice with accents; Kit
// picks the six drum sets (the voices are those of Drum Forge, forge_drums.h); Swing, Ghosts and Vari shape the feel;
// Tone, Drive, Glue (a bus compressor that pumps with the beat) and Room (one room for the whole kit) are the bus.
//
// The loop is exactly round(beats * 60 / BPM * rate) frames (4 beats for a bar, 2 for a half, 1; a bar that would pass
// the 88,200 frames a generator may make is made as its first half) and step i of 16 starts at i * length / 16, so 16 equal slices land on the
// grid. It is seamless: a hit's tail that passes the end is added at the start (every hit is mixed modulo the length),
// the room is made with its tail past the end and folded back (it is linear, so that is exact), and the bus (tone,
// drive, compressor, DC filter) is run over the end of the loop first so its state is the state at the join.
//
// The whole loop is made in the first call, into the scratch memory, and handed out in blocks. Work of that call:
// up to six distinct voices (kick, snare, hat, open hat, percussion in two tunings) that cost 50 to 150 float operations per
// frame over at most 26,624 frames (the hat and its open twin are the heavy ones, about 5 M each), the room (about 45 per frame
// over the loop and its tail, up to 6 M), the bus (about 60 per frame with a tanhf: 1.3 passes for a bar, 2 for a beat, up to
// 11 M) and the mixing of about 100 hits of at most 26,624 frames: about 35 M simple operations at worst, 0.5 to 0.7 s at
// 180 MHz by estimate (the limit of a call is 2 s, the spec asks for about 0.5 s). Unit measurement owed. The structure is
// kept: the bus needs the whole loop, so the work does not split across calls.
// The room tail is capped at TAIL_CAP frames (0.77 s at 44.1 kHz, 0.35 s at 96 kHz, where the longest room is cut short).
//
// PTFX_NAME: Break Forge
// PTFX_AUTHOR: track3r-os
// PTFX_FLAGS: GENERATOR
// PTFX_SCRATCH: 647296

#include "../forge_drums.h"

#define PEAK_OUT   0.891f   // -1 dBFS
#define TAIL_CAP   34000u   // frames of room tail that are folded back
#define HIT_CAP    26624u   // frames of one rendered drum (0.6 s at 44.1 kHz); a longer one is cut with a short fade
#define LOOP_CAP   (FD_MAXLEN + TAIL_CAP)
#define MAXEV      200u

const PluginParam PLUGIN_PARAMS[12] = {
    PTFX_PARAM_LIST ("Style", 0, "Breakbeat|Jungle|DnB|Halftime|HipHop|Boom Bap|House|Techno|Electro|Garage|Funk|Trap|Dub|Latin|Shuffle|Random"),
    PTFX_PARAM_INT  ("BPM",   60.0f, 240.0f, 140.0f, 1.0f, ""),
    PTFX_PARAM_LIST ("Length", 0, "1 Bar|1st Half|2nd Half|1 Beat"),
    PTFX_PARAM_LIST ("Kit", 0, "Analog|Hard|Acoustic|LoFi|Metal|Tiny"),
    PTFX_PARAM_INT  ("Swing", 0.0f, 100.0f, 0.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Ghosts", 0.0f, 100.0f, 30.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Vari",  0.0f, 999.0f, 1.0f, 1.0f, ""),
    PTFX_PARAM_INT  ("Tune",  -12.0f, 12.0f, 0.0f, 1.0f, "st"),
    PTFX_PARAM_INT  ("Tone",  0.0f, 100.0f, 50.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Drive", 0.0f, 100.0f, 20.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Glue",  0.0f, 100.0f, 30.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Room",  0.0f, 100.0f, 10.0f, 1.0f, "%")
};

// ---- the styles: rows are Kick, Snare, Closed hat, Open hat, Percussion; '.' is a rest, 1-9 a velocity (2 is a ghost, 9 an accent).
// In the hat row 'r' is a roll of two 32nds and 't' a triplet roll; in the percussion row 'a'-'i' (velocity 1-9) is its second tuning. ----
enum { V_K, V_S, V_H, V_O, V_P, V_PB, NVOICE };
static const char kPat[15][5][17] = {
    /* Breakbeat */ { "9.....6..69.....", "....9..2.2..9..3", "7.4.7.4.7.4.7...", "..............5.", "................" },
    /* Jungle    */ { "9.7.......9.....", "....9..3.3..9.35", "8353835383538353", "................", "................" },
    /* DnB       */ { "9.........9.....", "....9.......9..2", "7.5.7.5.7.5.7...", "..............6.", "................" },
    /* Halftime  */ { "9......6..9.....", "........9......2", "7.4.7.4.7.4.7.4.", "................", "........5......." },
    /* HipHop    */ { "9..3....7.9.....", "....9..2....9..2", "7.4.6.4.7.4.6.4.", "..............4.", "................" },
    /* Boom Bap  */ { "9.....5.5.9.....", "....9.......9.2.", "6.4.6.4.6.4.6.4.", "......4.........", "................" },
    /* House     */ { "9...9...9...9...", "................", "4...3...4...3...", "..8...8...8...8.", "....9.......9..." },
    /* Techno    */ { "9...9...9...9...", "....6.......6...", "3...3.3.3...3.3.", "..6.......6.....", ".....5.4...5.4.." },
    /* Electro   */ { "9..7..9...9..7..", "....8.......8...", "2.5.2.5.2.5.2.5.", "..............4.", "....9.......9..3" },
    /* Garage    */ { "9.....5...9.....", "....9..2....9.2.", "6.3.6.3.6.3.6.3.", "..4.......4.....", "..............4." },
    /* Funk      */ { "9..4..6.4.9.....", "....9..3.3..9.3.", "6343634363436343", "..........6.....", "4.2.4.2.4.2.4.2." },
    /* Trap      */ { "9......6..9.7...", "........9.......", "5.3.5.r.5.3.5.rt", "...........5....", "........7......." },
    /* Dub       */ { "7.......9.......", "........7.......", "..5...5...5...5.", "............6...", "....3.......3..." },
    /* Latin     */ { "9.....6.9.....6.", "9..9..9...9.9...", "4.3.4.3.4.3.4.3.", "................", "..e.7.e.e.e.7.e." },
    /* Shuffle   */ { "9.......7..5....", "....9.2.....9.2.", "7.5.7.5.7.5.7.5.", "................", "................" } };
// per style: percussion drum, snare drum (255 = the kit's own), lateness of snare and percussion and the shuffle push of the off 8ths (both in
// 1/100 of a step), the semitones of the percussion's second tuning, and whether the kick pattern is a fixture (no extra or missing kicks)
typedef struct { uint8_t pt, sn, late, e8; int8_t bt; uint8_t fx; } Sty;
static const Sty kSty[16] = {
    { FD_SHAKER,  255,  0,  0, 0, 0 }, { FD_RIMSHOT, 255,  0,  0, 0, 0 }, { FD_SHAKER,  255,  0,  0, 0, 0 }, { FD_CLAP,    255,  4,  0, 0, 0 },
    { FD_RIMSHOT, 255,  8,  0, 0, 0 }, { FD_RIMSHOT, 255, 14,  0, 0, 0 }, { FD_CLAP,    255,  0,  0, 0, 1 }, { FD_RIMSHOT, 255,  0,  0, 0, 1 },
    { FD_CLAP,    255,  0,  0, 0, 0 }, { FD_RIMSHOT, 255,  0,  0, 0, 0 }, { FD_SHAKER,  255,  0,  0, 0, 0 }, { FD_CLAP,    255,  0,  0, 0, 0 },
    { FD_RIMSHOT, 255, 10,  0, 0, 1 }, { FD_CONGA,  FD_CLAVE, 0, 0, 7, 1 }, { FD_SHAKER,  255,  0, 62, 0, 0 }, { FD_CLAP,    255,  0,  0, 0, 0 } };

// ---- the kits: a drum and its knobs per role (Kick, Snare, Closed hat, Open hat, Percussion): type, tune (st), then decay, tone, punch, bend, snap,
// body, color, drive as 0..100. The percussion's type comes from the style (255). ----
typedef struct { uint8_t type; int8_t tune; uint8_t k[8]; } KitVoice;
static const KitVoice kKit[6][5] = {
    /* Analog   */ { { FD_KICK, 0, { 55, 55, 55, 40, 40, 50, 0, 15 } }, { FD_SNARE, 0, { 50, 50, 50, 0, 55, 50, 0, 15 } },
                     { FD_HAT_CLOSE, 0, { 45, 55, 50, 0, 50, 50, 0, 10 } }, { FD_HAT_OPEN, 0, { 50, 55, 50, 0, 50, 50, 0, 10 } },
                     { 255, 0, { 50, 50, 50, 50, 50, 50, 0, 15 } } },
    /* Hard     */ { { FD_KICK_HARD, 0, { 50, 60, 80, 30, 60, 60, 0, 55 } }, { FD_SNARE_RIM, 1, { 40, 60, 70, 0, 70, 40, 0, 55 } },
                     { FD_HAT_CLOSE, 2, { 35, 65, 60, 0, 50, 50, 0, 35 } }, { FD_HAT_OPEN, 1, { 40, 65, 60, 0, 50, 50, 0, 35 } },
                     { 255, 1, { 40, 60, 60, 50, 60, 50, 0, 40 } } },
    /* Acoustic */ { { FD_KICK, 4, { 35, 30, 30, 10, 30, 70, 0, 5 } }, { FD_SNARE, -2, { 65, 45, 40, 0, 50, 70, 0, 5 } },
                     { FD_HAT_CLOSE, -1, { 45, 40, 40, 0, 50, 50, 0, 0 } }, { FD_HAT_OPEN, -1, { 60, 40, 40, 0, 50, 50, 0, 0 } },
                     { 255, 0, { 55, 45, 40, 50, 50, 60, 0, 5 } } },
    /* LoFi     */ { { FD_KICK, -2, { 40, 25, 50, 30, 30, 60, 0, 70 } }, { FD_SNARE, -2, { 40, 30, 50, 0, 50, 50, 0, 75 } },
                     { FD_HAT_CLOSE, -3, { 30, 25, 50, 0, 50, 50, 0, 70 } }, { FD_HAT_OPEN, -3, { 35, 25, 50, 0, 50, 50, 0, 70 } },
                     { 255, -2, { 40, 30, 50, 50, 50, 50, 0, 60 } } },
    /* Metal    */ { { FD_KICK_HARD, -5, { 60, 50, 70, 50, 60, 60, 0, 40 } }, { FD_SNARE_RIM, 4, { 70, 70, 60, 0, 60, 50, 60, 35 } },
                     { FD_HAT_CLOSE, 4, { 50, 85, 60, 0, 50, 50, 50, 25 } }, { FD_RIDE, 2, { 60, 80, 60, 0, 50, 50, 50, 25 } },
                     { 255, 3, { 60, 70, 60, 50, 60, 50, 50, 30 } } },
    /* Tiny     */ { { FD_KICK, 7, { 25, 50, 40, 20, 40, 40, 0, 10 } }, { FD_SNARE, 6, { 25, 60, 50, 0, 50, 40, 0, 10 } },
                     { FD_HAT_CLOSE, 5, { 30, 70, 50, 0, 50, 50, 0, 10 } }, { FD_HAT_OPEN, 5, { 35, 70, 50, 0, 50, 50, 0, 10 } },
                     { 255, 5, { 30, 60, 50, 50, 50, 50, 0, 10 } } } };
// the level of each drum against the others (the voices come at their own levels, see forge_drums.h)
static const float kGain[FD_TYPES] = { 1.0f, 0.9f, 0.7f, 0.7f, 1.8f, 1.1f, 2.6f, 3.3f, 3.5f, 3.3f, 0.9f, 0.85f, 1.4f, 2.0f, 2.4f, 0.7f };
static const float kVel[10] = { 0.0f, 0.06f, 0.12f, 0.2f, 0.3f, 0.42f, 0.56f, 0.72f, 0.86f, 1.0f };

typedef struct { uint32_t pos, len; float amp; uint8_t voice; } Ev;

static float*   s_buf = 0;   // the loop and, behind it, the room's tail: LOOP_CAP floats
static float*   s_hit = 0;   // one rendered drum: HIT_CAP floats
static float*   s_mem = 0;   // the room's delay lines
static uint8_t  s_ok = 0, s_ready = 0;
static uint32_t s_len = 0, s_pos = 0;
static float    s_val[12];
static uint8_t  s_pv[5][16], s_pf[16], s_pb[16];  // velocity per role and step; roll kind of the hat row; the percussion's second tuning
static Ev       s_ev[MAXEV];
static uint32_t s_nev = 0, s_r1 = 1, s_r2 = 1;    // own xorshift streams: the pattern and the feel

void plugin_init(void* scratch_mem, uint32_t scratch_size, const PtfxHostApi* host) {
    s_ok = 0; s_ready = 0; s_len = 0; s_pos = 0;
    for (uint32_t i = 0; i < 12u; i++) s_val[i] = PLUGIN_PARAMS[i].default_val;
    if (!host || !scratch_mem || scratch_size < (LOOP_CAP + HIT_CAP + FD_ROOM_FLOATS) * 4u) return;
    fd_init(host);
    // the loop buffer is the last region, so a write past it (the largest buffer, the one a long tail could outgrow) lands past the scratch,
    // where the host's guard bytes see it
    s_mem = (float*)scratch_mem;
    s_hit = s_mem + FD_ROOM_FLOATS;
    s_buf = s_hit + HIT_CAP;
    s_ok = 1;
}

void plugin_set_param(uint8_t index, float value) {
    if (index < 12u) s_val[index] = value;
}

static float knob(uint32_t i) { return fd_clamp(s_val[i] * 0.01f, 0.0f, 1.0f); }
static uint32_t rn(uint32_t* s) { uint32_t x = *s; x ^= x << 13; x ^= x >> 17; x ^= x << 5; *s = x; return x; }
static float rf(uint32_t* s) { return (float)(rn(s) >> 8) * (1.0f / 16777216.0f); }
static uint32_t pick(uint32_t* s, uint32_t n) { return rn(s) % n; }

// the pattern of a style into s_pv/s_pf/s_pb
static void load_style(uint32_t st) {
    for (uint32_t i = 0; i < 16u; i++) { s_pf[i] = 0; s_pb[i] = 0; for (uint32_t v = 0; v < 5u; v++) s_pv[v][i] = 0; }
    for (uint32_t v = 0; v < 5u; v++)
        for (uint32_t i = 0; i < 16u; i++) {
            const char c = kPat[st][v][i];
            if (c >= '1' && c <= '9') s_pv[v][i] = (uint8_t)(c - '0');
            else if (v == V_P && c >= 'a' && c <= 'i') { s_pv[v][i] = (uint8_t)(c - 'a' + 1); s_pb[i] = 1; }
            else if (v == V_H && (c == 'r' || c == 't')) { s_pv[v][i] = 5; s_pf[i] = c == 'r' ? 1 : 2; }
        }
}

// Random: a kick on step 1, a snare on the backbeat, a hat figure, sometimes an open hat and a percussion line, all from the seed
static void make_random(Sty* sty) {
    static const uint8_t weak[8] = { 3, 6, 7, 9, 10, 11, 13, 14 };
    static const uint8_t pts[5] = { FD_CLAP, FD_RIMSHOT, FD_SHAKER, FD_COWBELL, FD_CONGA };
    uint32_t* r = &s_r1;
    for (uint32_t i = 0; i < 16u; i++) { s_pf[i] = 0; s_pb[i] = 0; for (uint32_t v = 0; v < 5u; v++) s_pv[v][i] = 0; }
    s_pv[V_K][0] = 9;
    const uint32_t extra = 1u + pick(r, 3);
    for (uint32_t k = 0; k < extra; k++) s_pv[V_K][weak[pick(r, 8)]] = (uint8_t)(5u + pick(r, 4));
    if (pick(r, 10) < 3u) s_pv[V_S][8] = 9;
    else { s_pv[V_S][4] = 9; s_pv[V_S][12] = 9; }
    for (uint32_t k = pick(r, 3); k > 0; k--) { const uint32_t i = weak[pick(r, 8)]; if (!s_pv[V_K][i]) s_pv[V_S][i] = (uint8_t)(2u + pick(r, 2)); }
    const uint32_t dens = pick(r, 10), step = dens < 5u ? 2u : (dens < 8u ? 1u : 4u);
    for (uint32_t i = 0; i < 16u; i += step) s_pv[V_H][i] = (i & 3u) == 0 ? 7 : 4;
    if (pick(r, 10) < 6u) { const uint32_t i = 2u + 4u * pick(r, 4); s_pv[V_O][i] = (uint8_t)(5u + pick(r, 3)); s_pv[V_H][i] = 0; }
    sty->pt = pts[pick(r, 5)];
    for (uint32_t k = 2u + pick(r, 4); k > 0; k--) s_pv[V_P][pick(r, 16)] = (uint8_t)(3u + pick(r, 4));
    sty->late = (uint8_t)pick(r, 8);
}

// Vari and Ghosts change the loaded pattern: small, musical moves only
static void vary(const Sty* sty, float ghosts, uint32_t vari) {
    uint32_t* r = &s_r1;
    s_r1 = (vari + 1u) * 2246822519u | 1u; s_r2 = (vari + 7u) * 3266489917u | 1u;
    rn(r); rn(r);
    static const uint8_t weak[7] = { 3, 6, 7, 9, 11, 13, 14 };
    if (!sty->fx) {
        if (rf(r) < 0.5f) {  // one more kick on a weak step with nothing else on it
            const uint32_t i = weak[pick(r, 7)];
            if (!s_pv[V_K][i] && !s_pv[V_S][i]) s_pv[V_K][i] = (uint8_t)(4u + pick(r, 3));
        }
        if (rf(r) < 0.35f) {  // or one weak kick less (never the one on step 1)
            const uint32_t i = 1u + pick(r, 15);
            if (s_pv[V_K][i] > 0 && s_pv[V_K][i] < 8) s_pv[V_K][i] = 0;
        }
    }
    if (rf(r) < 0.3f) { const uint32_t i = pick(r, 16); if (s_pv[V_H][i] && s_pv[V_H][i] <= 5 && !s_pf[i]) s_pv[V_H][i] = 0; }
    uint32_t any = 0;
    for (uint32_t i = 0; i < 16u; i++) any |= s_pv[V_S][i];
    uint32_t* g = &s_r1;
    for (uint32_t i = 0; i < 16u; i++) {  // ghosts: quiet snares between the kicks, quiet hats between the hats (always draw, so Vari alone fixes the places)
        const float a = rf(g), b = rf(g);
        const float w = (i & 3u) == 3u ? 1.0f : ((i & 1u) ? 0.8f : 0.3f);
        if (any && !s_pv[V_S][i] && !s_pv[V_K][i] && !s_pv[V_P][i] && a < ghosts * 0.22f * w) s_pv[V_S][i] = (uint8_t)(2u + (b < 0.3f ? 1u : 0u));
        const float c = rf(g);
        if (!s_pv[V_H][i] && !s_pv[V_O][i] && c < ghosts * ((i & 1u) ? 0.5f : 0.25f)) s_pv[V_H][i] = 2;
    }
}

static uint32_t add_ev(uint32_t pos, float amp, uint32_t voice) {
    if (s_nev >= MAXEV) return 0;
    s_ev[s_nev].pos = pos; s_ev[s_nev].len = 0; s_ev[s_nev].amp = amp; s_ev[s_nev].voice = (uint8_t)voice;
    return ++s_nev;
}

// the events of the pattern on a loop of n frames: swing, the style's lateness and shuffle, rolls, a little velocity play
static void make_events(const Sty* sty, uint32_t n, float swing, uint32_t s0, uint32_t cnt) {
    s_nev = 0;
    const float step = (float)n / (float)cnt;
    for (uint32_t i = 0; i < 16u; i++) {  // i: the step of the bar; the loop holds steps s0 .. s0+cnt-1 of it, at the tempo of the bar
        const uint32_t base = i >= s0 ? ((i - s0) * n) / cnt : 0u;
        for (uint32_t v = 0; v < 5u; v++) {
            const float jit = rf(&s_r2) * 2.0f - 1.0f;  // drawn for every step of the bar: both halves come from the same bar
            if (i < s0 || i >= s0 + cnt) continue;
            const uint32_t d = s_pv[v][i];
            if (!d) continue;
            if (v == V_H && s_pv[V_O][i]) continue;  // the open hat takes the step
            float off = 0.0f;
            if (i & 1u) off += swing * 0.32f;
            if ((i & 3u) == 2u) off += (float)sty->e8 * 0.01f;
            if (v == V_S || v == V_P) off += (float)sty->late * 0.01f;
            float amp = kVel[d] * (1.0f + 0.12f * jit);
            const uint32_t voice = (v == V_P && s_pb[i]) ? (uint32_t)V_PB : v;
            uint32_t pos = base + (uint32_t)(off * step);
            if (pos >= n) pos -= n;
            if (v == V_H && s_pf[i]) {
                const uint32_t k = s_pf[i] == 1 ? 2u : 3u;
                for (uint32_t j = 0; j < k; j++) {
                    uint32_t p = pos + (uint32_t)((float)j * step / (float)k);
                    if (p >= n) p -= n;
                    add_ev(p, amp * (0.55f + 0.45f * (float)(j + 1u) / (float)k), V_H);
                }
            } else {
                add_ev(pos, amp, voice);
            }
        }
    }
    // an open hat rings until the next hat of any kind (a cyclic distance), or to the end of its drum
    for (uint32_t a = 0; a < s_nev; a++) {
        if (s_ev[a].voice != V_O) continue;
        uint32_t best = n;
        for (uint32_t b = 0; b < s_nev; b++) {
            if (b == a || (s_ev[b].voice != V_H && s_ev[b].voice != V_O)) continue;
            uint32_t d = s_ev[b].pos >= s_ev[a].pos ? s_ev[b].pos - s_ev[a].pos : s_ev[b].pos + n - s_ev[a].pos;
            if (d == 0) d = n;
            if (d < best) best = d;
        }
        s_ev[a].len = best;
    }
}

// render each drum that the events use once and add all its hits into s_buf[0..n), modulo n
static void mix_voices(uint32_t n, uint32_t kit, const Sty* sty, float tune) {
    const uint32_t fade = (uint32_t)(0.003f * g_fs);
    for (uint32_t voice = 0; voice < NVOICE; voice++) {
        uint32_t used = 0;
        for (uint32_t e = 0; e < s_nev; e++) used += s_ev[e].voice == voice;
        if (!used) continue;
        const uint32_t role = voice == V_PB ? (uint32_t)V_P : voice;
        const KitVoice* kv = &kKit[kit][role];
        FdHit h;
        h.type = kv->type == 255 ? sty->pt : kv->type;
        if (role == V_S && sty->sn != 255) h.type = sty->sn;
        h.m = g_host->powf(2.0f, ((float)kv->tune + tune + (voice == V_PB ? (float)sty->bt : 0.0f)) * (1.0f / 12.0f));
        h.decay = g_host->powf(4.0f, ((float)kv->k[0] * 0.01f - 0.5f) * 2.0f);
        h.tone = (float)kv->k[1] * 0.01f; h.punch = (float)kv->k[2] * 0.01f; h.bend = (float)kv->k[3] * 0.01f; h.snap = (float)kv->k[4] * 0.01f;
        h.body = (float)kv->k[5] * 0.01f; h.color = (float)kv->k[6] * 0.01f; h.drive = (float)kv->k[7] * 0.01f;
        uint32_t m = fd_frames(&h);
        if (m > HIT_CAP) m = HIT_CAP;
        for (uint32_t i = 0; i < m; i++) s_hit[i] = 0.0f;
        fd_seed(100u + voice);
        fd_render(&h, s_hit, m);
        const uint32_t dl = fd_trim(s_hit, m);
        const float gain = kGain[h.type];
        for (uint32_t e = 0; e < s_nev; e++) {
            if (s_ev[e].voice != voice) continue;
            uint32_t len = dl;
            if (s_ev[e].len && s_ev[e].len < len) len = s_ev[e].len;
            const uint32_t cut = (len < dl || dl >= HIT_CAP) ? (fade < len ? fade : len) : 0u;  // a drum that is cut ends in a short fade
            const float a = s_ev[e].amp * gain;
            uint32_t idx = s_ev[e].pos;
            for (uint32_t j = 0; j < len; j++) {
                float g = a;
                if (cut && j + cut >= len) g *= (float)(len - j) * (1.0f / (float)(cut + 1u));
                s_buf[idx] += g * s_hit[j];
                if (++idx >= n) idx = 0;
            }
        }
    }
}

static void prepare(void) {
    const uint32_t st = (uint32_t)fd_clamp(s_val[0] + 0.5f, 0.0f, 15.0f);
    const float bpm = fd_clamp(s_val[1] + 0.5f, 60.0f, 240.0f);
    const uint32_t lenSel = (uint32_t)fd_clamp(s_val[2] + 0.5f, 0.0f, 3.0f);
    const uint32_t kit = (uint32_t)fd_clamp(s_val[3] + 0.5f, 0.0f, 5.0f);
    const float swing = knob(4), ghosts = knob(5), tone = knob(8), drive = knob(9), glue = knob(10), room = knob(11);
    const uint32_t vari = (uint32_t)fd_clamp(s_val[6] + 0.5f, 0.0f, 999.0f);
    const float tune = fd_clamp(s_val[7], -12.0f, 12.0f);

    // the length: round(beats * 60 / BPM * rate) with whole numbers. The tempo is always the BPM: 1 Bar is steps 1-16 (4 beats), 1st Half steps 1-8 and
    // 2nd Half steps 9-16 (2 beats each), 1 Beat steps 1-4. What does not fit the 88,200 frames a generator may make steps down: 1 Bar to 1st Half,
    // a half to 1 Beat (and a beat is cut to the limit): the 1st Half to steps 1-4, the 2nd Half to steps 9-12, its first beat.
    const uint32_t fs = (uint32_t)(g_fs + 0.5f), bp = (uint32_t)bpm;
    static const uint8_t kBeats[4] = { 4, 2, 2, 1 }, kStart[4] = { 0, 0, 8, 0 }, kCount[4] = { 16, 8, 8, 4 };
    uint32_t mode = lenSel, n;
    for (;;) {
        n = ((uint32_t)kBeats[mode] * 60u * fs + bp / 2u) / bp;
        if (n <= FD_MAXLEN || mode == 3u) break;
        mode = mode == 0u ? 1u : 3u;
    }
    if (n > FD_MAXLEN) n = FD_MAXLEN;  // 1 beat at 60 BPM above 88.2 kHz: cut to what a generator may make
    const uint32_t first = (mode == 3u && lenSel == 2u) ? 8u : kStart[mode];  // a 2nd Half that stepped down starts on step 9

    Sty sty = kSty[st < 15u ? st : 0u];
    s_r1 = (vari + 1u) * 2246822519u | 1u;
    if (st >= 15u) { sty = kSty[15]; make_random(&sty); } else load_style(st);
    vary(&sty, ghosts, vari);
    make_events(&sty, n, swing, first, kCount[mode]);

    for (uint32_t i = 0; i < LOOP_CAP; i++) s_buf[i] = 0.0f;
    mix_voices(n, kit, &sty, tune);

    // one room for the kit: its tail runs past the end and is folded back (the room is linear, so the fold is the circular result)
    uint32_t total = n;
    if (room > 0.0f) {
        total = n + (uint32_t)((0.2f + 0.4f * room) * 1.1f * g_fs);
        if (total > n + TAIL_CAP) total = n + TAIL_CAP;
        fd_room(s_buf, n, total, room, s_mem);
        for (uint32_t i = n, j = 0; i < total; i++) { s_buf[j] += s_buf[i]; if (++j >= n) j = 0; }
    }

    // the bus: tone, drive, compressor and a 20 Hz DC filter in one pass, started on the last frames of the loop so the state at the join is right
    float pk0 = 1e-9f;
    for (uint32_t i = 0; i < n; i++) { const float a = g_host->fabsf(s_buf[i]); if (a > pk0) pk0 = a; }
    const float t = tone, lpf = t < 0.5f ? 800.0f * g_host->powf(25.0f, 2.0f * t) : 3000.0f;
    const float lpa = g_host->expf(-FD_TWO_PI * lpf * g_dt), shelf = t > 0.5f ? (t - 0.5f) * 2.4f : 0.0f;
    const float dg = 1.0f + 9.0f * drive * drive, dk = pk0 / g_host->tanhf(dg), di = dg / pk0;
    const float beat = 60.0f / bpm, ca = 1.0f - g_host->expf(-g_dt / 0.001f), cr = g_host->expf(-g_dt / (0.2f * beat));
    const float thr = pk0 * (1.0f - 0.75f * glue), dcr = 1.0f - FD_TWO_PI * 20.0f * g_dt;
    uint32_t warm = (uint32_t)(6.0f * 0.2f * beat * g_fs);
    if (warm > n) warm = n;
    float lp = 0.0f, env = 0.0f, x1 = 0.0f, y1 = 0.0f, pk = 1e-9f;
    for (uint32_t k = 0; k < n + warm; k++) {
        const uint32_t i = k < warm ? n - warm + k : k - warm;
        float x = s_buf[i];
        lp = (1.0f - lpa) * x + lpa * lp;
        x = t < 0.5f ? lp : x + shelf * (x - lp);
        if (drive > 0.0f) x = dk * g_host->tanhf(di * x);
        const float ax = g_host->fabsf(x);
        env = ax > env ? env + (ax - env) * ca : env * cr;
        if (glue > 0.0f && env > thr) { const float r = env / thr; x /= g_host->sqrtf(r) * g_host->sqrtf(g_host->sqrtf(r)); }
        const float y = x - x1 + dcr * y1;
        x1 = x; y1 = y;
        if (k >= warm) { s_buf[i] = y; const float a = g_host->fabsf(y); if (a > pk) pk = a; }
    }
    const float scale = PEAK_OUT * 32767.0f / pk;
    for (uint32_t i = 0; i < n; i++) s_buf[i] *= scale;
    s_len = n; s_pos = 0; s_ready = 1;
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
