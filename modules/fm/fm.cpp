// SPDX-License-Identifier: MIT
//
// The FM module (OS-012c): the descriptor and the glue around fm_dsp.h (the voice), and the two views. Written from scratch against the SDK (module/sdk/o3module.h); the descriptor,
// the parameter table and the view ids come from module.json through fm_gen.h (tools/o3m_gen.py). One mono voice an instance.
#include <o3module.h>
#include <o3m_plot.h>

#include "fm_dsp.h"
#include "fm_gen.h"

namespace {

using fm::Voice;

static_assert(sizeof(Voice) <= FM_STATE_BYTES, "module.json: state_bytes is too small for the voice");

int init(void* raw, const o3m_host* host) {
  if (host->size < sizeof(o3m_host)) {
    return 1;
  }
  fm::voice_init(*static_cast<Voice*>(raw), host);
  return 0;
}

void set_param(void* raw, uint32_t id, float value) { fm::voice_set_param(*static_cast<Voice*>(raw), id, value); }

void note_on(void* raw, uint32_t note, uint32_t velocity, uint32_t flags) {
  // A live legato key retriggers like any other (the envelopes continue from where they are). A note the HOST ramps over the one that sounds (a Glide or Slide of the pattern, OS-MODPITCH) keeps
  // the envelopes and only moves the pitch.
  const uint32_t ramp = O3M_NOTE_LEGATO | O3M_NOTE_RAMP;
  fm::voice_note_on(*static_cast<Voice*>(raw), note, velocity, (flags & ramp) == ramp);
}

// ABI 1.8: the Slide and Glide FX of a pattern (module.json "pitch").
void pitch(void* raw, float semitones, float per_frame) { fm::voice_pitch(*static_cast<Voice*>(raw), semitones, per_frame); }

void note_off(void* raw, uint32_t note) {
  (void)note;  // one voice: any note-off releases it
  fm::voice_note_off(*static_cast<Voice*>(raw));
}

void shutdown(void*) {}

O3M_HOT uint32_t render(void* raw, const float* in, float* out, uint32_t frames) {
  (void)in;
  return fm::voice_render(*static_cast<Voice*>(raw), out, frames);
}

// ---- the views (ABI 1.1), drawn from the parameter values the page hands over (canvas->params), never from the voice --------------------------------------------------
// ALGORITHM: the selected algorithm as a diagram, laid out for the canvas it gets: one box an operator (its number, its ratio, a bar for its level; a carrier's border is two pixels, a modulator's
// one), a line from each modulator that turns once in the gap and ends in an arrow on the operator it modulates, a stub from each carrier to the output bus, and the feedback loop of operator 4 (lit
// when Feedback is on). ENVELOPES: the four envelopes in time in one frame, the edited operator's drawn thick with its four points (A, D, S, R) and the others thin, a legend in the operators' colours,
// a time axis in ms and the key-up line. The page tells which operator and which parameter the cursor is on (o3m_canvas.focus, read only when the host's struct is long enough): that operator is the
// filled box and the lit legend entry, and the phase under the cursor has the filled point; without it every box is outlined and operator 1 is the edited one.
// Cost: the algorithm about 200 .. 275 estimated display-list words, the envelopes about 340 .. 380 (no curve primitive: each one with axes costs 200 words, a polyline of 48 points 58); all the views of a
// page share 700 words (module/view.h).

using fm::detail::clampf;

constexpr uint32_t kEnvPoints = 48;      // the edited operator's envelope
constexpr uint32_t kEnvPointsDim = 28;   // the others: one pixel thin, they only need the shape
constexpr uint32_t kOpColor[fm::kOps] = {O3M_COLOR_INSTR, O3M_COLOR_FX, O3M_COLOR_VOL, O3M_COLOR_ACCENT};

// 2^x for the plot: a polynomial of the fraction (error 1e-5), no libm (a view has no host pointer).
float fexp2(float x) {
  x = x < -60.0f ? -60.0f : (x > 60.0f ? 60.0f : x);
  float whole = static_cast<float>(static_cast<int32_t>(x));
  whole = whole > x ? whole - 1.0f : whole;
  const float f = x - whole;
  const float p = 1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * (0.0096181f + f * 0.0013333f))));
  return p * __builtin_bit_cast(float, static_cast<uint32_t>(static_cast<int32_t>(whole) + 127) << 23);
}

uint32_t whole_param(const float* p, uint32_t id, uint32_t lo, uint32_t hi) {
  const float v = clampf(p[id], static_cast<float>(lo), static_cast<float>(hi));
  return static_cast<uint32_t>(v + 0.5f);
}

// What the page's cursor is on, as o3m_canvas.focus carries it: the operator (the page's) and the field in it (0 ratio .. 6 release, 7 the page's closing global parameter). op -1: not known (an older
// host, or a canvas drawn without a page).
struct Focus {
  int32_t op;
  int32_t field;
  bool global(uint32_t id) const { return op >= 0 && field == 7 && static_cast<uint32_t>(op) * 8u + 7u == id; }
};

Focus focus_of(const o3m_canvas* c) {
  Focus f = {-1, -1};
  const int32_t id = o3p_focus(c);
  if (id < 0 || id >= static_cast<int32_t>(FM_PARAM_COUNT)) {
    return f;
  }
  f.op = id >> 3;
  f.field = id & 7;
  return f;
}

// ---- the algorithm: one box an operator, laid out by depth -----------------------------------------------------------------------------------------------------------
// A carrier is on the bottom row, a modulator one row above the highest of the operators it modulates (a source has a higher number than its target); a row's operators sit above what they
// modulate (the mean of their targets), spread by one column each where they would meet. A box holds the operator's number, its ratio and its level; a carrier's border is two pixels, a
// modulator's one; the operator the page edits is filled. A modulator's line leaves its bottom, turns once, and ends in an arrow on the top of the operator it modulates; the carriers' stubs join
// the output bus. Operator 4's feedback loop is on its right, lit when Feedback is on.
void draw_algorithm(o3m_canvas* c, const float* p) {
  const o3m_draw_api* api = c->draw;
  const int32_t W = c->width, H = c->height;
  const Focus fo = focus_of(c);
  const uint32_t a = whole_param(p, FM_PARAM_ALGORITHM, 1, fm::kAlgorithmCount) - 1u;
  const fm::Algorithm& alg = fm::kAlgorithms[a];
  const uint32_t feedback = whole_param(p, FM_PARAM_FEEDBACK, 0, 7);

  // the header: the algorithm's number and diagram on the left, the feedback on the right
  const int32_t lh = o3p_face_h(c, O3M_FACE_LABEL);
  char txt[40];
  uint32_t n = o3p_strcpy(txt, "ALG ");
  n += o3p_utoa(txt + n, a + 1u);
  txt[n] = '\0';
  const bool alg_edit = fo.global(FM_PARAM_ALGORITHM);
  api->text(c, 4, 0, txt, O3M_FACE_LABEL, alg_edit ? O3M_COLOR_ACCENT : O3M_COLOR_TEXT);
  api->text(c, 4 + api->text_width(c, txt, O3M_FACE_LABEL) + 10, 0, fm_labels_algorithm[a], O3M_FACE_LABEL, alg_edit ? O3M_COLOR_ACCENT : O3M_COLOR_TEXT_DIM);
  n = o3p_strcpy(txt, "FB ");
  n += o3p_utoa(txt + n, feedback);
  txt[n] = '\0';
  api->text(c, W - 4 - api->text_width(c, txt, O3M_FACE_LABEL), 0, txt, O3M_FACE_LABEL,
            fo.global(FM_PARAM_FEEDBACK) ? O3M_COLOR_ACCENT : (feedback != 0u ? O3M_COLOR_TEXT : O3M_COLOR_TEXT_DIM));

  // rows by depth
  uint32_t depth[fm::kOps] = {0, 0, 0, 0};
  uint32_t rows = 1;
  for (uint32_t i = 0; i < fm::kOps; ++i) {
    for (uint32_t k = 0; k < i; ++k) {
      if (((alg.mods[k] >> i) & 1u) != 0u && depth[k] + 1u > depth[i]) {
        depth[i] = depth[k] + 1u;
      }
    }
    rows = depth[i] + 1u > rows ? depth[i] + 1u : rows;
  }
  uint32_t cols = 1;
  for (uint32_t r = 0; r < rows; ++r) {
    uint32_t count = 0;
    for (uint32_t i = 0; i < fm::kOps; ++i) {
      count += depth[i] == r ? 1u : 0u;
    }
    cols = count > cols ? count : cols;
  }

  // the sizes: boxes as large as the canvas allows (at most 104 x 36), the rows spread over what the header and the bus leave
  const int32_t top = lh + 4, bus_h = 18;
  const int32_t avail = H - top - bus_h;
  const int32_t WL = W - 14;  // the layout's width: operator 4's feedback loop needs the right edge
  const int32_t colw = WL / static_cast<int32_t>(cols);
  const int32_t bw = o3p_iclamp(colw - 8, 44, 104);
  const int32_t nrows = static_cast<int32_t>(rows);
  int32_t gap = rows >= 4u ? 9 : 12;
  int32_t bh = o3p_imin(36, (avail - (nrows - 1) * gap) / nrows);
  if (bh < 18) {
    bh = 18;
    gap = nrows > 1 ? o3p_imax(4, (avail - nrows * bh) / (nrows - 1)) : 0;
  }
  const int32_t used = nrows * bh + (nrows - 1) * gap;
  const int32_t y_first = top + o3p_imax(0, (avail - used) / 2);  // the top row
  int32_t row_y[fm::kOps];
  for (int32_t r = 0; r < nrows; ++r) {
    row_y[r] = y_first + (nrows - 1 - r) * (bh + gap);  // row 0, the carriers, is the lowest
  }

  // the columns: the carriers centred on the canvas, every other row above the mean of what its operators modulate
  int32_t cx[fm::kOps] = {0, 0, 0, 0};
  for (int32_t r = 0; r < nrows; ++r) {
    uint32_t id[fm::kOps];
    int32_t des[fm::kOps];
    uint32_t m = 0;
    for (uint32_t i = 0; i < fm::kOps; ++i) {
      if (depth[i] == static_cast<uint32_t>(r)) {
        id[m++] = i;
      }
    }
    for (uint32_t k = 0; k < m; ++k) {
      int32_t sum = 0, cnt = 0;
      for (uint32_t t = 0; t < id[k]; ++t) {
        if (((alg.mods[t] >> id[k]) & 1u) != 0u) {
          sum += cx[t];
          ++cnt;
        }
      }
      des[k] = cnt != 0 ? sum / cnt : WL / 2;
    }
    for (uint32_t k = 1; k < m; ++k) {  // insertion sort by the wanted x (stable: equal ones stay in operator order)
      const uint32_t vi = id[k];
      const int32_t vd = des[k];
      uint32_t j = k;
      while (j > 0u && des[j - 1u] > vd) {
        id[j] = id[j - 1u];
        des[j] = des[j - 1u];
        --j;
      }
      id[j] = vi;
      des[j] = vd;
    }
    int32_t x[fm::kOps];
    int32_t sum_des = 0, sum_x = 0;
    for (uint32_t k = 0; k < m; ++k) {
      x[k] = k == 0u ? des[0] : o3p_imax(des[k], x[k - 1u] + colw);
      sum_des += des[k];
      sum_x += x[k];
    }
    const int32_t shift = (sum_des - sum_x) / static_cast<int32_t>(m);
    for (uint32_t k = 0; k < m; ++k) {
      x[k] += shift;
    }
    const int32_t lo = bw / 2 + 2, hi = WL - bw / 2 - 2;
    const int32_t fix = x[0] < lo ? lo - x[0] : (x[m - 1u] > hi ? hi - x[m - 1u] : 0);
    for (uint32_t k = 0; k < m; ++k) {
      cx[id[k]] = x[k] + fix;
    }
  }

  // the lines first (the boxes cover their starts): a modulator's bottom, one turn in the gap, an arrow on its target's top
  int32_t in_gap[fm::kOps] = {0, 0, 0, 0};  // lines with a turn, per gap (the gap above row g)
  int32_t seen[fm::kOps] = {0, 0, 0, 0};
  for (int pass = 0; pass < 2; ++pass) {
    for (uint32_t t = 0; t < fm::kOps; ++t) {
      for (uint32_t s = t + 1u; s < fm::kOps; ++s) {
        if (((alg.mods[t] >> s) & 1u) == 0u) {
          continue;
        }
        const int32_t span = static_cast<int32_t>(depth[s]) - static_cast<int32_t>(depth[t]);
        const int32_t g = span > 1 ? static_cast<int32_t>(depth[s]) - 1 : static_cast<int32_t>(depth[t]);  // a long line turns just under its source
        const int32_t y_src = row_y[depth[s]] + bh;
        const int32_t y_tip = row_y[depth[t]] - 1;
        if (cx[s] == cx[t]) {
          if (pass == 1) {
            o3p_vline(c, cx[s], y_src, y_tip - 3 - y_src, kOpColor[s]);
          }
          continue;
        }
        if (pass == 0) {
          ++in_gap[g];
          continue;
        }
        const int32_t y_top = row_y[g + 1] + bh;  // the gap's top edge
        const int32_t room = row_y[g] - y_top;
        ++seen[g];
        const int32_t y_turn = y_top + room * seen[g] / (in_gap[g] + 1);
        const int16_t xy[8] = {static_cast<int16_t>(cx[s]), static_cast<int16_t>(y_src), static_cast<int16_t>(cx[s]), static_cast<int16_t>(y_turn),
                               static_cast<int16_t>(cx[t]), static_cast<int16_t>(y_turn), static_cast<int16_t>(cx[t]), static_cast<int16_t>(y_tip - 3)};
        api->polyline(c, xy, 4, kOpColor[s]);
      }
    }
  }
  for (uint32_t t = 0; t < fm::kOps; ++t) {  // the arrow heads: four rows, 7 / 5 / 3 / 1 pixels wide
    if (alg.mods[t] == 0u) {
      continue;
    }
    uint32_t src = 0;  // the colour of the first source (the heads of one target overlap)
    for (uint32_t s = t + 1u; s < fm::kOps; ++s) {
      if (((alg.mods[t] >> s) & 1u) != 0u) {
        src = s;
        break;
      }
    }
    const int32_t y_tip = row_y[depth[t]] - 1;
    o3p_hline(c, cx[t] - 3, y_tip - 3, 7, kOpColor[src]);
    o3p_hline(c, cx[t] - 2, y_tip - 2, 5, kOpColor[src]);
    o3p_hline(c, cx[t] - 1, y_tip - 1, 3, kOpColor[src]);
    o3p_hline(c, cx[t], y_tip, 1, kOpColor[src]);
  }

  // the output: each carrier's stub down to the bus, the bus, "OUT" under it
  const int32_t y_bus = H - bus_h + 2;
  int32_t bus_lo = W, bus_hi = 0;
  for (uint32_t i = 0; i < fm::kOps; ++i) {
    if (((alg.carriers >> i) & 1u) != 0u) {
      const int32_t y0 = row_y[depth[i]] + bh;
      o3p_vline(c, cx[i], y0, y_bus - y0, kOpColor[i]);
      bus_lo = o3p_imin(bus_lo, cx[i]);
      bus_hi = o3p_imax(bus_hi, cx[i]);
    }
  }
  const int32_t mid = (bus_lo + bus_hi) / 2;
  bus_lo = o3p_imin(bus_lo, mid - 14);
  bus_hi = o3p_imax(bus_hi, mid + 14);
  api->rect(c, bus_lo, y_bus, bus_hi - bus_lo + 1, 2, O3M_COLOR_TEXT);
  api->text(c, mid - api->text_width(c, "OUT", O3M_FACE_MICRO) / 2, y_bus + 4, "OUT", O3M_FACE_MICRO, O3M_COLOR_TEXT_DIM);

  // the boxes
  // the face: the largest whose "OP4 x0.5" fits the box's width and whose row fits its height
  uint32_t digits = 3;  // the longest ratio text: "x0.5" (4), "x10" .. "x31" (3), "x1" .. "x9" (2)
  for (uint32_t i = 0; i < fm::kOps; ++i) {
    const uint32_t ratio = whole_param(p, 8u * i + 0u, 0, 31);
    const uint32_t len = ratio == 0u ? 4u : (ratio < 10u ? 2u : 3u);
    digits = len > digits ? len : digits;
  }
  uint32_t face = O3M_FACE_MICRO;
  if (bh >= 28 && 3 * api->text_width(c, "0", O3M_FACE_DATA) + static_cast<int32_t>(digits) * api->text_width(c, "0", O3M_FACE_DATA) + 14 <= bw) {
    face = O3M_FACE_DATA;
  } else if (bh >= 22 && 3 * api->text_width(c, "0", O3M_FACE_LABEL) + static_cast<int32_t>(digits) * api->text_width(c, "0", O3M_FACE_LABEL) + 14 <= bw) {
    face = O3M_FACE_LABEL;
  }
  const int32_t fh = o3p_face_h(c, face);
  for (uint32_t i = 0; i < fm::kOps; ++i) {
    const bool carrier = ((alg.carriers >> i) & 1u) != 0u;
    const bool sel = fo.op == static_cast<int32_t>(i);
    const uint32_t color = kOpColor[i];
    const int32_t bx = cx[i] - bw / 2, by = row_y[depth[i]];
    api->rect(c, bx, by, bw, bh, color);
    if (!sel) {
      const int32_t b = carrier ? 2 : 1;
      api->rect(c, bx + b, by + b, bw - 2 * b, bh - 2 * b, O3M_COLOR_PANE);
    }
    const uint32_t ink = sel ? O3M_COLOR_PANE : color;
    const uint32_t ink2 = sel ? O3M_COLOR_PANE : O3M_COLOR_TEXT;
    char num[4] = {'O', 'P', static_cast<char>('1' + i), '\0'};
    const uint32_t ratio = whole_param(p, 8u * i + 0u, 0, 31);
    char rt[8];
    uint32_t m = 0;
    rt[m++] = 'x';
    if (ratio == 0u) {
      m += o3p_strcpy(rt + m, "0.5");
    } else {
      m += o3p_utoa(rt + m, ratio);
    }
    rt[m] = '\0';
    const int32_t two_line = bh >= fh + 12 ? 1 : 0;
    const int32_t bar_h = 3;
    const int32_t ty = two_line != 0 ? by + 3 : by + o3p_imax(1, (bh - 4 - fh) / 2);
    api->text(c, bx + 6, ty, num, face, ink);
    api->text(c, bx + bw - 6 - api->text_width(c, rt, face), ty, rt, face, ink2);
    if (two_line != 0) {  // the level: a track the box's width and the fill of Level / 100
      const int32_t tw = bw - 12;
      const int32_t ly = by + bh - 7;
      api->rect(c, bx + 6, ly, tw, bar_h, sel ? O3M_COLOR_PANE : O3M_COLOR_EMPTY);
      const int32_t fillw = tw * static_cast<int32_t>(whole_param(p, 8u * i + 2u, 0, 100)) / 100;
      if (fillw > 0) {
        api->rect(c, bx + 6, ly, fillw, bar_h, sel ? O3M_COLOR_TEXT : color);
      }
    } else {  // a low box: the level is a line along its bottom edge
      const int32_t fillw = (bw - 8) * static_cast<int32_t>(whole_param(p, 8u * i + 2u, 0, 100)) / 100;
      if (fillw > 0) {
        api->rect(c, bx + 4, by + bh - 4, fillw, 2, sel ? O3M_COLOR_TEXT : color);
      }
    }
  }
  // operator 4's feedback loop on the right of its box: out of its side, down and back in with an arrow head; lit when Feedback is on, a dim ghost when it is off
  {
    const int32_t bx = cx[3] + bw / 2, by = row_y[depth[3]];
    const int32_t y0 = by + bh / 4, y1 = by + bh - bh / 4;
    const uint32_t lc = feedback != 0u ? kOpColor[3] : O3M_COLOR_EMPTY;
    const int16_t loop[8] = {static_cast<int16_t>(bx), static_cast<int16_t>(y0), static_cast<int16_t>(bx + 10), static_cast<int16_t>(y0),
                             static_cast<int16_t>(bx + 10), static_cast<int16_t>(y1), static_cast<int16_t>(bx + 4), static_cast<int16_t>(y1)};
    api->polyline(c, loop, 4, lc);
    o3p_vline(c, bx + 3, y1 - 3, 7, lc);
    o3p_vline(c, bx + 2, y1 - 2, 5, lc);
    o3p_vline(c, bx + 1, y1 - 1, 3, lc);
    o3p_vline(c, bx, y1, 1, lc);
  }
}

// ---- the envelopes ------------------------------------------------------------------------------------------------------------------------------------------------------
// The envelope of one operator at t ms after the key went down, the key released at t_off: the attack is linear, the decay and the release fall by 60 dB per D and R.
float envelope_at(float t, float t_off, float a, float d, float sus, float r) {
  const float am = a > fm::kMinAttackMs ? a : fm::kMinAttackMs;
  const auto held = [&](float tt) {  // up to the release
    if (tt < am) {
      return tt / am;
    }
    return sus + (1.0f - sus) * fexp2(-fm::kLog2Thousand * (tt - am) / d);
  };
  if (t <= t_off) {
    return held(t);
  }
  return held(t_off) * fexp2(-fm::kLog2Thousand * (t - t_off) / r);
}

// The sample times of one envelope: `n - 4` uniform ones over 0..total plus the three breakpoints (the attack end, the decay end, the key-off) and `total`, sorted ascending, so the attack peak
// and the key-off are vertices of the polyline even when they sit far below one pixel of the uniform grid.
void sample_times(float* t, uint32_t n, float total, float on_ms, float a, float d) {
  for (uint32_t k = 0; k < n - 4u; ++k) {
    t[k] = total * static_cast<float>(k) / static_cast<float>(n - 4u);
  }
  t[n - 4u] = total;
  const float am = a > fm::kMinAttackMs ? a : fm::kMinAttackMs;
  const float amc = clampf(am, 0.0f, total);
  const float lo = amc < on_ms ? amc : on_ms;
  const float hi = amc < on_ms ? on_ms : amc;
  t[n - 3u] = amc;
  t[n - 2u] = clampf(am + d, lo, hi);
  t[n - 1u] = clampf(on_ms, 0.0f, total);
  for (uint32_t k = 1u; k < n; ++k) {  // insertion sort, ascending: t[0] == 0, t[n - 1] == total
    const float v = t[k];
    uint32_t j = k;
    while (j > 0u && t[j - 1u] > v) {
      t[j] = t[j - 1u];
      --j;
    }
    t[j] = v;
  }
}

// The four operators' envelopes in one time axis, the edited operator's drawn thick with its four points (A end of attack, D end of decay, S the key-up, R end of release) and the others thin.
// A legend names the operators by the colour the algorithm gives them; the operator the page edits is lit in it, the phase under the cursor has the filled point.
void draw_envelopes(o3m_canvas* c, const float* p) {
  const Focus fo = focus_of(c);
  float a[fm::kOps], d[fm::kOps], s[fm::kOps], r[fm::kOps], lvl[fm::kOps];
  float on_ms = 0.0f, tail_ms = 0.0f;
  for (uint32_t i = 0; i < fm::kOps; ++i) {
    const uint32_t base = 8u * i;
    a[i] = clampf(p[base + 3u], 1.0f, 4000.0f);
    d[i] = clampf(p[base + 4u], 5.0f, 8000.0f);
    s[i] = clampf(p[base + 5u], 0.0f, 100.0f) * 0.01f;
    r[i] = clampf(p[base + 6u], 5.0f, 8000.0f);
    lvl[i] = clampf(p[base + 2u], 0.0f, 100.0f) * 0.01f;
    if (lvl[i] > 0.0f) {  // a silent operator does not set the scale
      on_ms = a[i] + 0.7f * d[i] > on_ms ? a[i] + 0.7f * d[i] : on_ms;
      tail_ms = 0.8f * r[i] > tail_ms ? 0.8f * r[i] : tail_ms;
    }
  }
  on_ms = clampf(on_ms, 100.0f, 2000.0f);
  tail_ms = clampf(tail_ms, 100.0f, 2000.0f);
  const float total = on_ms + tail_ms;

  // the legend row on top (the operator the page edits lit), the plot under it: grid, time axis, the key-up line
  const int32_t lh = o3p_face_h(c, O3M_FACE_LABEL);
  int32_t lx = 4;
  for (uint32_t i = 0; i < fm::kOps; ++i) {
    const char nm[4] = {'O', 'P', static_cast<char>('1' + i), '\0'};
    lx = o3p_chip(c, lx, 0, kOpColor[i], nm, fo.op == static_cast<int32_t>(i));
  }
  o3p_frame f;
  if (!o3p_time_frame(c, &f, lh + 6, total, on_ms, lx + 4)) {
    return;
  }

  // the curves: the others thin, the edited one last, two pixels thick
  const int32_t edit = fo.op >= 0 ? fo.op : 0;
  float t[kEnvPoints], v[kEnvPoints];
  for (uint32_t pass = 0; pass < fm::kOps; ++pass) {
    const uint32_t i = pass == fm::kOps - 1u ? static_cast<uint32_t>(edit) : (pass < static_cast<uint32_t>(edit) ? pass : pass + 1u);
    const bool active = i == static_cast<uint32_t>(edit);
    const uint32_t np = active ? kEnvPoints : kEnvPointsDim;
    sample_times(t, np, total, on_ms, a[i], d[i]);
    for (uint32_t k = 0; k < np; ++k) {
      v[k] = envelope_at(t[k], on_ms, a[i], d[i], s[i], r[i]) * lvl[i];
    }
    o3p_series(c, &f, total, t, v, np, kOpColor[i], active ? 1 : 0, 0.0f, 0.0f);
  }

  // the edited operator's four points: A the end of the attack, D the end of the decay (the 60 dB fall), S the key-up, R the end of the release
  const uint32_t e = static_cast<uint32_t>(edit);
  if (lvl[e] > 0.0f) {
    const float am = a[e] > fm::kMinAttackMs ? a[e] : fm::kMinAttackMs;
    const float pt[4] = {am, am + d[e] < on_ms ? am + d[e] : on_ms, on_ms, on_ms + r[e]};  // (a decay that outlasts the key ends at the key-up)
    static const char* const kPhase[4] = {"A", "D", "S", "R"};
    for (uint32_t k = 0; k < 4u; ++k) {
      if (k == 1u && pt[1] > on_ms - 0.02f * total) {
        continue;  // D falls on the key-up: S says it
      }
      const float tt = clampf(pt[k], 0.0f, total);
      o3p_phase_mark(c, &f, total, tt, envelope_at(tt, on_ms, a[e], d[e], s[e], r[e]) * lvl[e], kOpColor[e], kPhase[k], fo.field == static_cast<int32_t>(3u + k) && fo.field <= 6, k == 0u ? O3P_BELOW_RIGHT : (k == 2u ? O3P_ABOVE_LEFT : O3P_ABOVE_RIGHT));
    }
  }
}

void view_draw(void*, uint32_t view, o3m_canvas* c) {
  if (c == nullptr || c->draw == nullptr || c->params == nullptr || c->param_count < FM_PARAM_COUNT) {
    return;
  }
  if (view == FM_VIEW_ALGORITHM) {
    draw_algorithm(c, c->params);
  } else if (view == FM_VIEW_ENVELOPES) {
    draw_envelopes(c, c->params);
  }
}

const o3m_ui kUi = {O3M_UI_SIZE(FM_ABI_MINOR), nullptr, nullptr, view_draw, nullptr, nullptr};

}  // namespace

extern "C" O3M_EXPORT const o3m_module o3m_entry __attribute__((section(".o3m_entry"))) = {
    FM_ENTRY_HEAD, sizeof(Voice), FM_ENTRY_PARAMS, init, render, set_param, note_on, note_off, shutdown, FM_ENTRY_VIEWS(&kUi), FM_ENTRY_TAIL(pitch), FM_ENTRY_FX,
};
