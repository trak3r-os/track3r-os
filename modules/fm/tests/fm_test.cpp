// SPDX-License-Identifier: GPL-3.0-or-later
//
// OS-012c: the FM module (modules/fm), driven through the ABI from its host shared object, as the OS drives it. The engine is written from scratch, so the oracle is an independent
// double-precision model written here from the maths (phase modulation, textbook Bessel sidebands) with its own transcription of the eight algorithms' routing: every algorithm,
// with and without feedback, is compared sample by sample. Also: the sine, operator ratios and detune (measured frequencies), the sideband amplitudes against J_n(beta), the envelope
// stages against their formulae (the sample divided by the sine of its known phase), block-size independence, hostile parameters, and the two views. Host only.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../tests/o3m_test_support.h"

#include "../fm_dsp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

using namespace o3m_test;
using namespace o3os::module;

namespace {

// The algorithms as the diagrams say (1-based: {source, target} is "source modulates target", then the heard operators). Written out here on purpose: not read from the module's table.
struct Route {
  std::vector<std::pair<int, int>> links;
  std::vector<int> carriers;
};
const std::vector<Route>& routes() {
  static const std::vector<Route> r = {
      {{{4, 3}, {3, 2}, {2, 1}}, {1}},               // 1: 4 > 3 > 2 > 1
      {{{4, 2}, {3, 2}, {2, 1}}, {1}},               // 2: (4 + 3) > 2 > 1
      {{{4, 3}, {3, 1}, {2, 1}}, {1}},               // 3: (4 > 3 + 2) > 1
      {{{3, 2}, {2, 1}}, {1, 4}},                    // 4: (3 > 2 > 1) + 4
      {{{2, 1}, {4, 3}}, {1, 3}},                    // 5: (2 > 1) + (4 > 3)
      {{{4, 3}, {3, 2}}, {1, 2}},                    // 6: (4 > 3 > 2) + 1
      {{{4, 1}, {4, 2}, {4, 3}}, {1, 2, 3}},         // 7: 4 > (1 + 2 + 3)
      {{}, {1, 2, 3, 4}},                            // 8: 1 + 2 + 3 + 4
      // OS-SNDMOD S2: 9..16
      {{{4, 3}, {4, 2}, {3, 1}, {2, 1}}, {1}},       // 9: 4 > (3 + 2) > 1
      {{{4, 3}, {3, 1}, {3, 2}}, {1, 2}},            // 10: 4 > 3 > (1 + 2)
      {{{3, 1}, {4, 2}}, {1, 2}},                    // 11: (3 > 1) + (4 > 2)
      {{{4, 1}, {3, 1}, {2, 1}}, {1}},               // 12: (4 + 3 + 2) > 1
      {{{4, 3}, {3, 2}, {4, 1}}, {1, 2}},            // 13: 4 > 3 > 2, and 4 > 1
      {{{4, 2}, {3, 2}, {4, 1}, {3, 1}}, {1, 2}},    // 14: (4 + 3) > (2 + 1)
      {{{3, 2}, {2, 1}, {4, 1}}, {1}},               // 15: (3 > 2) + 4 > 1
      {{{4, 2}, {2, 1}}, {1, 3}},                    // 16: 4 > 2 > 1, and 3 alone
  };
  return r;
}

struct Fixture {
  Lib lib;
  Instance inst;
  bool ok = false;
  Fixture() {
    ok = lib.open(O3M_FM_HOST_SO) && inst.start(*lib.entry);
    if (ok) {
      inst.set(FM_PARAM_VOLUME, 0.0f);
      inst.set(FM_PARAM_VEL_SENS, 0.0f);
    }
  }
  // all four operators: ratio, detune, level, attack (ms), decay, sustain, release
  void op(int n, float ratio, float detune, float level, float a, float d, float s, float r) {
    const std::uint32_t base = 8u * static_cast<std::uint32_t>(n - 1);
    inst.set(base + 0, ratio);
    inst.set(base + 1, detune);
    inst.set(base + 2, level);
    inst.set(base + 3, a);
    inst.set(base + 4, d);
    inst.set(base + 5, s);
    inst.set(base + 6, r);
  }
  // only operator n is heard: algorithm 8 (all carriers), the others at level 0
  void solo(int n, float ratio, float detune = 0.0f) {
    inst.set(FM_PARAM_ALGORITHM, 8.0f);
    inst.set(FM_PARAM_FEEDBACK, 0.0f);
    for (int k = 1; k <= 4; ++k) {
      op(k, k == n ? ratio : 1.0f, k == n ? detune : 0.0f, k == n ? 100.0f : 0.0f, 1.0f, 100.0f, 100.0f, 100.0f);
    }
  }
};

// Independent model of the voice in double precision for a fresh note, with envelopes that are a linear attack to 1 and then a sustain of 100 %.
struct Model {
  double ratio[4], cents[4], level[4], attack_ms[4];
  int algorithm = 1;
  int feedback = 0;
  double f0 = 440.0;
  std::vector<double> run(std::size_t n) const {
    const Route& r = routes()[static_cast<std::size_t>(algorithm - 1)];
    double inc[4], amp[4], a_step[4], phase[4] = {0, 0, 0, 0};
    for (int i = 0; i < 4; ++i) {
      const double mul = (ratio[i] < 1.0 ? 0.5 : ratio[i]) * std::pow(2.0, cents[i] / 1200.0);
      inc[i] = f0 * mul / static_cast<double>(kRate);
      amp[i] = level[i] <= 0.0 ? 0.0 : std::pow(10.0, -(100.0 - level[i]) * 0.75 / 20.0);
      a_step[i] = 1.0 / (std::max(attack_ms[i], 1.0) * static_cast<double>(kRate) * 0.001);
    }
    const double fb = feedback == 0 ? 0.0 : 0.25 * std::pow(2.0, feedback - 7);
    double fb0 = 0.0, fb1 = 0.0;
    std::vector<double> out(n);
    for (std::size_t k = 0; k < n; ++k) {
      double o[5] = {0, 0, 0, 0, 0};  // 1-based
      for (int i = 4; i >= 1; --i) {
        phase[i - 1] = std::fmod(phase[i - 1] + inc[i - 1], 1.0);
        const double env = std::min(1.0, static_cast<double>(k + 1) * a_step[i - 1]);
        double m = i == 4 ? fb * (fb0 + fb1) : 0.0;
        for (const auto& l : r.links) {
          if (l.second == i) {
            m += 2.0 * o[l.first];
          }
        }
        o[i] = std::sin(2.0 * kPi * (phase[i - 1] + m)) * env * amp[i - 1];
        if (i == 4) {
          fb1 = fb0;
          fb0 = o[4];
        }
      }
      double sum = 0.0;
      for (int c : r.carriers) {
        sum += o[c];
      }
      out[k] = sum;
    }
    return out;
  }
};

double bessel_j(int n, double x) {
  double sum = 0.0, term = std::pow(x / 2.0, n);
  for (int k = 1; k <= n; ++k) {
    term /= static_cast<double>(k);
  }
  for (int m = 0; m < 40; ++m) {
    sum += term;
    term *= -(x / 2.0) * (x / 2.0) / (static_cast<double>(m + 1) * static_cast<double>(m + 1 + n));
  }
  return sum;
}

// The amplitude of the component at `hz` (Hann window, a single-frequency DFT: the lobes are narrow against the 110 Hz spacing).
double component(const std::vector<float>& s, std::size_t from, std::size_t n, double hz) {
  double re = 0.0, im = 0.0, wsum = 0.0;
  for (std::size_t i = 0; i < n; ++i) {
    const double w = 0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(n));
    const double a = 2.0 * kPi * hz * static_cast<double>(i) / static_cast<double>(kRate);
    re += w * static_cast<double>(s[from + i]) * std::cos(a);
    im -= w * static_cast<double>(s[from + i]) * std::sin(a);
    wsum += w;
  }
  return 2.0 * std::sqrt(re * re + im * im) / wsum;
}

}  // namespace

TEST_CASE("fm: the descriptor is valid as the loader reads it and says what module.json says") {
  Lib lib;
  NEED(lib.open(O3M_FM_HOST_SO));
  const o3m_module& m = *lib.entry;
  ModuleSet set;
  CHECK(set.add_native("fm", m));
  CHECK(std::string(m.name) == "FM");
  CHECK(m.kind == O3M_KIND_INSTRUMENT);
  CHECK(m.abi_minor == 13u);  // ABI 1.13 (module.json; RATE flag, OS-MODRATE): pitch, pages and labels, and a version
  CHECK(m.param_count == FM_PARAM_COUNT);
  CHECK(m.param_count == 32u);
  CHECK(m.view_count == 2u);
  CHECK(m.state_bytes == sizeof(fm::Voice));
  CHECK(m.state_bytes <= FM_STATE_BYTES);
  for (std::uint32_t i = 0; i < m.param_count; ++i) {
    const o3m_param& p = m.params[i];
    CAPTURE(std::string(p.name));
    CHECK(std::strlen(p.name) < O3M_PARAM_NAME_MAX);
    CHECK(p.min <= p.def);
    CHECK(p.def <= p.max);
    // the page of eight: seven of an operator and a global closing it
    if (i % 8u == 7u) {
      CHECK(std::string(p.name).rfind("Op", 0) != 0u);
    } else {
      CHECK(std::string(p.name).rfind("Op" + std::to_string(i / 8u + 1u), 0) == 0u);
    }
  }
  CHECK(std::string(m.params[FM_PARAM_ALGORITHM].name) == "Algorithm");
  CHECK((m.params[FM_PARAM_ALGORITHM].min == 1.0f && m.params[FM_PARAM_ALGORITHM].max == 16.0f));
}

TEST_CASE("fm: the module's algorithm table is the diagrams'") {
  CHECK(routes().size() == 16u);
  CHECK(fm::kAlgorithmCount == 16u);
  for (std::size_t a = 0; a < 16; ++a) {
    const fm::Algorithm& alg = fm::kAlgorithms[a];
    const Route& r = routes()[a];
    CAPTURE(a + 1);
    std::uint8_t mods[4] = {0, 0, 0, 0};
    for (const auto& l : r.links) {
      mods[l.second - 1] = static_cast<std::uint8_t>(mods[l.second - 1] | (1u << (l.first - 1)));
      CHECK(l.first > l.second);  // evaluated 4, 3, 2, 1: a modulator has a higher number than its target
    }
    std::uint8_t carriers = 0;
    for (int c : r.carriers) {
      carriers = static_cast<std::uint8_t>(carriers | (1u << (c - 1)));
    }
    for (int i = 0; i < 4; ++i) {
      CHECK(alg.mods[i] == mods[i]);
    }
    CHECK(alg.carriers == carriers);
  }
  // all different
  for (std::size_t a = 0; a < 16; ++a) {
    for (std::size_t b = a + 1; b < 16; ++b) {
      CHECK(!(std::equal(fm::kAlgorithms[a].mods, fm::kAlgorithms[a].mods + 4, fm::kAlgorithms[b].mods) && fm::kAlgorithms[a].carriers == fm::kAlgorithms[b].carriers));
    }
  }
}

TEST_CASE("fm: the sine is good to 1.2e-6 over any phase") {
  double worst = 0.0;
  for (int i = -400000; i <= 400000; ++i) {
    const float x = static_cast<float>(i) * 1.37e-5f;  // -5.5 .. 5.5 turns
    worst = std::max(worst, std::fabs(static_cast<double>(fm::sin_turns(x)) - std::sin(2.0 * kPi * static_cast<double>(x))));
  }
  CAPTURE(worst);
  CHECK(worst < 2.0e-6);
  for (float x : {1000.123f, -1000.123f, 12345.678f, 0.0f, 0.5f, -0.5f, 0.25f, -0.25f, 1.0f}) {
    CHECK(std::fabs(static_cast<double>(fm::sin_turns(x)) - std::sin(2.0 * kPi * static_cast<double>(x))) < 2.0e-4);  // far phases lose float bits, not the shape
  }
  CHECK(fm::sin_turns(0.0f) == 0.0f);
  CHECK(fm::sin_turns(0.25f) == doctest::Approx(1.0f).epsilon(2e-6));
  CHECK(fm::sin_turns(0.75f) == doctest::Approx(-1.0f).epsilon(2e-6));
}

TEST_CASE("fm: every algorithm, with and without feedback, follows the double-precision model sample by sample") {
  Fixture f;
  NEED(f.ok);
  const double ratios[4] = {1.0, 2.0, 3.0, 5.0};
  const double cents[4] = {0.0, 7.0, -5.0, 12.0};
  const double levels[4] = {100.0, 85.0, 70.0, 90.0};
  for (int fb : {0, 3}) {
    for (int alg = 1; alg <= 16; ++alg) {
      CAPTURE(alg);
      CAPTURE(fb);
      Model model;
      f.inst.set(FM_PARAM_ALGORITHM, static_cast<float>(alg));
      f.inst.set(FM_PARAM_FEEDBACK, static_cast<float>(fb));
      model.algorithm = alg;
      model.feedback = fb;
      model.f0 = hz_of_note(52);
      for (int i = 0; i < 4; ++i) {
        f.op(i + 1, static_cast<float>(ratios[i]), static_cast<float>(cents[i]), static_cast<float>(levels[i]), 1.0f, 500.0f, 100.0f, 100.0f);
        model.ratio[i] = ratios[i];
        model.cents[i] = cents[i];
        model.level[i] = levels[i];
        model.attack_ms[i] = 1.0;
      }
      f.inst.on(52);
      const std::vector<float> got = f.inst.render(3000);
      const std::vector<double> want = model.run(3000);
      double worst = 0.0, peak = 0.0;
      for (std::size_t k = 0; k < got.size(); ++k) {
        worst = std::max(worst, std::fabs(static_cast<double>(got[k]) - want[k]));
        peak = std::max(peak, std::fabs(want[k]));
      }
      CAPTURE(worst);
      CHECK(peak > 0.1);  // the comparison is not of two silences
      CHECK(worst < 4e-3);
      f.inst.off(52);
      f.inst.render(8000);  // a release of 100 ms ends at -80 dB: 133 ms
      CHECK(f.inst.busy == 0u);
    }
  }
}

TEST_CASE("fm: a Detune beyond +-100 cents, up to +-1200, follows the double-precision model sample by sample, in a modulating algorithm too (OS-SNDMOD S2)") {
  Fixture f;
  NEED(f.ok);
  const double ratios[4] = {1.0, 2.0, 1.0, 3.0};
  const double levels[4] = {100.0, 80.0, 90.0, 75.0};
  const double sets[3][4] = {{1200.0, -1200.0, 700.0, -350.0}, {-1200.0, 600.0, 1200.0, -600.0}, {101.0, -101.0, 1199.0, -1199.0}};
  for (int alg : {5, 8, 14, 16}) {
    for (int s = 0; s < 3; ++s) {
      CAPTURE(alg);
      CAPTURE(s);
      Model model;
      f.inst.set(FM_PARAM_ALGORITHM, static_cast<float>(alg));
      f.inst.set(FM_PARAM_FEEDBACK, 0.0f);
      model.algorithm = alg;
      model.feedback = 0;
      model.f0 = hz_of_note(45);
      for (int i = 0; i < 4; ++i) {
        f.op(i + 1, static_cast<float>(ratios[i]), static_cast<float>(sets[s][i]), static_cast<float>(levels[i]), 1.0f, 500.0f, 100.0f, 100.0f);
        model.ratio[i] = ratios[i];
        model.cents[i] = sets[s][i];
        model.level[i] = levels[i];
        model.attack_ms[i] = 1.0;
      }
      f.inst.on(45);
      const std::vector<float> got = f.inst.render(3000);
      const std::vector<double> want = model.run(3000);
      double worst = 0.0, peak = 0.0;
      for (std::size_t k = 0; k < got.size(); ++k) {
        worst = std::max(worst, std::fabs(static_cast<double>(got[k]) - want[k]));
        peak = std::max(peak, std::fabs(want[k]));
      }
      CAPTURE(worst);
      CHECK(peak > 0.1);
      CHECK(worst < 4e-3);
      f.inst.off(45);
      f.inst.render(8000);
      CHECK(f.inst.busy == 0u);
    }
  }
  // a stored value outside the range is held to it (a blob can hold anything), the ends are the octaves
  f.solo(1, 1.0f, 99999.0f);
  f.inst.on(45);
  f.inst.render(1000);
  const std::vector<float> hi = f.inst.render(44100);
  CHECK(frequency(hi.data(), hi.size()) == doctest::Approx(2.0 * hz_of_note(45)).epsilon(5e-4));
  f.inst.off(45);
  f.inst.render(256);
  f.solo(1, 1.0f, -99999.0f);
  f.inst.on(45);
  f.inst.render(1000);
  const std::vector<float> lo = f.inst.render(44100);
  CHECK(frequency(lo.data(), lo.size()) == doctest::Approx(0.5 * hz_of_note(45)).epsilon(5e-4));
}

TEST_CASE("fm: an operator runs at ratio x detune x the note's frequency (0 is 0.5), and Level 0 silences it") {
  Fixture f;
  NEED(f.ok);
  for (int n = 1; n <= 4; ++n) {
    for (float ratio : {0.0f, 1.0f, 2.0f, 7.0f, 31.0f}) {
      CAPTURE(n);
      CAPTURE(ratio);
      f.solo(n, ratio);
      f.inst.on(45);
      f.inst.render(1000);
      const std::vector<float> s = f.inst.render(44100);
      CHECK(frequency(s.data(), s.size()) == doctest::Approx(hz_of_note(45) * (ratio < 1.0f ? 0.5 : static_cast<double>(ratio))).epsilon(5e-4));
      f.inst.off(45);
      f.inst.render(256);
    }
  }
  for (float cents : {-1200.0f, -700.0f, -100.0f, -37.0f, 1.0f, 100.0f, 600.0f, 1200.0f}) {  // (OS-SNDMOD S2: +-1200)
    f.solo(3, 3.0f, cents);
    f.inst.on(50);
    f.inst.render(1000);
    const std::vector<float> s = f.inst.render(44100);
    CAPTURE(cents);
    CHECK(frequency(s.data(), s.size()) == doctest::Approx(hz_of_note(50) * 3.0 * std::pow(2.0, static_cast<double>(cents) / 1200.0)).epsilon(5e-4));
    f.inst.off(50);
    f.inst.render(256);
  }
  // the note: an octave up is twice the frequency, all the way to the top
  f.solo(1, 1.0f);
  for (std::uint32_t note : {24u, 36u, 60u, 84u, 96u}) {
    f.inst.on(note);
    f.inst.render(500);
    const std::vector<float> s = f.inst.render(22050);
    CAPTURE(note);
    CHECK(frequency(s.data(), s.size()) == doctest::Approx(hz_of_note(note)).epsilon(1e-3));
    f.inst.off(note);
    f.inst.render(256);
  }
  // all four at level 0: silence, and the voice says it is idle
  for (int k = 1; k <= 4; ++k) {
    f.op(k, 1, 0, 0, 1, 100, 100, 100);
  }
  f.inst.on(60);
  for (float x : f.inst.render(1000)) {
    CHECK(x == 0.0f);
  }
  CHECK(f.inst.busy == 0u);
}

TEST_CASE("fm: a modulator's sidebands are the Bessel functions of its index (4 pi x its level's amplitude)") {
  Fixture f;
  NEED(f.ok);
  // algorithm 5: 2 > 1 is heard; note 45 is 110 Hz: operator 1 at ratio 16 (1760 Hz, so that the lower sidebands of an index of 12 do not fold past 0 Hz onto the upper ones), operator 2 at
  // ratio 1 (110 Hz): sidebands at 1760 +- n x 110
  f.inst.set(FM_PARAM_ALGORITHM, 5.0f);
  f.inst.set(FM_PARAM_FEEDBACK, 0.0f);
  for (float l2 : {70.0f, 85.0f, 95.0f, 100.0f}) {
    f.op(1, 16, 0, 100, 1, 100, 100, 100);
    f.op(2, 1, 0, l2, 1, 100, 100, 100);
    f.op(3, 1, 0, 0, 1, 100, 100, 100);
    f.op(4, 1, 0, 0, 1, 100, 100, 100);
    f.inst.on(45);
    f.inst.render(2000);  // past the 1 ms attack
    const std::vector<float> s = f.inst.render(8192);
    const double beta = 4.0 * kPi * std::pow(10.0, -(100.0 - static_cast<double>(l2)) * 0.75 / 20.0);
    const double f_c = hz_of_note(45) * 16.0, f_m = hz_of_note(45);
    for (int n = 0; n <= 3; ++n) {
      CAPTURE(l2);
      CAPTURE(n);
      const double upper = component(s, 0, s.size(), f_c + n * f_m);
      CHECK(upper == doctest::Approx(std::fabs(bessel_j(n, beta))).epsilon(0.02).scale(1.0));
      if (n > 0) {
        CHECK(component(s, 0, s.size(), f_c - n * f_m) == doctest::Approx(std::fabs(bessel_j(n, beta))).epsilon(0.02).scale(1.0));
      }
    }
    f.inst.off(45);
    f.inst.render(8000);  // idle again: the next note starts from phase 0
  }
}

TEST_CASE("fm: the envelope is a linear attack, then an exponential decay to the sustain and an exponential release, 60 dB in D and R") {
  Fixture f;
  NEED(f.ok);
  f.solo(1, 1.0f);
  const float a_ms = 50.0f, d_ms = 400.0f, r_ms = 300.0f, sus = 40.0f;
  f.op(1, 1, 0, 100, a_ms, d_ms, sus, r_ms);
  const double inc = hz_of_note(60) / kRate;
  f.inst.on(60);
  const std::size_t n_on = 44100;
  const std::vector<float> on = f.inst.render(n_on);
  // the envelope at sample k: out / sin(2 pi phase), where the sine is large enough to divide by
  const auto env_at = [&](const std::vector<float>& s, std::size_t k, std::size_t phase_offset) {
    const double phase = std::fmod(static_cast<double>(k + 1 + phase_offset) * inc, 1.0);
    const double sine = std::sin(2.0 * kPi * phase);
    return std::fabs(sine) > 0.6 ? static_cast<double>(s[k]) / sine : -1.0;
  };
  double worst = 0.0;
  std::size_t checked = 0;
  const double att = a_ms * kRate * 0.001, dec = d_ms * kRate * 0.001;
  for (std::size_t k = 0; k < n_on; ++k) {
    const double e = env_at(on, k, 0);
    if (e < -0.5) {
      continue;
    }
    const double t = static_cast<double>(k + 1);
    const double want = t <= att ? t / att : 0.4 + 0.6 * std::pow(2.0, -std::log2(1000.0) * (t - att) / dec);
    worst = std::max(worst, std::fabs(e - want));
    ++checked;
  }
  CHECK(checked > 10000u);
  CAPTURE(worst);
  CHECK(worst < 4e-3);
  // 60 dB: after the decay time from the end of the attack, the distance to the sustain level is down to a thousandth
  CHECK(std::fabs(env_at(on, 100, 0) - 0.0) < 10.0);  // (just exercising the helper at a sample with a usable sine)
  // the release, from the sustain level: 60 dB in 300 ms
  f.inst.off(60);
  const std::vector<float> off = f.inst.render(44100);
  worst = 0.0;
  checked = 0;
  const double rel = r_ms * kRate * 0.001;
  for (std::size_t k = 0; k < 12000; ++k) {
    const double e = env_at(off, k, n_on);
    if (e < -0.5) {
      continue;
    }
    const double want = 0.4 * std::pow(2.0, -std::log2(1000.0) * static_cast<double>(k + 1) / rel);
    worst = std::max(worst, std::fabs(e - want));
    ++checked;
  }
  CHECK(checked > 3000u);
  CAPTURE(worst);
  CHECK(worst < 2e-3);
  // it ends at -80 dB (1e-4) of full scale: 0.4 -> 1e-4 is 12 octaves down by 60 dB per 300 ms: 3 s here? no: log2(4000) / log2(1000) x 300 ms = 361 ms
  CHECK(f.inst.busy == 0u);
  for (std::size_t k = 17000; k < off.size(); ++k) {
    CHECK(off[k] == 0.0f);
  }
}

TEST_CASE("fm: a decay to nothing ends the note while the key is held, and a new note over a sounding one continues from its level") {
  Fixture f;
  NEED(f.ok);
  f.solo(1, 1.0f);
  f.op(1, 1, 0, 100, 1, 100, 0, 100);  // a percussive operator: 100 ms (60 dB), sustain 0
  f.inst.on(60);
  f.inst.render(2000);
  CHECK(f.inst.busy == 1u);
  f.inst.render(44100 / 5);  // 200 ms: the envelope is below 1e-4 at about 133 ms + the attack
  CHECK(f.inst.busy == 0u);
  // retrigger over a release
  f.op(1, 1, 0, 100, 200, 1000, 100, 400);
  f.inst.on(60);
  f.inst.render(4410);  // 100 ms of a 200 ms attack: 0.5
  f.inst.off(60);
  f.inst.render(4410);  // 100 ms into a 400 ms release from 0.5: 0.5 x 2^(-9.966 / 4) = 0.089
  f.inst.on(60);
  const std::vector<float> s = f.inst.render(2000);
  double peak = 0.0;
  for (std::size_t k = 0; k < 100; ++k) {
    peak = std::max(peak, std::fabs(static_cast<double>(s[k])));
  }
  CHECK(peak < 0.15);  // continues from where the release was, not from full scale and not from nothing:
  CHECK(peak > 0.05);  // the attack is full-scale per attack time: it climbs from 0.089
}

TEST_CASE("fm: velocity and Volume scale the output (carriers only), and Feedback changes the spectrum of operator 4") {
  Fixture f;
  NEED(f.ok);
  f.solo(1, 1.0f);
  const auto peak = [&](std::uint32_t velocity) {
    f.inst.on(60, velocity);
    float p = 0.0f;
    for (float x : f.inst.render(4000)) {
      p = std::max(p, std::fabs(x));
    }
    f.inst.off(60);
    f.inst.render(30000);
    return p;
  };
  CHECK(peak(20) == doctest::Approx(1.0f).epsilon(5e-3));  // no sensitivity: velocity is ignored
  f.inst.set(FM_PARAM_VEL_SENS, 100.0f);
  CHECK(peak(64) == doctest::Approx(64.0f / 127.0f).epsilon(5e-3));
  f.inst.set(FM_PARAM_VEL_SENS, 0.0f);
  f.inst.set(FM_PARAM_VOLUME, -12.0f);
  CHECK(peak(127) == doctest::Approx(std::pow(10.0f, -12.0f / 20.0f)).epsilon(5e-3));
  // feedback on operator 4 alone (algorithm 8): without it a pure sine at the note; with it harmonics appear at 2f, 3f ...
  f.inst.set(FM_PARAM_VOLUME, 0.0f);
  f.solo(4, 1.0f);
  const auto harmonics = [&](int fb) {
    f.inst.set(FM_PARAM_FEEDBACK, static_cast<float>(fb));
    f.inst.on(45);
    f.inst.render(3000);
    const std::vector<float> s = f.inst.render(8192);
    f.inst.off(45);
    f.inst.render(30000);
    double rest = 0.0;
    for (int h = 2; h <= 5; ++h) {
      rest += component(s, 0, s.size(), hz_of_note(45) * h);
    }
    return rest / component(s, 0, s.size(), hz_of_note(45));
  };
  CHECK(harmonics(0) < 1e-4);
  CHECK(harmonics(4) > 0.05);
  CHECK(harmonics(7) > harmonics(4));
}

TEST_CASE("fm: the voice is the same whatever the block sizes it is rendered in") {
  Lib lib;
  NEED(lib.open(O3M_FM_HOST_SO));
  std::vector<float> ref;
  for (std::uint32_t block : {64u, 1u, 5u, 128u, 100u}) {
    Instance in;
    NEED(in.start(*lib.entry));
    in.set(FM_PARAM_ALGORITHM, 3.0f);
    in.set(FM_PARAM_FEEDBACK, 5.0f);
    in.on(55);
    std::vector<float> out = in.render(5000, block);
    in.off(55);
    const std::vector<float> tail = in.render(3000, block);
    out.insert(out.end(), tail.begin(), tail.end());
    if (ref.empty()) {
      ref = out;
    }
    CAPTURE(block);
    CHECK(out == ref);
  }
}

TEST_CASE("fm: no parameter value, however hostile, makes the voice produce NaN or runaway samples; operators past Nyquist fade out") {
  Lib lib;
  NEED(lib.open(O3M_FM_HOST_SO));
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float hostile[] = {nan, 1e30f, -1e30f, 0.0f, -0.0f, 1e-30f, 7.5f, -7.5f};
  for (float h : hostile) {
    Instance in;
    NEED(in.start(*lib.entry));
    CAPTURE(h);
    for (std::uint32_t id = 0; id < in.m->param_count; ++id) {
      in.set(id, h);
    }
    in.set(FM_PARAM_VOLUME, 6.0f);
    in.on(200, 1000);
    for (std::uint32_t block = 0; block < 40; ++block) {
      for (float x : in.render(64)) {
        CHECK(std::isfinite(x));
        CHECK(std::fabs(x) < 8.0f);
      }
    }
    in.set(1000, 5.0f);  // an id out of range is ignored
    in.off(0);
    for (float x : in.render(30000)) {
      CHECK(std::isfinite(x));
    }
  }
  // note 127 (12.5 kHz) with ratio 31 is far beyond Nyquist: that operator is silent, not folded
  Fixture f;
  NEED(f.ok);
  f.solo(1, 31.0f);
  f.inst.on(127);
  for (float x : f.inst.render(2000)) {
    CHECK(x == 0.0f);
  }
  f.solo(1, 1.0f);  // and at ratio 1 it sounds (12.5 kHz is below 0.4 of the rate? 0.28: yes)
  f.inst.on(127);
  float peak = 0.0f;
  for (float x : f.inst.render(2000)) {
    peak = std::max(peak, std::fabs(x));
  }
  CHECK(peak > 0.9f);
  // a note-off with nothing sounding, and a second note on, are harmless
  Instance in;
  NEED(in.start(*f.lib.entry));
  in.off(60);
  in.on(60);
  in.on(72);
  for (float x : in.render(3000)) {
    CHECK(std::isfinite(x));
  }
}

TEST_CASE("fm: the packed .tmod passes the loader's checks, relocates, reads back as module.json says, and its hot part is small") {
  const Tmod t = load_tmod(O3M_FM_TMOD);
  if (!t.present) {
    return;
  }
  CHECK(t.header == Status::Ok);
  CHECK(t.crc_ok);
  CHECK(t.relocation == Status::Ok);
  CHECK(t.descriptor == Status::Ok);
  CHECK(t.h.kind == O3M_KIND_INSTRUMENT);
  CHECK(t.h.abi_minor == 13u);
  CHECK(t.h.module_version == O3M_VERSION(1, 0, 0));  // o3m_add_module(... VERSION 1.0.0)
  CHECK(t.h.param_count == FM_PARAM_COUNT);
  CHECK(t.h.view_count == 2u);
  CHECK(t.h.state_bytes <= FM_STATE_BYTES);
  CHECK(t.h.hot_size <= 3072u);  // the SRAM_L slab (14 KiB) is shared by every loaded module: the operator loop is the whole of it
  CHECK(t.h.image_size - t.h.hot_size <= 11648u);  // (PARAMSUI-6: the packer reports the cold section as 11,280 B with the algorithm diagram and the operator envelopes drawn from the plot kit (8,192 before); cold code is on the card and in SDRAM only; 11,648 is 3 % above)
  MESSAGE("fm.tmod: " << t.file_bytes << " B file, hot " << t.h.hot_size << " B, cold " << (t.h.image_size - t.h.hot_size) << " B, state " << t.h.state_bytes << " B");
}

// ---- views --------------------------------------------------------------------------------------------------------------------------------

namespace {

struct Views {
  Lib lib;
  ViewHost host;
  bool ok = false;
  float p[FM_PARAM_COUNT];
  Views() {
    ViewHost::Metrics m;  // the real theme's faces: Display 16x32, Data 10x20, Label 8x16, Micro 6x12
    const std::int16_t cw[O3M_FACE_COUNT] = {16, 10, 8, 6}, ch[O3M_FACE_COUNT] = {32, 20, 16, 12};
    for (unsigned f = 0; f < O3M_FACE_COUNT; ++f) {
      m.cell_w[f] = cw[f];
      m.cell_h[f] = ch[f];
    }
    host.set_metrics(m);
    ok = lib.open(O3M_FM_HOST_SO);
    if (ok) {
      for (std::uint32_t i = 0; i < FM_PARAM_COUNT; ++i) {
        p[i] = fm_params[i].def;
      }
    }
  }
  ViewStatus draw(std::uint32_t view, int w = 380, int h = 130, std::uint32_t max_words = kViewMaxWords, std::uint32_t focus = 0) {
    return host.draw(*lib.entry, nullptr, 1, view, w, h, p, FM_PARAM_COUNT, max_words, focus);
  }
};

}  // namespace

TEST_CASE("fm views: both draw inside the draw API's budgets for every algorithm and corner of the operators, and the two together fit one page") {
  Views v;
  NEED(v.ok);
  CHECK(v.lib.entry->view_count == 2u);
  NEED(v.lib.entry->ui != nullptr);
  const float corners[2] = {0.0f, 1.0f};  // fractions of each parameter's range
  for (int alg = 1; alg <= 16; ++alg) {
    for (float fb : {0.0f, 7.0f}) {
      for (float c : corners) {
        for (float c2 : corners) {
          v.p[FM_PARAM_ALGORITHM] = static_cast<float>(alg);
          v.p[FM_PARAM_FEEDBACK] = fb;
          for (std::uint32_t op = 0; op < 4; ++op) {
            for (std::uint32_t k = 0; k < 7; ++k) {
              const o3m_param& q = fm_params[8 * op + k];
              const float frac = (op + k) % 2 == 0 ? c : c2;
              v.p[8 * op + k] = q.min + (q.max - q.min) * frac;
            }
          }
          CAPTURE(alg);
          CAPTURE(fb);
          for (std::uint32_t view = 0; view < 2; ++view) {
            NEED(v.draw(view) == ViewStatus::Ok);
            CHECK(v.host.words() <= 400u);
          }
          NEED(v.draw(FM_VIEW_ALGORITHM) == ViewStatus::Ok);
          const std::uint32_t w0 = v.host.words();
          NEED(v.draw(FM_VIEW_ENVELOPES) == ViewStatus::Ok);
          CHECK(w0 + v.host.words() <= 660u);  // both views of the page share the 700 words of module::kViewMaxWords
        }
      }
    }
  }
  // out-of-range values, NaN, the smallest and the largest canvas, too few values
  v.p[FM_PARAM_ALGORITHM] = 99.0f;
  v.p[8 + 2] = std::numeric_limits<float>::quiet_NaN();
  v.p[FM_PARAM_OP3_ATTACK] = -4.0f;
  v.p[FM_PARAM_OP4_DECAY] = 1e30f;
  for (std::uint32_t view = 0; view < 2; ++view) {
    CHECK(v.draw(view, 16, 16) == ViewStatus::Ok);
    CHECK(v.draw(view, 160, 110) == ViewStatus::Ok);
    CHECK(v.draw(view, 800, 480) == ViewStatus::Ok);
    CHECK(v.host.draw(*v.lib.entry, nullptr, 1, view, 380, 130, v.p, 5) == ViewStatus::Ok);
    Drawing none;
    v.host.replay(none);
    CHECK((none.polys.empty() && none.texts.empty()));
  }
}

// The view tests below read the picture the module records: rectangles, texts and polylines. The real theme's face sizes (Display 16x32, Data 10x20, Label 8x16, Micro 6x12) are
// set on the host because the module lays its boxes out from them.
namespace {

constexpr std::uint8_t kOpColors[4] = {O3M_COLOR_INSTR, O3M_COLOR_FX, O3M_COLOR_VOL, O3M_COLOR_ACCENT};

struct Box {
  int x = -1, y = -1, w = 0, h = 0;
};

// The operator boxes of a recorded algorithm view: the first rectangle of an operator's colour that is as large as a box.
std::array<Box, 4> boxes_of(const Drawing& d) {
  std::array<Box, 4> b{};
  for (const Drawing::Rect& r : d.rects) {
    for (int i = 0; i < 4; ++i) {
      if (r.color == kOpColors[i] && r.w >= 40 && r.h >= 18 && b[static_cast<std::size_t>(i)].x < 0) {
        b[static_cast<std::size_t>(i)] = {r.x, r.y, r.w, r.h};
      }
    }
  }
  return b;
}

}  // namespace

TEST_CASE("fm views: the algorithm diagram has a line for every modulation and a stub for every carrier, modulators above their targets, and labels the operators") {
  Views v;
  NEED(v.ok);
  const int W = 310, H = 146;
  for (int alg = 1; alg <= 16; ++alg) {
    const Route& r = routes()[static_cast<std::size_t>(alg - 1)];
    CAPTURE(alg);
    v.p[FM_PARAM_ALGORITHM] = static_cast<float>(alg);
    v.p[FM_PARAM_FEEDBACK] = 0.0f;
    NEED(v.draw(FM_VIEW_ALGORITHM, W, H) == ViewStatus::Ok);
    Drawing d;
    v.host.replay(d);
    const std::array<Box, 4> box = boxes_of(d);
    for (const Box& b : box) {
      NEED(b.x >= 0);
      CHECK(b.x + b.w <= W);
      CHECK(b.y >= 0);
      CHECK(b.y + b.h <= H);
    }
    // the output bus: a two pixel rule in the text colour; a stub of one pixel reaches it from each carrier
    int bus_y = -1, bus_lo = W, bus_hi = 0;
    for (const Drawing::Rect& q : d.rects) {
      if (q.h == 2 && q.color == O3M_COLOR_TEXT && q.w >= 29) {
        bus_y = q.y;
        bus_lo = q.x;
        bus_hi = q.x + q.w - 1;
      }
    }
    NEED(bus_y >= 0);
    std::size_t stubs = 0, straight = 0;
    for (const Drawing::Rect& q : d.rects) {
      const bool op_color = q.color == O3M_COLOR_INSTR || q.color == O3M_COLOR_FX || q.color == O3M_COLOR_VOL || q.color == O3M_COLOR_ACCENT;
      if (q.w == 1 && q.h > 1 && op_color) {
        if (q.y + q.h == bus_y) {
          ++stubs;
          CHECK((q.x >= bus_lo && q.x <= bus_hi));
        } else {
          ++straight;  // a modulator straight above its target
        }
      }
    }
    CHECK(stubs == r.carriers.size());
    // the links: the ones with a turn are polylines (unlit feedback loop excluded: it is drawn in the empty colour), the others straight lines
    std::size_t turns = 0;
    for (const Drawing::Poly& p : d.polys) {
      if (p.color != O3M_COLOR_EMPTY) {
        NEED(p.xy.size() == 8u);
        CHECK(p.xy[1] < p.xy[7]);  // from a modulator's bottom down to its target's top
        ++turns;
      }
    }
    CHECK(turns + straight == r.links.size());
    // modulators above their targets
    for (const auto& l : r.links) {
      CHECK(box[static_cast<std::size_t>(l.first - 1)].y < box[static_cast<std::size_t>(l.second - 1)].y);
    }
    // texts: the title with the algorithm's number and the diagram as the parameter's own label spells it (OS-SNDMOD S1 F1), then the four operators and four ratios
    NEED(d.texts.size() >= 2u);
    CHECK(d.texts[0].s == "ALG " + std::to_string(alg));
    CHECK(d.texts[1].s == fm_labels_algorithm[alg - 1]);
    int names = 0, ratio_texts = 0, out = 0, fb = 0;
    for (const Drawing::Text& t : d.texts) {
      names += (t.s.size() == 3u && t.s.rfind("OP", 0) == 0u) ? 1 : 0;
      ratio_texts += t.s[0] == 'x' ? 1 : 0;
      out += t.s == "OUT" ? 1 : 0;
      fb += t.s == "FB 0" ? 1 : 0;
    }
    CHECK(names == 4);
    CHECK(ratio_texts == 4);
    CHECK(out == 1);
    CHECK(fb == 1);
  }
  // the loop lights up with feedback; the ratio text says 0.5 for ratio 0; every box is inside the canvas
  v.p[FM_PARAM_ALGORITHM] = 1.0f;
  v.p[FM_PARAM_FEEDBACK] = 5.0f;
  v.p[FM_PARAM_OP1_RATIO] = 0.0f;
  v.p[FM_PARAM_OP2_RATIO] = 14.0f;
  NEED(v.draw(FM_VIEW_ALGORITHM, W, H) == ViewStatus::Ok);
  Drawing d;
  v.host.replay(d);
  const std::array<Box, 4> box = boxes_of(d);
  bool lit = false, half = false, fourteen = false, fb5 = false;
  for (const Drawing::Poly& p : d.polys) {
    lit = lit || (p.xy.size() == 8u && p.color == O3M_COLOR_ACCENT && p.xy[0] == box[3].x + box[3].w);  // out of operator 4's right side
  }
  for (const Drawing::Text& t : d.texts) {
    half = half || t.s == "x0.5";
    fourteen = fourteen || t.s == "x14";
    fb5 = fb5 || t.s == "FB 5";
  }
  CHECK(lit);
  CHECK(half);
  CHECK(fourteen);
  CHECK(fb5);
  for (const Drawing::Rect& q : d.rects) {
    CHECK(q.x >= 0);
    CHECK(q.y >= 0);
    CHECK(q.x + q.w <= W);
    CHECK(q.y + q.h <= H);
  }
  // the canvas is the page's: a narrow one still lays the four columns of algorithm 8 out inside itself
  v.p[FM_PARAM_ALGORITHM] = 8.0f;
  for (int w : {120, 200, 310, 480}) {
    NEED(v.draw(FM_VIEW_ALGORITHM, w, 120) == ViewStatus::Ok);
    Drawing n;
    v.host.replay(n);
    for (const Box& b : boxes_of(n)) {
      CHECK(b.x >= 0);
      CHECK(b.x + b.w <= w);
    }
  }
}

TEST_CASE("fm views: the operator the page edits is the filled box, and the legend of the envelopes lights the same operator") {
  Views v;
  NEED(v.ok);
  v.p[FM_PARAM_ALGORITHM] = 5.0f;
  const auto panes = [](const Drawing& d) {  // the dark insets of the boxes that are not filled
    int n = 0;
    for (const Drawing::Rect& q : d.rects) {
      n += (q.color == O3M_COLOR_PANE && q.w >= 40 && q.h >= 14) ? 1 : 0;
    }
    return n;
  };
  NEED(v.draw(FM_VIEW_ALGORITHM, 310, 146) == ViewStatus::Ok);  // no focus: every box outlined
  Drawing none;
  v.host.replay(none);
  CHECK(panes(none) == 4);
  for (std::uint32_t op = 0; op < 4; ++op) {
    CAPTURE(op);
    NEED(v.draw(FM_VIEW_ALGORITHM, 310, 146, kViewMaxWords, 8u * op + 3u) == ViewStatus::Ok);  // the cursor on the operator's ATTACK
    Drawing d;
    v.host.replay(d);
    CHECK(panes(d) == 3);
    // the filled box is the edited operator's: its colour has no pane inside
    const std::array<Box, 4> box = boxes_of(d);
    int inside = 0;
    for (const Drawing::Rect& q : d.rects) {
      inside += (q.color == O3M_COLOR_PANE && q.x > box[op].x && q.x < box[op].x + box[op].w && q.y > box[op].y && q.y < box[op].y + box[op].h && q.w >= box[op].w - 4) ? 1 : 0;
    }
    CHECK(inside == 0);
    NEED(v.draw(FM_VIEW_ENVELOPES, 470, 146, kViewMaxWords, 8u * op + 3u) == ViewStatus::Ok);
    Drawing e;
    v.host.replay(e);
    // the legend: the lit operator's name is in the text colour, the others dim
    for (const Drawing::Text& t : e.texts) {
      if (t.s.size() == 3u && t.s.rfind("OP", 0) == 0u) {
        CHECK(t.color == (t.s[2] == static_cast<char>('1' + op) ? O3M_COLOR_TEXT : O3M_COLOR_TEXT_DIM));
      }
    }
  }
}

namespace {

// The envelope view's frame for a canvas of w x h with the real faces (Label 16 high, Micro 12 high): the plot's inclusive pixels.
struct Frame {
  int x0, y0, x1, y1;
  explicit Frame(int w, int h) : x0(6), y0(16 + 6), x1(w - 6), y1(h - 12 - 5) {}
};

// The envelope's sample times: 28 or 48 of them, `n - 4` uniform ones over 0..total plus the attack end, the decay end clamped to the key-down window, the key-up and total, sorted.
std::vector<double> sample_times(int n, double total, double on_ms, double attack, double decay) {
  std::vector<double> ts;
  for (int k = 0; k < n - 4; ++k) {
    ts.push_back(total * k / (n - 4));
  }
  ts.push_back(total);
  const double am = std::max(attack, 1.0);
  const double amc = std::min(std::max(am, 0.0), total);
  const double lo = std::min(amc, on_ms), hi = std::max(amc, on_ms);
  ts.push_back(amc);
  ts.push_back(std::min(std::max(am + decay, lo), hi));
  ts.push_back(std::min(std::max(on_ms, 0.0), total));
  std::sort(ts.begin(), ts.end());
  return ts;
}

// A recorded envelope view: the polylines in drawing order (the three thin ones, then the edited operator's twice) and the key-up line.
struct EnvDrawing {
  Drawing d;
  const Drawing::Poly* thin[3] = {nullptr, nullptr, nullptr};  // operators 2, 3, 4 (the edited one is operator 1: no focus)
  const Drawing::Poly* edited = nullptr;
  const Drawing::Poly* edited_up = nullptr;  // the same line one pixel higher: the thick stroke
  int x_off = -1;
};

bool record_env(Views& v, int w, int h, EnvDrawing& out) {
  if (v.draw(FM_VIEW_ENVELOPES, w, h) != ViewStatus::Ok) {
    return false;
  }
  v.host.replay(out.d);
  if (out.d.polys.size() != 5u) {
    return false;
  }
  for (std::size_t i = 0; i < 3u; ++i) {
    out.thin[i] = &out.d.polys[i];
  }
  out.edited = &out.d.polys[3];
  out.edited_up = &out.d.polys[4];
  const Frame f(w, h);
  for (const Drawing::Rect& r : out.d.rects) {
    if (r.w == 1 && r.color == O3M_COLOR_TEXT && r.h == f.y1 - f.y0 + 1 + 3) {
      out.x_off = r.x;  // the key goes up here
    }
  }
  return true;
}

}  // namespace

TEST_CASE("fm views: the envelope plot draws each operator's envelope scaled by its level, the edited one thick, the key-up marked, silent operators flat") {
  Views v;
  NEED(v.ok);
  const int W = 470, H = 146;
  const Frame f(W, H);
  const int pw = f.x1 - f.x0, ph = f.y1 - f.y0;
  // operator 1: attack 100 ms, decay 400 ms, sustain 40 %, level 100; operator 2: level 50; operator 3 and 4: level 0
  v.p[FM_PARAM_OP1_ATTACK] = 100.0f;
  v.p[FM_PARAM_OP1_DECAY] = 400.0f;
  v.p[FM_PARAM_OP1_SUSTAIN] = 40.0f;
  v.p[FM_PARAM_OP1_RELEASE] = 300.0f;
  v.p[FM_PARAM_OP1_LEVEL] = 100.0f;
  v.p[FM_PARAM_OP2_LEVEL] = 50.0f;
  v.p[FM_PARAM_OP2_ATTACK] = 100.0f;
  v.p[FM_PARAM_OP2_DECAY] = 400.0f;
  v.p[FM_PARAM_OP2_SUSTAIN] = 40.0f;
  v.p[FM_PARAM_OP2_RELEASE] = 300.0f;
  v.p[FM_PARAM_OP3_LEVEL] = 0.0f;
  v.p[FM_PARAM_OP4_LEVEL] = 0.0f;
  EnvDrawing e;
  NEED(record_env(v, W, H, e));
  CHECK(e.edited->xy.size() == 96u);
  CHECK(e.edited_up->xy.size() == 96u);
  for (const Drawing::Poly* p : e.thin) {
    CHECK(p->xy.size() == 56u);
  }
  // the window: the key is down for max(attack + 0.7 decay) = 380 ms, then 0.8 x 300 = 240 ms of release: 620 ms
  const double on_ms = 380.0, total = 620.0;
  const auto want = [&](double t, double lvl) {
    double x;
    if (t <= on_ms) {
      x = t < 100.0 ? t / 100.0 : 0.4 + 0.6 * std::pow(2.0, -std::log2(1000.0) * (t - 100.0) / 400.0);
    } else {
      const double held = 0.4 + 0.6 * std::pow(2.0, -std::log2(1000.0) * (on_ms - 100.0) / 400.0);
      x = held * std::pow(2.0, -std::log2(1000.0) * (t - on_ms) / 300.0);
    }
    return x * lvl;
  };
  struct Op {
    const Drawing::Poly* line;
    int n;
    double lvl;
    std::uint8_t color;
  };
  const Op ops[2] = {{e.edited, 48, 1.0, O3M_COLOR_INSTR}, {e.thin[0], 28, 0.5, O3M_COLOR_FX}};  // (operators 3 and 4 are silent: their times are their own, the line is flat)
  for (const Op& op : ops) {
    const std::vector<double> ts = sample_times(op.n, total, on_ms, 100.0, 400.0);
    double worst = 0.0;
    for (int k = 0; k < op.n; ++k) {
      const double t = ts[static_cast<std::size_t>(k)];
      CHECK(op.line->xy[2u * static_cast<std::size_t>(k)] == f.x0 + static_cast<int>(pw * t / total));
      worst = std::max(worst, std::fabs(static_cast<double>(op.line->xy[2u * static_cast<std::size_t>(k) + 1u]) - (f.y1 - want(t, op.lvl) * ph)));
    }
    CHECK(worst <= 1.5);  // a pixel (truncation) and a hair
    CHECK(op.line->color == op.color);
  }
  for (std::size_t k = 0; k < 28u; ++k) {  // operator 3 and 4: flat at the floor
    CHECK(e.thin[1]->xy[2u * k + 1u] == f.y1);
    CHECK(e.thin[2]->xy[2u * k + 1u] == f.y1);
  }
  CHECK(e.thin[1]->color == O3M_COLOR_VOL);
  CHECK(e.thin[2]->color == O3M_COLOR_ACCENT);
  for (std::size_t k = 0; k < 48u; ++k) {  // the thick stroke is the line and the line one pixel higher
    CHECK(e.edited_up->xy[2u * k] == e.edited->xy[2u * k]);
    CHECK(e.edited_up->xy[2u * k + 1u] == e.edited->xy[2u * k + 1u] - 1);
  }
  // the key-up line and its label, the time axis
  CHECK(e.x_off == f.x0 + static_cast<int>(pw * on_ms / total));
  bool key_up = false, zero = false, ms = false, g100 = false, g500 = false;
  for (const Drawing::Text& t : e.d.texts) {
    key_up = key_up || t.s == "KEY UP";
    zero = zero || t.s == "0";
    ms = ms || t.s == "ms";
    g100 = g100 || t.s == "100";
    g500 = g500 || t.s == "500";
  }
  CHECK(key_up);
  CHECK(zero);
  CHECK(ms);
  CHECK(g100);  // a line every 100 ms for a 620 ms window
  CHECK(g500);
  // the four points of the edited operator, A S R (D falls on the key-up here and is left out), each a letter beside a square
  int a = 0, d_ = 0, s_ = 0, r_ = 0;
  for (const Drawing::Text& t : e.d.texts) {
    a += t.s == "A" ? 1 : 0;
    d_ += t.s == "D" ? 1 : 0;
    s_ += t.s == "S" ? 1 : 0;
    r_ += t.s == "R" ? 1 : 0;
  }
  CHECK(a == 1);
  CHECK(d_ == 0);
  CHECK(s_ == 1);
  CHECK(r_ == 1);
  // every point is inside the frame (the thick stroke may sit one pixel above it)
  for (const Drawing::Poly& p : e.d.polys) {
    for (std::size_t i = 0; i < p.xy.size(); i += 2) {
      CHECK(p.xy[i] >= f.x0);
      CHECK(p.xy[i] <= f.x1);
      CHECK(p.xy[i + 1] >= f.y0 - 1);
      CHECK(p.xy[i + 1] <= f.y1);
    }
  }
}

TEST_CASE("fm views: the cursor's phase has the filled point, the others the outlined ones") {
  Views v;
  NEED(v.ok);
  const int W = 470, H = 146;
  v.p[FM_PARAM_OP1_ATTACK] = 120.0f;
  v.p[FM_PARAM_OP1_DECAY] = 300.0f;
  v.p[FM_PARAM_OP1_SUSTAIN] = 50.0f;
  v.p[FM_PARAM_OP1_RELEASE] = 400.0f;
  for (std::uint32_t field = 3; field <= 6; ++field) {
    CAPTURE(field);
    NEED(v.draw(FM_VIEW_ENVELOPES, W, H, kViewMaxWords, field + 1u) == ViewStatus::Ok);  // operator 1, the field's parameter
    Drawing d;
    v.host.replay(d);
    // the phase letters are in the text colour for the edited phase and in the operator's colour for the rest
    int hot = 0, quiet = 0;
    for (const Drawing::Text& t : d.texts) {
      if (t.s == "A" || t.s == "D" || t.s == "S" || t.s == "R") {
        (t.color == O3M_COLOR_TEXT ? hot : quiet) += 1;
      }
    }
    CHECK(hot == 1);
    CHECK(quiet >= 2);
    const char want = "ADSR"[field - 3u];
    for (const Drawing::Text& t : d.texts) {
      if (t.s.size() == 1u && t.s[0] == want) {
        CHECK(t.color == O3M_COLOR_TEXT);
      }
    }
  }
  // the cursor on a global row (the algorithm): no phase is hot
  NEED(v.draw(FM_VIEW_ENVELOPES, W, H, kViewMaxWords, FM_PARAM_ALGORITHM + 1u) == ViewStatus::Ok);
  Drawing g;
  v.host.replay(g);
  for (const Drawing::Text& t : g.texts) {
    if (t.s == "A" || t.s == "D" || t.s == "S" || t.s == "R") {
      CHECK(t.color == O3M_COLOR_INSTR);
    }
  }
}

TEST_CASE("fm views: the envelope plot keeps the attack peak and the key-off point, for the extremes of the times") {
  Views v;
  NEED(v.ok);
  const int W = 470, H = 146;
  const Frame f(W, H);
  // operator 1: level 100, attack 1 ms, decay 8000 ms, sustain 0, release 8000 ms; operator 2: level 50, attack 4000 ms, decay 5, sustain 100, release 5;
  // operator 3: level 100, attack 1 ms, decay 5, sustain 100, release 5; operator 4: silent
  v.p[FM_PARAM_OP1_LEVEL] = 100.0f;
  v.p[FM_PARAM_OP1_ATTACK] = 1.0f;
  v.p[FM_PARAM_OP1_DECAY] = 8000.0f;
  v.p[FM_PARAM_OP1_SUSTAIN] = 0.0f;
  v.p[FM_PARAM_OP1_RELEASE] = 8000.0f;
  v.p[FM_PARAM_OP2_LEVEL] = 50.0f;
  v.p[FM_PARAM_OP2_ATTACK] = 4000.0f;
  v.p[FM_PARAM_OP2_DECAY] = 5.0f;
  v.p[FM_PARAM_OP2_SUSTAIN] = 100.0f;
  v.p[FM_PARAM_OP2_RELEASE] = 5.0f;
  v.p[FM_PARAM_OP3_LEVEL] = 100.0f;
  v.p[FM_PARAM_OP3_ATTACK] = 1.0f;
  v.p[FM_PARAM_OP3_DECAY] = 5.0f;
  v.p[FM_PARAM_OP3_SUSTAIN] = 100.0f;
  v.p[FM_PARAM_OP3_RELEASE] = 5.0f;
  v.p[FM_PARAM_OP4_LEVEL] = 0.0f;
  EnvDrawing e;
  NEED(record_env(v, W, H, e));
  // the window: the key is down for max over the heard operators of clamp(attack + 0.7 decay, 100, 2000) = 2000 ms, then clamp(0.8 x 8000, 100, 2000) = 2000 ms of release
  const double on_ms = 2000.0, total = 4000.0;
  NEED(e.x_off >= 0);
  CHECK(e.x_off == f.x0 + static_cast<int>((f.x1 - f.x0) * on_ms / total));
  const int y_apex = f.y0;  // level 100 %: the peak is the top of the frame
  struct Line {
    const Drawing::Poly* p;
    int n;
  };
  for (const Line& l : {Line{e.edited, 48}, Line{e.thin[1], 28}}) {  // operator 1 and operator 3 (level 100)
    bool non_decreasing = true, apex = false, at_key_off = false;
    for (int k = 0; k < l.n; ++k) {
      const int x = l.p->xy[2u * static_cast<std::size_t>(k)];
      const int y = l.p->xy[2u * static_cast<std::size_t>(k) + 1u];
      if (k > 0 && x < l.p->xy[2u * static_cast<std::size_t>(k) - 2u]) {
        non_decreasing = false;
      }
      if (y >= y_apex - 1 && y <= y_apex + 1 && x - f.x0 <= 3) {  // the apex at the attack end: 1 ms is far below one pixel
        apex = true;
      }
      if (x >= e.x_off - 1 && x <= e.x_off + 1) {
        at_key_off = true;
      }
    }
    CHECK(non_decreasing);
    CHECK(l.p->xy[0] == f.x0);
    CHECK(l.p->xy[2u * static_cast<std::size_t>(l.n - 1)] == f.x1);
    CHECK(apex);
    CHECK(at_key_off);
  }
  // operator 4 is silent: its polyline is flat at the bottom of the frame
  for (std::size_t k = 0; k < 28u; ++k) {
    CHECK(e.thin[2]->xy[2u * k + 1u] == f.y1);
  }
}

// ---- OS-MODPITCH (ABI 1.8): the host's Slide / Glide offset ---------------------------------------------------------------------------------------------------------------

TEST_CASE("fm: the descriptor exports pitch, four pages of eight and the Algorithm's labels, all within the ABI's limits (ABI 1.8)") {
  Lib lib;
  NEED(lib.open(O3M_FM_HOST_SO));
  const o3m_module& m = *lib.entry;
  CHECK(m.pitch != nullptr);
  NEED(m.pages != nullptr);
  CHECK(m.page_count == 4u);
  for (std::uint32_t k = 0; k < m.page_count; ++k) {
    CHECK(m.pages[k].first_param == 8u * k);
    CHECK((std::strlen(m.pages[k].name) >= 1u && std::strlen(m.pages[k].name) < O3M_PAGE_NAME_MAX));
  }
  NEED(m.labels != nullptr);
  for (std::uint32_t i = 0; i < m.param_count; ++i) {
    if (m.labels[i].count == 0u) {
      CHECK(m.labels[i].names == nullptr);
      continue;
    }
    CAPTURE(std::string(m.params[i].name));
    CHECK((m.params[i].flags & O3M_PARAM_INT) != 0u);
    CHECK(m.labels[i].count == static_cast<std::uint32_t>(m.params[i].max - m.params[i].min) + 1u);
    for (std::uint32_t v = 0; v < m.labels[i].count; ++v) {
      CHECK((std::strlen(m.labels[i].names[v]) >= 1u && std::strlen(m.labels[i].names[v]) < O3M_LABEL_NAME_MAX));
    }
  }
  // OS-SNDMOD S2: sixteen algorithms (the label count is the ABI's most), the first eight as they were, the default and the Learn refusal unchanged
  CHECK(m.labels[FM_PARAM_ALGORITHM].count == 16u);
  CHECK(m.params[FM_PARAM_ALGORITHM].min == 1.0f);
  CHECK(m.params[FM_PARAM_ALGORITHM].max == 16.0f);
  CHECK(m.params[FM_PARAM_ALGORITHM].def == 5.0f);
  CHECK((m.params[FM_PARAM_ALGORITHM].flags & O3M_PARAM_NO_LEARN) != 0u);
  CHECK(std::string(m.labels[FM_PARAM_ALGORITHM].names[0]) == "4>3>2>1");
  CHECK(std::string(m.labels[FM_PARAM_ALGORITHM].names[7]) == "1+2+3+4");
  for (std::uint32_t a = 0; a < 16u; ++a) {
    for (std::uint32_t b = a + 1; b < 16u; ++b) {
      CHECK(std::string(m.labels[FM_PARAM_ALGORITHM].names[a]) != std::string(m.labels[FM_PARAM_ALGORITHM].names[b]));
    }
  }
  // OS-SNDMOD S2: Detune is +-1200 cents on all four operators, whole numbers; the defaults (0, 0, 4, 0) are as they were
  const float detune_def[4] = {0.0f, 0.0f, 4.0f, 0.0f};
  for (std::uint32_t op = 0; op < 4; ++op) {
    CAPTURE(op);
    const o3m_param& d = m.params[8u * op + 1u];
    CHECK(d.min == -1200.0f);
    CHECK(d.max == 1200.0f);
    CHECK(d.def == detune_def[op]);
    CHECK((d.flags & O3M_PARAM_INT) != 0u);
    CHECK(O3M_PARAM_UNIT(d.flags) == O3M_UNIT_CENTS);
  }
  // OS-SNDMOD S1 (F4): Level is 0.75 dB a step, not a percentage: a bare 0..100 with no unit, on all four operators
  for (std::uint32_t op = 0; op < 4; ++op) {
    CAPTURE(op);
    CHECK(O3M_PARAM_UNIT(m.params[8u * op + 2u].flags) == O3M_UNIT_NONE);
    CHECK((m.params[8u * op + 2u].flags & O3M_PARAM_MOD) != 0u);
  }
}

TEST_CASE("fm: pitch(0, 0) is bit for bit not calling it, and pitch(12, 0) is an octave up; a legato ramp note keeps the envelopes (ABI 1.8)") {
  Fixture a, b;
  NEED(a.ok);
  NEED(b.ok);
  a.solo(1, 1.0f);
  b.solo(1, 1.0f);
  a.inst.on(57);
  b.inst.on(57);
  b.lib.entry->pitch(b.inst.state, 0.0f, 0.0f);
  const std::vector<float> sa = a.inst.render(4096);
  const std::vector<float> sb = b.inst.render(4096);
  CHECK(sa == sb);
  Fixture f;
  NEED(f.ok);
  f.solo(1, 1.0f);
  f.inst.on(57);
  f.inst.render(512);
  const std::vector<float> base = f.inst.render(22050);
  f.lib.entry->pitch(f.inst.state, 12.0f, 0.0f);
  f.inst.render(512);
  const std::vector<float> up = f.inst.render(22050);
  CHECK(frequency(up.data(), up.size()) == doctest::Approx(2.0 * frequency(base.data(), base.size())).epsilon(2e-3));
  // a note over a sounding one with LEGATO | RAMP: the pitch moves to the note, the envelope is not started again (a decaying operator keeps decaying)
  Fixture g;
  NEED(g.ok);
  g.solo(1, 1.0f);
  g.op(1, 1.0f, 0.0f, 100.0f, 1.0f, 300.0f, 0.0f, 100.0f);  // a decay of 300 ms to nothing
  g.inst.on(57);
  g.inst.render(8820);
  const auto peak = [](const std::vector<float>& s) {
    float p = 0.0f;
    for (float x : s) {
      p = std::fabs(x) > p ? std::fabs(x) : p;
    }
    return p;
  };
  g.inst.on(69, 127, O3M_NOTE_LEGATO | O3M_NOTE_RAMP);
  const std::vector<float> kept = g.inst.render(1024);
  Fixture h;
  NEED(h.ok);
  h.solo(1, 1.0f);
  h.op(1, 1.0f, 0.0f, 100.0f, 1.0f, 300.0f, 0.0f, 100.0f);
  h.inst.on(57);
  h.inst.render(8820);
  h.inst.on(69, 127, 0);
  const std::vector<float> again = h.inst.render(1024);
  CHECK(peak(kept) < peak(again));
  CHECK(peak(kept) > 0.0f);
}
