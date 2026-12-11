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
// Drum Forge: one drum hit (GENERATOR). Sixteen drums, each its own recipe (see forge_drums.h): kicks from a swept sine
// or a shaped triangle, snares from two shell modes and noise wires, a clap of bursts, wooden and rim resonators, the
// analogue six-square metal of hats and cymbals, toms, congas, a cowbell, a shaker and a laser zap. Tune, Decay, Tone,
// Punch, Bend, Snap, Body and Color reach each drum in the way that suits it; Drive saturates, Room adds a small room.
//
// The whole hit is made in the first call into the scratch memory (a hit is at most 2 s, about 17 M float operations
// for the heaviest drum with the room, under a quarter of the 2 s a call may take on the unit), scaled so that its peak
// is -1 dBFS, and then handed out in blocks. It ends in a 5 ms fade, so it ends at silence.
//
// PTFX_NAME: Drum Forge
// PTFX_AUTHOR: track3r-os
// PTFX_FLAGS: GENERATOR
// PTFX_SCRATCH: 404800

#include "../forge_drums.h"

#define PEAK_OUT   0.891f   // -1 dBFS
#define FADE_MS    5.0f

const PluginParam PLUGIN_PARAMS[12] = {
    PTFX_PARAM_LIST ("Type",  0, "Kick|Kick Hard|Snare|Snare Rim|Clap|Rimshot|Hat Close|Hat Open|Cymbal|Ride|Tom|Conga|Cowbell|Clave|Shaker|Zap"),
    PTFX_PARAM_INT  ("Tune",  -24.0f, 24.0f, 0.0f, 1.0f, "st"),
    PTFX_PARAM_INT  ("Decay", 0.0f, 100.0f, 50.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Tone",  0.0f, 100.0f, 50.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Punch", 0.0f, 100.0f, 50.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Bend",  0.0f, 100.0f, 30.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Snap",  0.0f, 100.0f, 50.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Body",  0.0f, 100.0f, 50.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Color", 0.0f, 100.0f, 0.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Drive", 0.0f, 100.0f, 20.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Room",  0.0f, 100.0f, 0.0f, 1.0f, "%"),
    PTFX_PARAM_INT  ("Seed",  0.0f, 999.0f, 1.0f, 1.0f, "")
};

static float*   s_buf = 0;   // the hit, up to 88,200 floats
static float*   s_mem = 0;   // the room's delay lines
static uint8_t  s_ok = 0, s_ready = 0;
static uint32_t s_len = 0, s_pos = 0, s_seed = 1;
static float    s_val[12];   // the knobs as given: Type, Tune (st), then 0..100 for the rest

void plugin_init(void* scratch_mem, uint32_t scratch_size, const PtfxHostApi* host) {
    s_ok = 0; s_ready = 0; s_len = 0; s_pos = 0;
    for (uint32_t i = 0; i < 12u; i++) s_val[i] = PLUGIN_PARAMS[i].default_val;
    if (!host || !scratch_mem || scratch_size < (FD_MAXLEN + FD_ROOM_FLOATS) * 4u) return;
    fd_init(host);
    s_buf = (float*)scratch_mem;
    s_mem = s_buf + FD_MAXLEN;
    s_ok = 1;
}

void plugin_set_param(uint8_t index, float value) {
    if (index < 12u) s_val[index] = value;
}

static float knob(uint32_t i) { return fd_clamp(s_val[i] * 0.01f, 0.0f, 1.0f); }

// Make the whole hit: the voice, the room, the scale to -1 dBFS, a 20 Hz DC filter and the closing fade.
static void prepare(void) {
    FdHit h;
    h.type = (uint32_t)fd_clamp(s_val[0] + 0.5f, 0.0f, (float)(FD_TYPES - 1u));
    h.m = g_host->powf(2.0f, fd_clamp(s_val[1], -24.0f, 24.0f) * (1.0f / 12.0f));
    h.decay = g_host->powf(4.0f, (knob(2) - 0.5f) * 2.0f);
    h.tone = knob(3); h.punch = knob(4); h.bend = knob(5); h.snap = knob(6); h.body = knob(7); h.color = knob(8); h.drive = knob(9);
    const float room = knob(10);
    fd_seed((uint32_t)fd_clamp(s_val[11] + 0.5f, 0.0f, 999.0f));

    const uint32_t bound = fd_frames(&h);
    for (uint32_t i = 0; i < bound; i++) s_buf[i] = 0.0f;
    fd_render(&h, s_buf, bound);
    const uint32_t dry = fd_trim(s_buf, bound);
    for (uint32_t i = dry; i < bound; i++) s_buf[i] = 0.0f;
    uint32_t total = dry;
    if (room > 0.0f) {
        total += (uint32_t)((0.2f + 0.4f * room) * 1.1f * g_fs);
        if (total > FD_MAXLEN) total = FD_MAXLEN;
        for (uint32_t i = bound; i < total; i++) s_buf[i] = 0.0f;
        fd_room(s_buf, dry, total, room, s_mem);
        total = fd_trim(s_buf, total);  // the room's end is a long fall to below one step: cut it at 66 dB
    }

    const float r = 1.0f - FD_TWO_PI * 20.0f * g_dt;  // DC filter
    float x1 = 0.0f, y1 = 0.0f, pk = 1e-9f;
    for (uint32_t i = 0; i < total; i++) {
        const float y = s_buf[i] - x1 + r * y1;
        x1 = s_buf[i]; y1 = y; s_buf[i] = y;
        const float a = g_host->fabsf(y);
        if (a > pk) pk = a;
    }
    const float gain = PEAK_OUT * 32767.0f / pk;
    uint32_t fade = (uint32_t)(FADE_MS * 0.001f * g_fs);
    if (fade > total) fade = total;
    for (uint32_t i = 0; i < total; i++) {
        float g = gain;
        if (i + fade >= total) g *= (float)(total - i) * (1.0f / (float)(fade + 1u));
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
