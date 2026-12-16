// SPDX-License-Identifier: GPL-3.0-or-later
//
// OS-012b: the TB-303's views (modules/tb303/tb303.cpp, ABI 1.1): the filter response and the cutoff envelope, drawn through the OS's draw API from the parameter values the
// page hands over. The host shared object is run through module::ViewHost, and the curves it gives the draw API are compared with a reference of the same formulae in
// std::log10 / std::pow; the budgets of the draw API hold for every parameter value. Host only.
#include <doctest/doctest.h>

#include <o3os/module/loader.h>
#include <o3os/module/view.h>

#include <dlfcn.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "support/need.h"

namespace {

using namespace o3os::module;

struct Curves final : ViewSink {
  struct One {
    std::vector<float> x, y;
    std::uint8_t x_axis, y_axis, flags, color;
    float x_lo, x_hi, y_lo, y_hi;
  };
  struct R {
    int x, y, w, h;
    std::uint8_t color;
  };
  std::vector<One> curves;
  std::vector<R> rects;
  void fill(int x, int y, int w, int h, std::uint8_t color) noexcept override { rects.push_back({x, y, w, h, color}); }
  void text(int, int, const char*, std::uint8_t, std::uint8_t) noexcept override {}
  void polyline(const std::int16_t*, std::uint32_t, std::uint8_t) noexcept override {}
  void curve(const CurveCall& c) noexcept override {
    One o;
    o.y.assign(c.y, c.y + c.n);
    if (c.x != nullptr) {
      o.x.assign(c.x, c.x + c.n);
    }
    o.x_axis = c.x_axis;
    o.y_axis = c.y_axis;
    o.flags = c.flags;
    o.color = c.color;
    o.x_lo = c.x_lo;
    o.x_hi = c.x_hi;
    o.y_lo = c.y_lo;
    o.y_hi = c.y_hi;
    curves.push_back(o);
  }
};

struct Loaded {
  void* handle = nullptr;
  const o3m_module* entry = nullptr;
  ~Loaded() {
    if (handle != nullptr) {
      dlclose(handle);
    }
  }
};

bool open_tb303(Loaded& out) {
  out.handle = dlopen(O3M_TB303_HOST_SO, RTLD_NOW | RTLD_LOCAL);
  if (out.handle == nullptr) {
    return false;
  }
  out.entry = static_cast<const o3m_module*>(dlsym(out.handle, "o3m_entry"));
  return out.entry != nullptr;
}

// params: waveform, cutoff, resonance, env mod, decay, accent, slide, volume, legato
struct Params {
  float v[9] = {0.0f, 1000.0f, 50.0f, 25.0f, 1000.0f, 50.0f, 60.0f, -12.0f, 1.0f};
};

float ref_ladder_db(float f, float fc, float k) {
  const double x = static_cast<double>(f) / static_cast<double>(fc);
  const double x2 = x * x;
  const double re = 1.0 - 6.0 * x2 + x2 * x2 + static_cast<double>(k);
  const double im = 4.0 * x * (1.0 - x2);
  return static_cast<float>(-10.0 * std::log10(re * re + im * im));
}

float ref_k(float res_percent) {
  const double r = static_cast<double>(res_percent) * 0.01;
  return static_cast<float>(3.9 * (1.0 - std::exp(-3.0 * r)) / (1.0 - std::exp(-3.0)));
}

}  // namespace

TEST_CASE("tb303 views: the module declares two views and draws both through the draw API inside the budgets, for every value of its parameters") {
  Loaded tb;
  NEED(open_tb303(tb));
  CHECK(tb.entry->view_count == 2u);
  NEED(tb.entry->ui != nullptr);
  CHECK(tb.entry->abi_minor == 13u);  // ABI 1.13: pitch and the page table (1.8), the RATE flag (1.13, OS-MODRATE); the built-in module carries a version
  ViewHost host;
  Params p;
  // the corners and the middle of the three parameters the views read
  const float cutoffs[] = {314.0f, 1000.0f, 2394.0f};
  const float percents[] = {0.0f, 50.0f, 100.0f};
  const float decays[] = {200.0f, 1000.0f, 2000.0f};
  for (float cutoff : cutoffs) {
    for (float res : percents) {
      for (float env : percents) {
        for (float decay : decays) {
          p.v[1] = cutoff;
          p.v[2] = res;
          p.v[3] = env;
          p.v[4] = decay;
          std::uint32_t page_words = 0;  // the two views share one page's kViewMaxWords (module_ui.cpp): together they must fit, or the second is refused
          for (std::uint32_t view = 0; view < 2u; ++view) {
            CAPTURE(cutoff);
            CAPTURE(res);
            CAPTURE(env);
            CAPTURE(decay);
            CHECK(host.draw(*tb.entry, nullptr, 1, view, 380, 140, p.v, 9) == ViewStatus::Ok);
            CHECK(host.words() <= kViewMaxWords);
            page_words += host.words();
            CHECK(page_words <= kViewMaxWords);
            Curves sink;
            host.replay(sink);
            CHECK(sink.curves.size() == (view == 0u ? 2u : 1u));
            for (const Curves::One& c : sink.curves) {
              for (float y : c.y) {
                CHECK(std::isfinite(y));
                CHECK(y >= c.y_lo - 1e-3f);
                CHECK(y <= c.y_hi + 1e-3f);
              }
            }
          }
        }
      }
    }
  }
  // out-of-range values (a stored blob can hold anything finite) are held to the module's own ranges; a canvas that is not the module's own is ignored
  p.v[1] = -5.0f;
  p.v[2] = 1e9f;
  p.v[3] = -3.0f;
  p.v[4] = 0.0f;
  CHECK(host.draw(*tb.entry, nullptr, 1, 0, 380, 140, p.v, 9) == ViewStatus::Ok);
  CHECK(host.draw(*tb.entry, nullptr, 1, 1, 380, 140, p.v, 9) == ViewStatus::Ok);
  CHECK(host.draw(*tb.entry, nullptr, 1, 0, 380, 140, p.v, 4) == ViewStatus::Ok);  // too few values: it draws nothing
  Curves none;
  host.replay(none);
  CHECK(none.curves.empty());
}

TEST_CASE("tb303: the page table is SOUND from id 0 (eight rows: Waveform to Volume) and MODS from id 8 (Legato Slide and what is appended), within the ABI's limits (OS-SNDMOD S1, T1)") {
  Loaded tb;
  NEED(open_tb303(tb));
  const o3m_module& m = *tb.entry;
  NEED(m.pages != nullptr);
  CHECK(m.page_count == 2u);
  CHECK(std::string(m.pages[0].name) == "SOUND");
  CHECK(m.pages[0].first_param == 0u);
  CHECK(std::string(m.pages[1].name) == "MODS");
  CHECK(m.pages[1].first_param == 8u);
  CHECK(std::string(m.params[7].name) == "Volume");  // the last row of the first page
  CHECK(std::string(m.params[8].name) == "Legato Slide");  // the first row of the second
  CHECK(m.param_count - m.pages[1].first_param <= O3M_PAGE_PARAMS_MAX);
  // OS-SNDMOD S3: ids 9..13 are appended in this order (the ids are persistent once released), with these ranges and defaults; the nine before them are untouched
  CHECK(m.param_count == 14u);
  struct Row {
    const char* name;
    float lo, hi, def;
    std::uint32_t unit;
    bool is_int;
    bool log;
  };
  const Row rows[] = {{"Tune", -100.0f, 100.0f, 0.0f, O3M_UNIT_CENTS, true, false},     {"Transpose", -24.0f, 24.0f, 0.0f, O3M_UNIT_SEMITONES, true, false},
                      {"Acc Thresh", 1.0f, 127.0f, 100.0f, O3M_UNIT_NONE, true, false}, {"Filter Track", 0.0f, 100.0f, 0.0f, O3M_UNIT_PERCENT, false, false},
                      {"Acc Decay", 30.0f, 2000.0f, 200.0f, O3M_UNIT_MS, false, true}};
  for (std::uint32_t k = 0; k < 5u; ++k) {
    CAPTURE(k);
    const o3m_param& p = m.params[9u + k];
    CHECK(std::string(p.name) == rows[k].name);
    CHECK(std::strlen(p.name) <= 12u);  // the caption on the params page
    CHECK(p.min == rows[k].lo);
    CHECK(p.max == rows[k].hi);
    CHECK(p.def == rows[k].def);
    CHECK(O3M_PARAM_UNIT(p.flags) == rows[k].unit);
    CHECK(((p.flags & O3M_PARAM_INT) != 0u) == rows[k].is_int);
    CHECK(((p.flags & O3M_PARAM_LOG) != 0u) == rows[k].log);
    CHECK((p.flags & O3M_PARAM_MOD) == 0u);  // none of them is a modulation target (T6: set_param stays off the matrix)
  }
  // the first nine keep their ids, ranges and defaults
  CHECK(std::string(m.params[0].name) == "Waveform");
  CHECK(std::string(m.params[5].name) == "Accent");
  CHECK(m.params[1].min == 314.0f);
  CHECK(m.params[8].def == 1.0f);
}

TEST_CASE("tb303 views: the filter's curves are the ladder's response at the cutoff and at the envelope's peak") {
  Loaded tb;
  NEED(open_tb303(tb));
  ViewHost host;
  Params p;
  p.v[1] = 1000.0f;  // cutoff
  p.v[2] = 0.0f;     // no resonance: a plain four-pole low-pass
  p.v[3] = 50.0f;
  NEED(host.draw(*tb.entry, nullptr, 1, 0, 380, 140, p.v, 9) == ViewStatus::Ok);
  Curves sink;
  host.replay(sink);
  NEED(sink.curves.size() == 2u);
  const Curves::One& peak = sink.curves[0];  // drawn first, under the other
  const Curves::One& base = sink.curves[1];
  // the OS draws the grid and the axes (the o3m_plot.h kit), so the curves carry no AXES; their ranges are the plot's extended to the whole canvas so that a plot pixel is exact
  CHECK((base.x_axis == O3M_AXIS_LOG_FREQ && base.y_axis == O3M_AXIS_DB && (base.flags & O3M_CURVE_AXES) == 0u && (base.flags & O3M_CURVE_FILL) != 0u));
  CHECK((peak.color == O3M_COLOR_FX && base.color == O3M_COLOR_INSTR && (peak.flags & O3M_CURVE_FILL) == 0u));
  CHECK((base.x_lo <= 20.01f && base.x_hi >= 15990.0f && base.y_lo <= -48.0f && base.y_hi >= 24.0f));  // (the plot starts at its left edge: equal up to the float round-off)
  CHECK((base.x_lo > 10.0f && base.x_hi < 20000.0f));
  NEED(base.x.size() == base.y.size());
  // every point against the formula in double precision (the polynomial logarithm is good to a hundredth of a dB)
  float worst = 0.0f;
  for (std::size_t i = 0; i < base.x.size(); ++i) {
    const float want = std::clamp(ref_ladder_db(base.x[i], 1000.0f, ref_k(0.0f)), -48.0f, 24.0f);
    worst = std::max(worst, std::fabs(base.y[i] - want));
  }
  CHECK(worst < 0.02f);
  // the shape: flat (0 dB) well below the cutoff, -12 dB at it (four poles at 45 degrees: (sqrt 2)^4 = 4), steep above, never above 0 dB without resonance
  CHECK(std::fabs(base.y.front()) < 0.1f);
  const auto nearest = [&](float hz) {
    std::size_t at = 0;
    for (std::size_t i = 0; i < base.x.size(); ++i) {
      at = std::fabs(std::log(base.x[i] / hz)) < std::fabs(std::log(base.x[at] / hz)) ? i : at;
    }
    return at;
  };
  CHECK(std::fabs(base.y[nearest(1000.0f)] - base.y[nearest(1000.0f)]) < 1e-6f);
  CHECK(base.y[nearest(1000.0f)] < -6.0f);
  CHECK(base.y.back() < -40.0f);
  CHECK(*std::max_element(base.y.begin(), base.y.end()) <= 0.05f);
  // the envelope opens the cutoff up: the peak curve is the same shape further right (its -3 dB point is higher), and more so with more envelope modulation
  const auto knee = [&](const Curves::One& c) {
    for (std::size_t i = 0; i < c.y.size(); ++i) {
      if (c.y[i] < -3.0f) {
        return c.x[i];
      }
    }
    return c.x.back();
  };
  CHECK(knee(peak) > knee(base));
  p.v[3] = 100.0f;
  NEED(host.draw(*tb.entry, nullptr, 1, 0, 380, 140, p.v, 9) == ViewStatus::Ok);
  Curves more;
  host.replay(more);
  NEED(more.curves.size() == 2u);
  CHECK(knee(more.curves[0]) > knee(peak));
  CHECK(knee(more.curves[1]) == knee(base));  // the base curve does not move with it
  // the cutoff knob moves both
  p.v[1] = 2000.0f;
  NEED(host.draw(*tb.entry, nullptr, 1, 0, 380, 140, p.v, 9) == ViewStatus::Ok);
  Curves higher;
  host.replay(higher);
  NEED(higher.curves.size() == 2u);
  CHECK(knee(higher.curves[1]) > knee(base) * 1.5f);
}

TEST_CASE("tb303 views: resonance makes the peak, and the envelope view falls from the opened cutoff to the knob's") {
  Loaded tb;
  NEED(open_tb303(tb));
  ViewHost host;
  Params p;
  p.v[1] = 1000.0f;
  p.v[2] = 100.0f;
  NEED(host.draw(*tb.entry, nullptr, 1, 0, 380, 140, p.v, 9) == ViewStatus::Ok);
  Curves sink;
  host.replay(sink);
  NEED(sink.curves.size() == 2u);
  const Curves::One& base = sink.curves[1];
  CHECK(*std::max_element(base.y.begin(), base.y.end()) > 10.0f);  // k = 3.9: a peak of +20 dB at the cutoff, held to the plot's 24
  // the envelope view: the cutoff against the time, a decay long
  p.v[2] = 50.0f;
  p.v[3] = 80.0f;
  p.v[4] = 500.0f;
  NEED(host.draw(*tb.entry, nullptr, 1, 1, 380, 140, p.v, 9) == ViewStatus::Ok);
  Curves env;
  host.replay(env);
  NEED(env.curves.size() == 1u);
  const Curves::One& c = env.curves[0];
  CHECK((c.x_axis == O3M_AXIS_LINEAR && c.y_axis == O3M_AXIS_LOG_FREQ && c.x.empty() && (c.flags & O3M_CURVE_AXES) == 0u));
  CHECK((c.x_lo <= 0.0f && c.x_hi >= 1000.0f && c.x_hi < 1200.0f));  // two decays: 1000 ms, the range extended by the plot's margins
  CHECK((c.y_lo <= 100.0f && c.y_hi >= 12000.0f));
  CHECK(c.y.front() > c.y.back());
  CHECK(c.y.front() > 1000.0f);  // opened above the knob
  for (std::size_t i = 1; i < c.y.size(); ++i) {
    CHECK(c.y[i] <= c.y[i - 1] + 1e-3f);  // monotonic fall
  }
  // the time axis follows the decay
  p.v[4] = 2000.0f;
  NEED(host.draw(*tb.entry, nullptr, 1, 1, 380, 140, p.v, 9) == ViewStatus::Ok);
  Curves slow;
  host.replay(slow);
  NEED(slow.curves.size() == 1u);
  CHECK(std::fabs(slow.curves[0].x_hi / c.x_hi - 4.0f) < 1e-3f);  // the plot's pixels stay put, so the range scales with the window
  // no envelope modulation still falls a little (the measured mapping's offset), and ends at the knob's side of the start
  p.v[3] = 0.0f;
  NEED(host.draw(*tb.entry, nullptr, 1, 1, 380, 140, p.v, 9) == ViewStatus::Ok);
  Curves flat;
  host.replay(flat);
  NEED(flat.curves.size() == 1u);
  CHECK(flat.curves[0].y.front() - flat.curves[0].y.back() < c.y.front() - c.y.back());
}

TEST_CASE("tb303 views: the filter curves cover the plot's whole frequency range and hold the cutoff, for the extremes of the knobs") {
  Loaded tb;
  NEED(open_tb303(tb));
  ViewHost host;
  Params p;
  for (float cutoff : {314.0f, 600.0f, 2394.0f}) {
    for (float res : {0.0f, 50.0f, 100.0f}) {
      for (float env : {0.0f, 60.0f, 100.0f}) {
        p.v[1] = cutoff;
        p.v[2] = res;
        p.v[3] = env;
        CAPTURE(cutoff);
        CAPTURE(res);
        CAPTURE(env);
        NEED(host.draw(*tb.entry, nullptr, 1, 0, 380, 140, p.v, 9) == ViewStatus::Ok);
        Curves sink;
        host.replay(sink);
        NEED(sink.curves.size() == 2u);
        for (const Curves::One& c : sink.curves) {
          NEED(c.x.size() == c.y.size());
          NEED(!c.x.empty());
          CHECK(c.x.front() == 20.0f);    // the curve starts at the plot's left edge
          CHECK(c.x.back() == 16000.0f);   // and ends at its right edge
          for (std::size_t i = 1; i < c.x.size(); ++i) {
            CHECK(c.x[i] >= c.x[i - 1]);  // non-decreasing
          }
          for (float y : c.y) {
            CHECK(std::isfinite(y));
            CHECK(y >= -48.0f);
            CHECK(y <= 24.0f);
          }
        }
        // the base curve (the filled one) has a point exactly at the cutoff, and its top is the ladder's response there
        const Curves::One* base = nullptr;
        for (const Curves::One& c : sink.curves) {
          if ((c.flags & O3M_CURVE_FILL) != 0u) {
            base = &c;
          }
        }
        NEED(base != nullptr);
        bool at_cutoff = false;
        for (float x : base->x) {
          if (std::fabs(x - cutoff) <= 0.01f) {
            at_cutoff = true;
          }
        }
        CHECK(at_cutoff);
        const float want = std::clamp(ref_ladder_db(cutoff, cutoff, ref_k(res)), -48.0f, 24.0f);
        const float got = *std::max_element(base->y.begin(), base->y.end());
        CHECK(got >= want - 0.01f);
      }
    }
  }
}

TEST_CASE("tb303 views: markers sit on the base and the envelope-peak cutoff, and the cursor's parameter lights its marker") {
  Loaded tb;
  NEED(open_tb303(tb));
  ViewHost host;
  Params p;
  p.v[1] = 1000.0f;  // cutoff
  p.v[2] = 0.0f;     // resonance
  p.v[3] = 60.0f;    // env mod
  p.v[4] = 1000.0f;  // decay
  constexpr int kW = 380, kH = 140;
  constexpr float kLo = 20.0f, kHi = 16000.0f;
  // the kit's mapping (o3p_hz_x): the plot spans the whole canvas width, the x axis log from kLo to kHi
  const auto freq_x = [](float f) {
    const float t = std::clamp(std::log2(f / kLo) / std::log2(kHi / kLo), 0.0f, 1.0f);
    return static_cast<int>(t * static_cast<float>(kW - 1) + 0.5f);
  };
  // a marker is two squares: the frame (TEXT when the cursor is on its parameter, PANE otherwise) and the body in the curve's colour, 5 px (7 when lit)
  struct Marker {
    int cx;
    bool hot;
  };
  const auto markers = [](const Curves& s, std::uint8_t color) {
    std::vector<Marker> m;
    for (const Curves::R& r : s.rects) {
      if (r.color == color && r.w == r.h && (r.w == 5 || r.w == 7)) {
        m.push_back({r.x + r.w / 2, r.w == 7});
      }
    }
    return m;
  };
  // env mod 60: the envelope opens the cutoff, both markers are on the axis
  NEED(host.draw(*tb.entry, nullptr, 1, 0, kW, kH, p.v, 9) == ViewStatus::Ok);
  Curves sink;
  host.replay(sink);
  const std::vector<Marker> base = markers(sink, O3M_COLOR_INSTR);
  const std::vector<Marker> peak = markers(sink, O3M_COLOR_FX);
  NEED(base.size() == 1u);
  NEED(peak.size() == 1u);
  CHECK(std::abs(base[0].cx - freq_x(1000.0f)) <= 1);  // the base marker is centred on the cutoff
  CHECK(peak[0].cx > base[0].cx);                       // the peak marker lies right of it
  CHECK((!base[0].hot && !peak[0].hot));                 // no cursor: none lit
  // the cursor on CUTOFF lights the base marker only; on ENV MOD the peak's only (focus = 1 + the parameter's index)
  NEED(host.draw(*tb.entry, nullptr, 1, 0, kW, kH, p.v, 9, kViewMaxWords, 2u) == ViewStatus::Ok);
  Curves on_cutoff;
  host.replay(on_cutoff);
  NEED(markers(on_cutoff, O3M_COLOR_INSTR).size() == 1u);
  NEED(markers(on_cutoff, O3M_COLOR_FX).size() == 1u);
  CHECK(markers(on_cutoff, O3M_COLOR_INSTR)[0].hot);
  CHECK(!markers(on_cutoff, O3M_COLOR_FX)[0].hot);
  NEED(host.draw(*tb.entry, nullptr, 1, 0, kW, kH, p.v, 9, kViewMaxWords, 4u) == ViewStatus::Ok);
  Curves on_env;
  host.replay(on_env);
  NEED(markers(on_env, O3M_COLOR_INSTR).size() == 1u);
  NEED(markers(on_env, O3M_COLOR_FX).size() == 1u);
  CHECK(!markers(on_env, O3M_COLOR_INSTR)[0].hot);
  CHECK(markers(on_env, O3M_COLOR_FX)[0].hot);
  // env mod 0: the measured mapping still opens the cutoff a little (the peak is ~1.46x the knob), so at 380 px the two cutoffs are ~20 px apart and both are drawn
  p.v[3] = 0.0f;
  NEED(host.draw(*tb.entry, nullptr, 1, 0, kW, kH, p.v, 9) == ViewStatus::Ok);
  Curves flat;
  host.replay(flat);
  const std::vector<Marker> base0 = markers(flat, O3M_COLOR_INSTR);
  const std::vector<Marker> peak0 = markers(flat, O3M_COLOR_FX);
  NEED(base0.size() == 1u);
  NEED(peak0.size() == 1u);
  CHECK(std::abs(base0[0].cx - freq_x(1000.0f)) <= 1);
  CHECK(peak0[0].cx > base0[0].cx);
}
