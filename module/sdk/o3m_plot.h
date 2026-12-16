/* SPDX-License-Identifier: MIT
 *
 * o3m_plot.h: helpers for a module's views (o3module.h's view_draw), header only. The built-in synths draw their graphs with them so that every envelope, oscillator and legend
 * speaks one language: a plot frame with a faint grid and a time axis in ms (or s), the key-up line, the A / D / S / R points with the edited one filled, a thick edited curve over
 * thin others, an oscillator frame with a zero line. Everything goes through the draw API (o3m_draw_api) of the canvas: no heap, no libc, no host call, a bounded number of calls. Each helper
 * says what it costs in the host's estimated display-list words (module/view.h: rect 4, outline 12, text chars + 2, polyline points + 10); a page's views share 700 of them.
 *
 * Faces are 2:1 (Display 16x32, Data 10x20, Label 8x16, Micro 6x12 in the built-in themes): a text row's height is twice a character's width, which the helpers read from the canvas
 * (text_width), so they follow a theme with other faces.
 */
#ifndef O3M_PLOT_H
#define O3M_PLOT_H

#include "o3module.h"

#ifdef __cplusplus
extern "C" {
#endif

static inline int32_t o3p_imin(int32_t a, int32_t b) { return a < b ? a : b; }
static inline int32_t o3p_imax(int32_t a, int32_t b) { return a > b ? a : b; }
static inline int32_t o3p_iclamp(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* The height of a face's text row. */
static inline int32_t o3p_face_h(const o3m_canvas* c, uint32_t face) { return 2 * c->draw->text_width(c, "0", face); }

/* A one pixel line of `len` pixels: a rectangle (4 words). */
static inline void o3p_hline(o3m_canvas* c, int32_t x, int32_t y, int32_t len, uint32_t color) { c->draw->rect(c, x, y, len, 1, color); }
static inline void o3p_vline(o3m_canvas* c, int32_t x, int32_t y, int32_t len, uint32_t color) { c->draw->rect(c, x, y, 1, len, color); }

/* v in decimal at s (no NUL); returns the characters written. */
static inline uint32_t o3p_utoa(char* s, uint32_t v) {
  char tmp[10];
  uint32_t n = 0, i;
  do {
    tmp[n++] = (char)('0' + v % 10u);
    v /= 10u;
  } while (v != 0u && n < 10u);
  for (i = 0; i < n; ++i) {
    s[i] = tmp[n - 1u - i];
  }
  return n;
}

/* The text t at s (no NUL); returns the characters written. */
static inline uint32_t o3p_strcpy(char* s, const char* t) {
  uint32_t n = 0;
  for (; t[n] != '\0'; ++n) {
    s[n] = t[n];
  }
  return n;
}

/* What the page's cursor is on, from o3m_canvas.focus (the parameter number + 1, 0 for none or an older host): the parameter number or -1. */
static inline int32_t o3p_focus(const o3m_canvas* c) {
  if (c->struct_size < __builtin_offsetof(o3m_canvas, focus) + sizeof(uint32_t) || c->focus == 0u) {
    return -1;
  }
  return (int32_t)(c->focus - 1u);
}

/* ---- a time plot -------------------------------------------------------------------------------------------------------------------------------------------------------------- */

/* The plot's inclusive pixels. */
typedef struct o3p_frame {
  int32_t x0, y0, x1, y1;
} o3p_frame;

/* The pieces of a time plot, in the order they are drawn: o3p_time_plot (the frame's pixels: from row y0 down to the canvas's bottom less the label strip), o3p_time_grid (underlay: a line every
 * 50 .. 20000 ms so that there are at most seven, the 50 % level), the curves (o3p_fill first, then o3p_series on top), o3p_time_axis (the floor, the left rule, the time labels in ms (in s from 5 s) with
 * "0" and the unit at the ends, and the key-up line with its "KEY UP" label above the frame, clear of anything to the left of `label_min_x`). o3p_time_frame does plot + grid + axis for views
 * that draw no fill. The first returns 0 for a canvas too small to draw on (draw nothing then). About 60 .. 90 words for the three. */
static inline int o3p_time_plot(o3m_canvas* c, o3p_frame* f, int32_t y0, float total_ms) {
  f->x0 = 6;
  f->x1 = c->width - 6;
  f->y0 = y0;
  f->y1 = c->height - o3p_face_h(c, O3M_FACE_MICRO) - 5;
  return f->x1 - f->x0 >= 40 && f->y1 - f->y0 >= 24 && total_ms > 0.0f;
}

/* Only the vertical time lines of the grid (a plot whose level axis is not 0..1 draws its own horizontals). */
static inline void o3p_time_vgrid(o3m_canvas* c, const o3p_frame* f, float total_ms) {
  static const int32_t kSteps[] = {50, 100, 200, 250, 500, 1000, 2000, 5000, 10000, 20000};
  const int32_t pw = f->x1 - f->x0, ph = f->y1 - f->y0;
  int32_t step = kSteps[9], tv, i;
  for (i = 0; i < 10; ++i) {
    if (total_ms / (float)kSteps[i] <= 7.0f) {
      step = kSteps[i];
      break;
    }
  }
  for (tv = step; (float)tv < total_ms - 0.2f * (float)step; tv += step) {
    o3p_vline(c, f->x0 + (int32_t)((float)pw * (float)tv / total_ms), f->y0, ph + 1, O3M_COLOR_EMPTY);
  }
}

static inline void o3p_time_grid(o3m_canvas* c, const o3p_frame* f, float total_ms) {
  o3p_hline(c, f->x0, f->y0 + (f->y1 - f->y0) / 2, f->x1 - f->x0 + 1, O3M_COLOR_EMPTY);
  o3p_time_vgrid(c, f, total_ms);
}

/* `cover`: the fill of an o3p_fill reached the canvas's bottom (the host fills a curve down to the data area's edge); a pane-coloured band hides it under the floor before the labels go on. */
static inline void o3p_time_axis(o3m_canvas* c, const o3p_frame* f, float total_ms, float on_ms, int32_t label_min_x, int cover) {
  static const int32_t kSteps[] = {50, 100, 200, 250, 500, 1000, 2000, 5000, 10000, 20000};
  const o3m_draw_api* api = c->draw;
  const int32_t mh = o3p_face_h(c, O3M_FACE_MICRO);
  const int use_s = total_ms >= 5000.0f;
  const int32_t pw = f->x1 - f->x0, ph = f->y1 - f->y0;
  int32_t step = kSteps[9], tv, i, x, kw;
  for (i = 0; i < 10; ++i) {
    if (total_ms / (float)kSteps[i] <= 7.0f) {
      step = kSteps[i];
      break;
    }
  }
  if (cover) {
    api->rect(c, 0, f->y1 + 2, c->width, c->height - f->y1 - 2, O3M_COLOR_PANE);
  }
  for (tv = step; (float)tv < total_ms - 0.2f * (float)step; tv += step) {
    char lab[8];
    uint32_t n;
    int32_t tw;
    x = f->x0 + (int32_t)((float)pw * (float)tv / total_ms);
    n = o3p_utoa(lab, (uint32_t)(use_s ? tv / 1000 : tv));
    lab[n] = '\0';
    tw = api->text_width(c, lab, O3M_FACE_MICRO);
    if (x + tw / 2 < f->x1 - 14) {
      api->text(c, x - tw / 2, f->y1 + 4, lab, O3M_FACE_MICRO, O3M_COLOR_TEXT_DIM);
    }
  }
  o3p_hline(c, f->x0, f->y1 + 1, pw + 1, O3M_COLOR_TEXT_DIM);
  o3p_vline(c, f->x0 - 1, f->y0, ph + 2, O3M_COLOR_TEXT_DIM);
  api->text(c, f->x0, f->y1 + 4, "0", O3M_FACE_MICRO, O3M_COLOR_TEXT_DIM);
  {
    const char* unit = use_s ? "s" : "ms";
    api->text(c, f->x1 - api->text_width(c, unit, O3M_FACE_MICRO) + 1, f->y1 + 4, unit, O3M_FACE_MICRO, O3M_COLOR_TEXT_DIM);
  }
  if (on_ms >= 0.0f) { /* a negative on_ms: a plot with no key (no line, no label) */
    x = f->x0 + (int32_t)((float)pw * on_ms / total_ms);
    o3p_vline(c, x, f->y0 - 3, ph + 4, O3M_COLOR_TEXT);
    kw = api->text_width(c, "KEY UP", O3M_FACE_MICRO);
    api->text(c, o3p_imax(label_min_x, o3p_imin(x - kw / 2, f->x1 - kw)), f->y0 - 4 - mh + 1, "KEY UP", O3M_FACE_MICRO, O3M_COLOR_TEXT);
  }
}

static inline int o3p_time_frame(o3m_canvas* c, o3p_frame* f, int32_t y0, float total_ms, float on_ms, int32_t label_min_x) {
  if (!o3p_time_plot(c, f, y0, total_ms)) {
    return 0;
  }
  o3p_time_grid(c, f, total_ms);
  o3p_time_axis(c, f, total_ms, on_ms, label_min_x, 0);
  return 1;
}

/* ---- maths without libm (a view has no host table): log2 by the exponent and the series of atanh on the mantissa (error below 3e-6), 2^x by the polynomial of the fraction (below 2e-6) -------------- */
static inline float o3p_log2f(float x) {
  const uint32_t b = __builtin_bit_cast(uint32_t, x);
  const float m = __builtin_bit_cast(float, (b & 0x007FFFFFu) | 0x3F800000u); /* 1 .. 2 */
  const float t = (m - 1.0f) / (m + 1.0f);
  const float t2 = t * t;
  return (float)((int32_t)(b >> 23) - 127) + 2.8853901f * t * (1.0f + t2 * (0.33333333f + t2 * (0.2f + t2 * 0.14285714f)));
}

static inline float o3p_exp2f(float x) {
  float whole, f, p;
  x = x < -60.0f ? -60.0f : (x > 60.0f ? 60.0f : x);
  whole = (float)(int32_t)x;
  whole = whole > x ? whole - 1.0f : whole;
  f = x - whole;
  p = 1.0f + f * (0.69314718f + f * (0.24022651f + f * (0.05550411f + f * (0.00961813f + f * (0.00133336f + f * 0.00015403f)))));
  return p * __builtin_bit_cast(float, (uint32_t)((int32_t)whole + 127) << 23);
}

/* ---- a curve registered to the plot ------------------------------------------------------------------------------------------------------------------------------------------ */

/* A series through the host's curve primitive, mapped so that x_lo..x_hi land exactly on the plot's x0..x1 and y_lo..y_hi on y1..y0 (axes O3M_AXIS_LINEAR / O3M_AXIS_LOG_FREQ / O3M_AXIS_DB: a log axis
 * is extended in its log domain). The host draws a curve over the whole canvas (no O3M_CURVE_AXES: those cost 200 words and fix the plot's margins), so a plot's pixels and a module's own marks agree
 * to the pixel. `x` may be NULL (the points spread evenly over x_lo..x_hi). `fill`: the host's translucent fill under it, which reaches the canvas's bottom: follow the curves with the plot's
 * axis call with cover = 1. 2 n + 16 words. */
static inline void o3p_curve(o3m_canvas* c, const o3p_frame* f, uint32_t x_axis, uint32_t y_axis, float x_lo, float x_hi, float y_lo, float y_hi, const float* x, const float* y, uint32_t n,
                             uint32_t color, int fill) {
  o3m_curve cv;
  const float W1 = (float)(c->width - 1), H1 = (float)(c->height - 1);
  float dxl = x_axis == O3M_AXIS_LOG_FREQ ? o3p_log2f(x_lo) : x_lo, dxh = x_axis == O3M_AXIS_LOG_FREQ ? o3p_log2f(x_hi) : x_hi;
  float dyl = y_axis == O3M_AXIS_LOG_FREQ ? o3p_log2f(y_lo) : y_lo, dyh = y_axis == O3M_AXIS_LOG_FREQ ? o3p_log2f(y_hi) : y_hi;
  const float kx = (dxh - dxl) / (float)(f->x1 - f->x0);
  const float ky = (dyh - dyl) / (float)(f->y1 - f->y0); /* per pixel upwards */
  const float exl = dxl + (0.0f - (float)f->x0) * kx, exh = dxl + (W1 - (float)f->x0) * kx;
  const float eyl = dyl + ((float)f->y1 - H1) * ky, eyh = dyl + (float)f->y1 * ky;
  o3m_curve_set(&cv, x, y, n, x_axis, y_axis, x_axis == O3M_AXIS_LOG_FREQ ? o3p_exp2f(exl) : exl, x_axis == O3M_AXIS_LOG_FREQ ? o3p_exp2f(exh) : exh,
                y_axis == O3M_AXIS_LOG_FREQ ? o3p_exp2f(eyl) : eyl, y_axis == O3M_AXIS_LOG_FREQ ? o3p_exp2f(eyh) : eyh, fill ? O3M_CURVE_FILL : 0u, color);
  c->draw->curve(c, &cv);
}

/* The soft fill (or just the line) of a time series (t ms ascending, v 0..1) in an o3p_time_plot frame. */
static inline void o3p_fill(o3m_canvas* c, const o3p_frame* f, float total_ms, const float* t, const float* v, uint32_t n, uint32_t color) {
  o3p_curve(c, f, O3M_AXIS_LINEAR, O3M_AXIS_LINEAR, 0.0f, total_ms, 0.0f, 1.0f, t, v, n, color, 1);
}

/* The pixel of a time and of a level 0..1 in the plot. */
static inline int32_t o3p_time_x(const o3p_frame* f, float t_ms, float total_ms) { return f->x0 + (int32_t)((float)(f->x1 - f->x0) * t_ms / total_ms); }
static inline int32_t o3p_level_y(const o3p_frame* f, float v) {
  const float c = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
  return f->y1 - (int32_t)(c * (float)(f->y1 - f->y0));
}

/* A series as one polyline: t[0..n) in ms ascending, v[0..n) levels 0..1, n at most 64. With t_hi > t_lo only the samples of that time span are drawn (a segment of the envelope: the
 * caller puts the segment's ends among the samples). `thick`: a second pass one pixel higher. points + 10 words a pass. */
static inline void o3p_series(o3m_canvas* c, const o3p_frame* f, float total_ms, const float* t, const float* v, uint32_t n, uint32_t color, int thick, float t_lo, float t_hi) {
  int16_t xy[128];
  uint32_t k, m = 0;
  const int ranged = !(t_lo == 0.0f && t_hi == 0.0f);  /* (0, 0) is the whole series; any other range draws only its span, and a span with no length draws nothing */
  if (ranged && !(t_hi > t_lo)) {
    return;
  }
  for (k = 0; k < n && k < 64u; ++k) {
    if (ranged && (t[k] < t_lo - 0.001f || t[k] > t_hi + 0.001f)) {
      continue;
    }
    xy[2u * m] = (int16_t)o3p_time_x(f, t[k], total_ms);
    xy[2u * m + 1u] = (int16_t)o3p_level_y(f, v[k]);
    ++m;
  }
  if (m < 2u) {
    return;
  }
  c->draw->polyline(c, xy, m, color);
  if (thick) {
    for (k = 0; k < m; ++k) {
      xy[2u * k + 1u] = (int16_t)(xy[2u * k + 1u] - 1);
    }
    c->draw->polyline(c, xy, m, color);
  }
}

/* A point of an envelope: a square in the curve's colour (filled white and larger when `hot`, the point the cursor edits) and its letter beside it. 8 + letter words. */
/* `place`: where the letter goes: O3P_ABOVE_RIGHT (D, R: the curve runs away below), O3P_ABOVE_LEFT (S: the sustain line comes in from the left), O3P_BELOW_RIGHT (A: the peak, the decay falls away under the letter's row). */
#define O3P_ABOVE_RIGHT 0
#define O3P_ABOVE_LEFT 1
#define O3P_BELOW_RIGHT 2
static inline void o3p_phase_mark(o3m_canvas* c, const o3p_frame* f, float total_ms, float t_ms, float v, uint32_t color, const char* letter, int hot, int place) {
  const o3m_draw_api* api = c->draw;
  const int32_t mh = o3p_face_h(c, O3M_FACE_MICRO);
  const int32_t half = hot ? 4 : 3;
  const int32_t px = o3p_time_x(f, t_ms < 0.0f ? 0.0f : (t_ms > total_ms ? total_ms : t_ms), total_ms);
  const int32_t py = o3p_level_y(f, v);
  const int32_t lw = api->text_width(c, letter, O3M_FACE_MICRO);
  int32_t ly = py - half - mh - 2, lx;
  api->rect(c, px - half, py - half, 2 * half + 1, 2 * half + 1, hot ? O3M_COLOR_TEXT : O3M_COLOR_PANE);
  api->rect(c, px - half + 1, py - half + 1, 2 * half - 1, 2 * half - 1, color);
  ly = ly < f->y0 - 1 ? f->y0 - 1 : ly;
  lx = place == O3P_ABOVE_LEFT ? px - lw - half - 3 : px + half + 4;
  if (place == O3P_BELOW_RIGHT) {
    ly = py + half + 3;
  }
  api->text(c, o3p_iclamp(lx, f->x0, f->x1 - lw), ly, letter, O3M_FACE_MICRO, hot ? O3M_COLOR_TEXT : color);
}

/* A legend chip: a square in `color` (hollow unless `lit`) and the name in the Label face (bright when lit); returns the x for the next chip. About 15 words. */
static inline int32_t o3p_chip(o3m_canvas* c, int32_t x, int32_t y, uint32_t color, const char* name, int lit) {
  const o3m_draw_api* api = c->draw;
  const int32_t lh = o3p_face_h(c, O3M_FACE_LABEL);
  api->rect(c, x, y + (lh - 8) / 2 + 1, 8, 8, color);
  if (!lit) {
    api->rect(c, x + 2, y + (lh - 8) / 2 + 3, 4, 4, O3M_COLOR_PANE);
  }
  api->text(c, x + 12, y, name, O3M_FACE_LABEL, lit ? O3M_COLOR_TEXT : O3M_COLOR_TEXT_DIM);
  return x + 12 + api->text_width(c, name, O3M_FACE_LABEL) + 12;
}

/* ---- a frequency response plot (log Hz across, dB up) ------------------------------------------------------------------------------------------------------------------- */

/* The frame: the canvas's whole width (x0 = 0 .. W - 1: the dB labels sit inside it, at the left), from row y0 down to the canvas's bottom less the label strip. */
static inline int o3p_freq_plot(o3m_canvas* c, o3p_frame* f, int32_t y0) {
  f->x0 = 0;
  f->x1 = c->width - 1;
  f->y0 = y0;
  f->y1 = c->height - o3p_face_h(c, O3M_FACE_MICRO) - 5;
  return f->x1 - f->x0 >= 40 && f->y1 - f->y0 >= 24;
}

static inline int32_t o3p_hz_x(const o3p_frame* f, float lo, float hi, float hz) {
  const float t = o3p_log2f((hz < lo ? lo : (hz > hi ? hi : hz)) / lo) / o3p_log2f(hi / lo);
  return f->x0 + (int32_t)(t * (float)(f->x1 - f->x0) + 0.5f);
}

static inline int32_t o3p_db_y(const o3p_frame* f, float db_lo, float db_hi, float db) {
  const float t = ((db < db_lo ? db_lo : (db > db_hi ? db_hi : db)) - db_lo) / (db_hi - db_lo);
  return f->y1 - (int32_t)(t * (float)(f->y1 - f->y0) + 0.5f);
}

/* Underlay: a line at each decade (100 Hz, 1 kHz, 10 kHz) and each 12 dB, the 0 dB line brighter, the dB labels (every 24) inside at the left. About 60 words. */
static inline void o3p_freq_grid(o3m_canvas* c, const o3p_frame* f, float lo, float hi, float db_lo, float db_hi) {
  static const float kHz[3] = {100.0f, 1000.0f, 10000.0f};
  const int32_t mh = o3p_face_h(c, O3M_FACE_MICRO);
  int32_t i;
  float db;
  for (i = 0; i < 3; ++i) {
    if (kHz[i] > lo && kHz[i] < hi) {
      o3p_vline(c, o3p_hz_x(f, lo, hi, kHz[i]), f->y0, f->y1 - f->y0 + 1, O3M_COLOR_EMPTY);
    }
  }
  for (db = db_lo; db <= db_hi + 0.01f; db += 12.0f) {
    const int32_t y = o3p_db_y(f, db_lo, db_hi, db);
    const int zero = db > -0.5f && db < 0.5f;
    o3p_hline(c, f->x0, y, f->x1 - f->x0 + 1, zero ? O3M_COLOR_TEXT_DIM : O3M_COLOR_EMPTY);
    if (((int32_t)(db - db_lo + 0.5f)) % 24 == 0 && y - mh - 1 >= f->y0 - 1) {
      char lab[6];
      uint32_t n = 0;
      int32_t v = (int32_t)(db < 0.0f ? db - 0.5f : db + 0.5f);
      if (v > 0) {
        lab[n++] = '+';
      } else if (v < 0) {
        lab[n++] = '-';
        v = -v;
      }
      n += o3p_utoa(lab + n, (uint32_t)v);
      lab[n] = '\0';
      c->draw->text(c, f->x0 + 2, y - mh - 1, lab, O3M_FACE_MICRO, O3M_COLOR_TEXT_DIM);
    }
  }
}

/* The floor, the frequency labels (100, 1K, 10K) under it and "HZ" at the right end; `cover` as in o3p_time_axis (after a fill). About 30 words. */
static inline void o3p_freq_axis(o3m_canvas* c, const o3p_frame* f, float lo, float hi, int cover) {
  static const float kHz[3] = {100.0f, 1000.0f, 10000.0f};
  static const char* const kName[3] = {"100", "1K", "10K"};
  const o3m_draw_api* api = c->draw;
  int32_t i;
  if (cover) {
    api->rect(c, 0, f->y1 + 2, c->width, c->height - f->y1 - 2, O3M_COLOR_PANE);
  }
  o3p_hline(c, f->x0, f->y1 + 1, f->x1 - f->x0 + 1, O3M_COLOR_TEXT_DIM);
  for (i = 0; i < 3; ++i) {
    if (kHz[i] > lo && kHz[i] < hi) {
      const int32_t x = o3p_hz_x(f, lo, hi, kHz[i]);
      api->text(c, x - api->text_width(c, kName[i], O3M_FACE_MICRO) / 2, f->y1 + 4, kName[i], O3M_FACE_MICRO, O3M_COLOR_TEXT_DIM);
    }
  }
  api->text(c, f->x1 - api->text_width(c, "HZ", O3M_FACE_MICRO) + 1, f->y1 + 4, "HZ", O3M_FACE_MICRO, O3M_COLOR_TEXT_DIM);
}

/* "845 HZ", "1.1 KHZ", "12 KHZ" into s (no NUL); returns the characters. */
static inline uint32_t o3p_hz_text(char* s, float hz) {
  uint32_t n = 0;
  if (hz < 1000.0f) {
    n += o3p_utoa(s, (uint32_t)(hz + 0.5f));
    n += o3p_strcpy(s + n, " HZ");
  } else {
    const uint32_t tenths = (uint32_t)(hz * 0.01f + 0.5f); /* kHz x 10 */
    n += o3p_utoa(s, tenths / 10u);
    if (tenths < 100u) {
      s[n++] = '.';
      n += o3p_utoa(s + n, tenths % 10u);
    }
    n += o3p_strcpy(s + n, " KHZ");
  }
  return n;
}

/* A marked point: a drop line from the dot to the floor (the curve's colour, dim), the square dot (larger, white inside, when `hot`: the parameter under the cursor) and `label` beside it, kept
 * inside the plot. `above`: the label above the dot (else below it). About 25 words. */
static inline void o3p_marker(o3m_canvas* c, const o3p_frame* f, int32_t x, int32_t y, uint32_t color, int hot, const char* label, int above) {
  const o3m_draw_api* api = c->draw;
  const int32_t half = hot ? 4 : 3;
  const int32_t mh = o3p_face_h(c, O3M_FACE_MICRO);
  const int32_t lw = label != 0 ? api->text_width(c, label, O3M_FACE_MICRO) : 0;
  if (y + half + 1 < f->y1) {
    o3p_vline(c, x, y + half + 1, f->y1 - y - half - 1, color);
  }
  api->rect(c, x - half, y - half, 2 * half + 1, 2 * half + 1, hot ? O3M_COLOR_TEXT : O3M_COLOR_PANE);
  api->rect(c, x - half + 1, y - half + 1, 2 * half - 1, 2 * half - 1, color);
  if (label != 0) {
    int32_t ly = above ? y - half - mh - 2 : y + half + 3;
    ly = o3p_iclamp(ly, f->y0, f->y1 - mh);
    api->text(c, o3p_iclamp(x - lw / 2, f->x0 + 2, f->x1 - lw - 1), ly, label, O3M_FACE_MICRO, hot ? O3M_COLOR_TEXT : color);
  }
}

/* ---- an oscillator plot ------------------------------------------------------------------------------------------------------------------------------------------------- */

/* A frame for a waveform from row `top` down: a one pixel outline, the zero line across the middle and the trace area inside it, inset so that a trace's first and last edges
 * never sit on the frame (the pixels the trace may use are x0..x1 and y0 (the peak) .. y1 (the trough), the zero line at (y0 + y1) / 2). 16 words. */
static inline int o3p_wave_frame(o3m_canvas* c, o3p_frame* f, int32_t top) {
  const int32_t w = c->width, h = c->height;
  if (w - 8 < 24 || h - top < 24) {
    return 0;
  }
  c->draw->outline(c, 1, top, w - 2, h - top - 1, O3M_COLOR_EMPTY);
  f->x0 = 9;
  f->x1 = w - 10;
  f->y0 = top + 8;
  f->y1 = h - 9;
  o3p_hline(c, 2, (f->y0 + f->y1) / 2, w - 4, O3M_COLOR_EMPTY);
  return 1;
}

#ifdef __cplusplus
}
#endif

#endif /* O3M_PLOT_H */
