// SPDX-License-Identifier: GPL-3.0-or-later
//
// Diagnosis probe: one sustained note, transport stopped at 120 BPM, eight windows of 256 samples with identifiable levels; the windows read during
// two seconds after the attack, and the same with the sequencer running. Plus the granular ramp and what live_position() publishes for both kinds. Diagnostic output is printed with doctest's CAPTURE;
// the CHECKs pin the reference behaviour of the current engine.
#include <doctest/doctest.h>

#include <set>
#include <string>

#include "support/lfo_probe.h"



namespace {

constexpr std::uint32_t kTempo120 = 12000;  // 120 BPM: a step is 0.5 s = 22050 samples = about 344.5 blocks of 64
constexpr unsigned kAttackSkip = 80;        // blocks after the note on that the attack covers
constexpr unsigned kTwoSeconds = 1300;      // blocks read after the attack (2 s at 44.1 kHz is about 1378 blocks)
constexpr std::uint8_t kTri = audio::kLfoShapeSine - 3u;  // 2: triangle

// The windows read over `blocks` blocks after the attack skip, transport stopped or running (a Step every 345 blocks), plus the live_position word of each block.
struct Run {
  std::vector<double> win;      // kWt: the window read; kGran: the block mean (the ramp tells the position)
  std::vector<std::uint32_t> live;
};

Run run(Dest dest, unsigned base, std::uint8_t shape, std::uint8_t rate, float amount, bool running) {
  VoicePool& p = pool(0);
  audio::FilterMod m = lfo(shape, rate, amount);
  SampleDesc d = desc_for(dest, m);
  if (dest == kWt) {
    d.wt_pos = base;
    d.data = g_stack + base * kWin;  // desc_for() points at window 4: move data with the base
    d.offset = base * kWin;
  } else {
    d.gr_pos = static_cast<std::uint16_t>(base * 65535u / 7u);  // spread the base over 0..65535 like a window base over 0..7
  }
  p.set_sample(0, d);
  p.set_tempo_x100(kTempo120);
  p.restart_clock();
  if (!running) {
    p.transport_stopped();
  } else {
    p.on_step(0);
  }
  if (!p.note_on(0, 60, 0, audio::kVelocityDefault)) {
    INFO("note_on refused");
  }
  p.mark_live();
  Probe pr{dest, 0};
  Run r;
  unsigned step = 1;
  for (unsigned b = 0; b < kAttackSkip + kTwoSeconds; ++b) {
    if (running && b > 0 && b % 345u == 0u) {
      p.on_step(step++);
    }
    r.win.push_back(step_block(p, pr));
    r.live.push_back(p.live_position());
  }
  r.win.erase(r.win.begin(), r.win.begin() + kAttackSkip);
  r.live.erase(r.live.begin(), r.live.begin() + kAttackSkip);
  return r;
}

std::string join(const std::vector<long>& v) {
  std::string s = "{";
  for (long x : v) { s += std::to_string(x); s += ","; }
  return s + "}";
}

std::vector<long> quantized(const std::vector<double>& v, double q) {
  std::vector<long> out;
  for (double x : v) {
    out.push_back(std::lround(x / q));
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

}  // namespace

TEST_CASE("diag: WT position LFO, transport stopped, the reference table") {
  SUBCASE("base 0, triangle 128 steps, amount 50%: stays in window 0 for the first two seconds") {
    Run r = run(kWt, 0, kTri, 0, 0.50f, false);
    CAPTURE(r.win.size());
    const auto q = quantized(r.win, 1.0);
    CAPTURE(join(q));
    CHECK(join(q) == "{0,}");
  }
  SUBCASE("base 4, triangle 8 steps, amount 10%: stays in window 4 (quantization)") {
    Run r = run(kWt, 4, kTri, 8, 0.10f, false);
    const auto q = quantized(r.win, 1.0);
    CAPTURE(join(q));
    CHECK(join(q) == "{4,}");
  }
  SUBCASE("base 4, triangle 8 steps, amount 55%: sweeps 0..7 and back") {
    Run r = run(kWt, 4, kTri, 8, 0.55f, false);
    const auto q = quantized(r.win, 1.0);
    CAPTURE(join(q));
    CHECK(join(q) == "{0,1,2,3,4,5,6,7,}");
  }
}

TEST_CASE("diag: WT position LFO with the sequencer running (real Step events), same sweeps") {
  SUBCASE("base 4, triangle 8 steps, amount 55%, running") {
    Run r = run(kWt, 4, kTri, 8, 0.55f, true);
    const auto q = quantized(r.win, 1.0);
    CAPTURE(join(q));
    // the transport's phase puts the note's start mid-cycle: in two seconds (about four steps of the 8-step cycle) the sweep covers the top of the stack
    CHECK(q.front() <= 2);
    CHECK(q.back() == 7);
  }
  SUBCASE("base 0, triangle 128 steps, amount 50%, running: still window 0 after two seconds") {
    Run r = run(kWt, 0, kTri, 0, 0.50f, true);
    const auto q = quantized(r.win, 1.0);
    CAPTURE(join(q));
    CHECK(join(q) == "{0,}");
  }
}

TEST_CASE("diag: granular position LFO on the ramp, and what live_position publishes for WT and granular") {
  SUBCASE("granular, triangle 8 steps, amount 50%: the grain's center moves over the ramp") {
    Run r = run(kGran, 3, kTri, 8, 0.50f, false);  // base 3/7 of 65535 ~ 28000 -> about 8570 on the 20000-sample ramp
    double lo = 1e30, hi = -1e30;
    for (double x : r.win) {
      lo = std::min(lo, x);
      hi = std::max(hi, x);
    }
    CAPTURE(lo); CAPTURE(hi);
    CHECK(hi - lo > 3000.0);  // the interval really travels
  }
  SUBCASE("live_position for a WT voice: the published word carries the in-window phase, not the full-sample window") {
    Run r = run(kWt, 4, kTri, 8, 0.55f, false);
    std::uint32_t lo = 0xFFFFFFu, hi = 0;
    for (std::uint32_t w : r.live) {
      CHECK((w & audio::VoicePool::kLivePlaying) != 0u);
      const std::uint32_t pos = w & 0xFFFFFFu;
      lo = std::min(lo, pos);
      hi = std::max(hi, pos);
    }
    CAPTURE(lo); CAPTURE(hi);  // the published word for a WT voice is the in-window phase: it can touch wt_size at the loop turn, never the full-sample coordinate
    CHECK(hi <= kWin + 2u);
  }
  SUBCASE("live_position for a granular voice: the published word is the absolute phase in the sample") {
    Run r = run(kGran, 3, kTri, 8, 0.50f, false);
    std::uint32_t lo = 0xFFFFFFu, hi = 0;
    for (std::uint32_t w : r.live) {
      CHECK((w & audio::VoicePool::kLivePlaying) != 0u);
      const std::uint32_t pos = w & 0xFFFFFFu;
      lo = std::min(lo, pos);
      hi = std::max(hi, pos);
    }
    CAPTURE(lo); CAPTURE(hi);  // the grain roams thousands of samples: the word is in full-sample coordinates
    CHECK(hi - lo > 3000u);
  }
}

// ---- The published live span (live_span / live_slen) and a live base edit under the modulator ----

namespace {

long window_of(double v) { return std::lround(v); }

}  // namespace

TEST_CASE("diag: the published live span follows the sounding window (wavetable) and grain (granular)") {
  SUBCASE("wavetable: span begin is the window's first frame, slen its size, slot in the high byte") {
    VoicePool& p = pool(0);
    audio::FilterMod m = lfo(1, kRate8, 1.0f);  // saw, 8 steps, amount 1: the whole stack
    SampleDesc d = desc_for(kWt, m);
    d.offset = 4 * kWin;  // desc_for() binds window 4: offset is its start in the PCM, as the loader sets it
    p.set_sample(0, d);
    p.set_tempo_x100(kTempo120);
    p.restart_clock();
    p.transport_stopped();
    if (!p.note_on(0, 60, 0, audio::kVelocityDefault)) { INFO("note_on refused"); return; }
    p.mark_live();
    Probe pr{kWt, 0};
    bool saw_move = false;
    std::uint32_t first_span = 0;
    for (unsigned b = 0; b < 2 * kPeriodBlocks; ++b) {
      const double w = step_block(p, pr);
      const std::uint32_t span = p.live_span();
      const std::uint32_t slen = p.live_slen();
      CHECK((span & audio::VoicePool::kLivePlaying) != 0u);
      CHECK(((span >> 24) & 0x7Fu) == 1u);  // slot 0 + 1
      CHECK(((span & 0xFFFFFFu)) == static_cast<std::uint32_t>(window_of(w)) * kWin);  // the window read is the span's begin / wt_size
      CHECK((slen & 0xFFFFu) == kWin);
      CHECK(((slen >> 24) & 0x7Fu) == 1u);
      if (b == 0u) { first_span = span; }
      saw_move |= span != first_span;
    }
    CHECK(saw_move);
  }
  SUBCASE("granular: span begin is the grain's start in the sample, slen its far loop point") {
    VoicePool& p = pool(0);
    audio::FilterMod m = lfo(2, kRate8, 0.5f);
    SampleDesc d = desc_for(kGran, m);
    p.set_sample(0, d);
    p.set_tempo_x100(kTempo120);
    p.restart_clock();
    p.transport_stopped();
    if (!p.note_on(0, 60, 0, audio::kVelocityDefault)) { INFO("note_on refused"); return; }
    p.mark_live();
    Probe pr{kGran, 0};
    bool saw_move = false;
    std::uint32_t first_span = 0;
    for (unsigned b = 0; b < kPeriodBlocks; ++b) {
      (void)step_block(p, pr);
      const std::uint32_t span = p.live_span();
      const std::uint32_t slen = p.live_slen();
      CHECK((span & audio::VoicePool::kLivePlaying) != 0u);
      CHECK((span & 0xFFFFFFu) < 20000u);  // the ramp's length: gstart stays inside the sample
      CHECK((slen & 0xFFFFu) > 0u);
      CHECK((slen & 0xFFFFu) <= 65535u);
      if (b == 0u) { first_span = span; }
      saw_move |= span != first_span;
    }
    CHECK(saw_move);
  }
  SUBCASE("granular, no modulator: span begin and slen are the grain's exact start and far loop point, derived by hand from the position") {
    // The ramp sample is 20000 frames, the grain 441 long (1445 position units): positions 0, 32768 and 65535 give the grain's start frame and its far loop point as
    // follows (the position's points held to 0..65535 and scaled by 20000 / 65535, truncated).
    struct Case { std::uint16_t gr_pos; std::uint32_t begin; std::uint32_t gl2; };
    const Case cases[] = {{0, 0u, 220u}, {32768, 9779u, 441u}, {65535, 19779u, 220u}};
    for (const Case& c : cases) {
      INFO("gr_pos " << c.gr_pos);
      VoicePool& p = pool(0);
      SampleDesc d = desc_for(kGran, audio::FilterMod{});
      d.gr_pos = c.gr_pos;
      p.set_sample(0, d);
      p.set_tempo_x100(kTempo120);
      p.restart_clock();
      p.transport_stopped();
      if (!p.note_on(0, 60, 0, audio::kVelocityDefault)) { INFO("note_on refused"); return; }
      p.mark_live();
      Probe pr{kGran, 0};
      for (unsigned b = 0; b < 4; ++b) {
        (void)step_block(p, pr);
        CHECK(p.live_span() == (audio::VoicePool::kLivePlaying | (1u << 24) | c.begin));
        CHECK(p.live_slen() == ((1u << 24) | c.gl2));  // no position or length change queued: bit 16 clear
        const std::uint32_t pos = p.live_position();
        CHECK(((pos >> 24) & 0x7Fu) == 1u);
        CHECK((pos & 0xFFFFFFu) >= c.begin);  // the voice sounds inside its grain
        CHECK((pos & 0xFFFFFFu) <= c.begin + c.gl2);
      }
    }
  }
  SUBCASE("a plain sampler voice publishes no span (the playhead alone, as before)") {
    VoicePool& p = pool(0);
    SampleDesc d = desc_for(kAmp, lfo(1, kRate8, 0.5f));
    p.set_sample(0, d);
    p.set_tempo_x100(kTempo120);
    p.restart_clock();
    p.transport_stopped();
    if (!p.note_on(0, 60, 0, audio::kVelocityDefault)) { INFO("note_on refused"); return; }
    p.mark_live();
    Probe pr{kAmp, 0};
    for (unsigned b = 0; b < 40; ++b) {
      (void)step_block(p, pr);
      CHECK((p.live_position() & audio::VoicePool::kLivePlaying) != 0u);
      CHECK(p.live_span() == 0u);
      CHECK(p.live_slen() == 0u);
    }
  }
}

TEST_CASE("diag: a live base edit under the position modulator moves the sweep, no jump to the unmodulated base") {
  VoicePool& p = pool(0);
  audio::FilterMod m = lfo(1, kRate8, 1.0f);  // saw 8 steps amount 1: win = base + trunc(mod * 8), clamped 0..7
  SampleDesc d = desc_for(kWt, m);           // base window 4
  d.offset = 4 * kWin;
  p.set_sample(0, d);
  p.set_tempo_x100(kTempo120);
  p.restart_clock();
  p.transport_stopped();
  if (!p.note_on(0, 60, 0, audio::kVelocityDefault)) { INFO("note_on refused"); return; }
  p.mark_live();
  Probe pr{kWt, 0};
  std::vector<long> wins;
  for (unsigned b = 0; b < kPeriodBlocks; ++b) {
    if (b == 140u) {  // mid-sweep: move the base 4 -> 0 while the note sounds
      std::uint32_t pan = 0;
      CHECK(p.apply_param(0, audio::inst_param::WtWindow, 0.0f, pan));
    }
    wins.push_back(window_of(step_block(p, pr)));
  }
  // the modulator's phase is untouched by the edit: the window after it is the one before it shifted by the base's delta (4), clamped — never a bare 0 while mod is away from 0
  for (unsigned b = 141u; b < kPeriodBlocks; ++b) {
    const long expect = std::min(7l, std::max(0l, wins[b - 1] - 4));
    CHECK_MESSAGE(wins[b] == expect, "block " << b << ": window " << wins[b] << " expected " << expect);
  }
}

// ---- follow_position: the Wave / Instrument screens follow a pattern voice of the displayed slot (no mark_live) ----

TEST_CASE("diag: follow_position publishes a wavetable pattern voice's sounding window, no mark_live; the span moves with the LFO") {
  VoicePool& p = pool(0);
  audio::FilterMod m = lfo(1, kRate8, 1.0f);  // saw, 8 steps, amount 1: the whole stack
  SampleDesc d = desc_for(kWt, m);
  d.offset = 4 * kWin;  // desc_for() binds window 4: offset is its start in the PCM, as the loader sets it
  p.set_sample(0, d);
  p.set_tempo_x100(kTempo120);
  p.restart_clock();
  p.transport_stopped();
  LFO_REQ(p.note_on(0, 60, 0, audio::kVelocityDefault));
  p.follow_position(0, true);  // the Wave screen of this slot; no mark_live: a sequencer's note
  Probe pr{kWt, 0};
  bool saw_move = false;
  std::uint32_t first_span = 0;
  for (unsigned b = 0; b < 2 * kPeriodBlocks; ++b) {
    const double w = step_block(p, pr);
    const std::uint32_t wpos = p.live_position();
    const std::uint32_t span = p.live_span();
    const std::uint32_t slen = p.live_slen();
    CHECK((wpos & audio::VoicePool::kLivePlaying) != 0u);
    CHECK(((wpos >> 24) & 0x7Fu) == 1u);  // slot 0 + 1
    CHECK((span & audio::VoicePool::kLivePlaying) != 0u);
    CHECK(((span >> 24) & 0x7Fu) == 1u);
    CHECK((span & 0xFFFFFFu) == static_cast<std::uint32_t>(window_of(w)) * kWin);  // the window read is the span's begin
    CHECK((slen & 0xFFFFu) == kWin);
    CHECK(((slen >> 24) & 0x7Fu) == 1u);
    if (b == 0u) {
      first_span = span;
    }
    saw_move |= span != first_span;
  }
  CAPTURE(first_span);
  CHECK(saw_move);  // the pattern voice's window really travels: the graph moves without a live note
  // The voice stops: the words go to 0.
  p.cut(0);
  (void)step_block(p, pr);
  CHECK(p.live_position() == 0u);
  CHECK(p.live_span() == 0u);
  CHECK(p.live_slen() == 0u);
}

TEST_CASE("diag: follow_position publishes a granular pattern voice's grain, no mark_live; the grain start moves with the LFO") {
  VoicePool& p = pool(0);
  audio::FilterMod m = lfo(2, kRate8, 0.5f);  // triangle, 8 steps, 50%: the grain's center travels over the ramp
  SampleDesc d = desc_for(kGran, m);
  p.set_sample(0, d);
  p.set_tempo_x100(kTempo120);
  p.restart_clock();
  p.transport_stopped();
  LFO_REQ(p.note_on(0, 60, 0, audio::kVelocityDefault));
  p.follow_position(0, true);
  Probe pr{kGran, 0};
  std::set<std::uint32_t> begins;
  for (unsigned b = 0; b < kPeriodBlocks; ++b) {
    (void)step_block(p, pr);
    const std::uint32_t wpos = p.live_position();
    const std::uint32_t span = p.live_span();
    CHECK((wpos & audio::VoicePool::kLivePlaying) != 0u);
    CHECK(((wpos >> 24) & 0x7Fu) == 1u);
    CHECK((wpos & 0xFFFFFFu) < 20000u);  // the absolute phase stays inside the ramp
    CHECK((span & audio::VoicePool::kLivePlaying) != 0u);
    CHECK((span & 0xFFFFFFu) < 20000u);  // the grain's start stays inside the sample
    CHECK((p.live_slen() & 0xFFFFu) > 0u);
    begins.insert(span & 0xFFFFFFu);
  }
  CAPTURE(begins.size());
  CHECK(begins.size() > 1u);  // the grain really travels
}
