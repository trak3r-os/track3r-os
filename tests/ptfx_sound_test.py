#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""ctest `ptfx_sound` (OS-GENPACK2): the generators of our own pack make the sound they claim to make.

usage: ptfx_sound_test.py REPO_ROOT

Every generator in PLUGINS is compiled natively and run the way the host runs it (tools/ptfx_host.py, tools/ptfx_render.py). For every value of its
first list parameter (the Type, the Model, the Style) it is rendered at the defaults, with every other parameter at its minimum, at its maximum and
at 8 seeded random sets, and each result must keep the rules of docs/specs/OS-GENPACK2.md section 3:

  1. level: the peak is between -3 and -0.3 dBFS, no run of more than 4 samples at full scale, DC under 1 % of the peak;
  2. ends clean: no trailing run of zeros over 10 ms and the last frame under 1 % of full scale (a one-shot; a loop is exempt, see LOOPS);
  3. deterministic: a second run with the same values is identical; the length is within 88,200 frames and every call returned at most what was offered.

Then the per-plugin checks of CHECKS (the numbers of the spec's "Test" paragraph, and the ones the engineer measured to tune the sound: a kick
that has its fundamental at 45-60 Hz, a hat with its energy above 6 kHz). A plugin of the pack adds one function to CHECKS and its stem to PLUGINS.
Skipped (exit 77) with no native compiler or no numpy; under O3_CI=1 that is a failure, like ptfx_pack.
"""
import importlib.util
import os
import random
import sys
import tempfile

ROOT = sys.argv[1]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def ci():
    return os.environ.get("O3_CI", "") == "1"


# ---- the table of the pack: stem -> per-plugin check; a plugin whose output is a loop is listed in LOOPS ----

PLUGINS = ["drum_forge", "break_forge", "synth_forge", "pluck_forge", "pad_forge", "fx_forge"]
LOOPS = {"break_forge", "pad_forge"}
PITCHED = {"synth_forge", "pluck_forge", "pad_forge"}
# the pad of the first release is level 0.20 RMS (peaks -4 to -1 dBFS at the defaults, -11 with 2 Voices; the sample-for-sample promise of its hashes keeps it): its floor is lower
PEAK_LO = {"pad_forge": -12.0}
# Per-Type exemptions of one plugin: (stem, Type) loops that must join without a seam, and the one-shots that may end at full level (rule 2): the Riser is
# cut by the next bar, it does not fade out.
LOOP_TYPES = {("fx_forge", "Wind"), ("fx_forge", "Vinyl")}
OPEN_END_TYPES = {("fx_forge", "Riser")}


def distinct(a, b, seconds=0.5):
    """How different two sounds are, as (spectrum dB, envelope dB): the mean absolute difference of the log-magnitude spectra in 64 log-spaced
    bands from 80 Hz to 16 kHz, and of the 5 ms amplitude envelopes of the first `seconds`, each curve taken relative to its own total
    (spectrum) or its own peak (envelope). Noise passes a lag-0 correlation test trivially, which is why this is used for every pack plugin."""
    import numpy as np
    out = []
    for x in (a, b):
        x = np.asarray(x[:int(seconds * 44100)], float)
        f = np.fft.rfftfreq(65536, 1 / 44100)
        p = np.abs(np.fft.rfft(x * np.hanning(len(x)), 65536)) ** 2
        edges = np.geomspace(80, 16000, 65)
        band = np.array([p[(f >= edges[i]) & (f < edges[i + 1])].sum() for i in range(64)]) + 1e-9
        spec = 10 * np.log10(band / band.sum())
        n = 220
        k = int(seconds * 44100) // n
        xp = np.zeros(k * n)
        xp[:min(len(x), k * n)] = x[:k * n]
        e = np.sqrt((xp.reshape(k, n) ** 2).mean(1)) + 1e-3
        out.append((spec, np.maximum(20 * np.log10(e / e.max()), -60.0)))
    return (float(np.abs(out[0][0] - out[1][0]).mean()), float(np.abs(out[0][1] - out[1][1]).mean()))


def bursts(x, ms=1.0, span=60):
    """Number of separate rises of the `ms` RMS envelope in the first `span` ms (a clap's bursts)."""
    import numpy as np
    n = int(44.1 * ms)
    k = min(len(x) // n, int(span / ms))
    e = 20 * np.log10(np.sqrt((np.asarray(x[:k * n], float).reshape(k, n) ** 2).mean(1)) + 1.0)
    return sum(1 for i in range(1, k) if e[i] > e[i - 1] + 3.0)


def peak_freq(x, lo, hi, a=0.0, b=None):
    import numpy as np
    R = RENDER
    seg = np.asarray(x[int(a * 44100):int(b * 44100) if b else None], float)
    f, p = R.spectrum(seg)
    m = (f >= lo) & (f <= hi)
    return float(f[m][np.argmax(p[m])])


def check_drum_forge(built, r, show):
    """Spec 5.1 'Test', and what the recipes are meant to measure like."""
    R = RENDER
    types = built.params[0]["options"]
    bad = []
    at = {t: r({"Type": i}) for i, t in enumerate(types)}
    m = {t: R.metrics(at[t]) for t in types}
    show("  drum_forge: " + ", ".join("%s %.0f Hz/%.0f ms" % (t, m[t]["centroid"], m[t]["t40"] * 1000) for t in types))

    c = lambda t: m[t]["centroid"]
    if not c("Kick") < c("Tom") < c("Snare") < c("Hat Close"):
        bad.append("centroid order Kick < Tom < Snare < Hat Close: %.0f %.0f %.0f %.0f" % (c("Kick"), c("Tom"), c("Snare"), c("Hat Close")))
    # Decay 100 against Decay 0, at -40 dB (every Type, the two resonator woods included)
    for i, t in enumerate(types):
        lo = R.time_to(r({"Type": i, "Decay": 0, "Room": 0}), -40.0)
        hi = R.time_to(r({"Type": i, "Decay": 100, "Room": 0}), -40.0)
        if hi < 3.0 * lo and hi < 1.9:  # at the 2 s limit the longer one is cut
            bad.append("%s: Decay 100 lasts %.0f ms to -40 dB, Decay 0 %.0f ms (need 3x)" % (t, hi * 1000, lo * 1000))
    # Tune +12 doubles the kick's fundamental (Body 0 leaves out the sub, which sits below)
    f0 = peak_freq(r({"Type": 0, "Body": 0, "Color": 0, "Drive": 0}), 25, 300, 0.03, 0.25)
    f12 = peak_freq(r({"Type": 0, "Body": 0, "Color": 0, "Drive": 0, "Tune": 12}), 25, 600, 0.03, 0.25)
    if not 45.0 <= f0 <= 60.0:
        bad.append("Kick fundamental %.1f Hz at Tune 0 (want 45-60)" % f0)
    if abs(f12 / f0 - 2.0) > 0.06:
        bad.append("Kick Tune +12 gives %.1f Hz from %.1f (want x2 within 3 %%)" % (f12, f0))
    # every Type is a different sound: the log-magnitude spectra and the amplitude envelopes both have to differ (see `distinct`)
    names = list(types)
    for a in range(len(names)):
        for b in range(a + 1, len(names)):
            ds, de = distinct(at[names[a]], at[names[b]])
            if ds < 2.5 and de < 2.5:
                bad.append("%s and %s are alike: spectra differ %.1f dB, envelopes %.1f dB (need 2.5 dB in one)" % (names[a], names[b], ds, de))
    # every knob is audible on every Type (spec rule 6): the extremes differ by at least 3 % of the RMS once both are scaled to the same peak
    import numpy as np
    for i, t in enumerate(types):
        for p in built.params[1:]:
            lo, hi = (1, 2) if p["label"] == "Seed" else ((-12, 12) if p["label"] == "Tune" else (0, 100))
            x = np.asarray(r({"Type": i, p["label"]: lo}), float)
            y = np.asarray(r({"Type": i, p["label"]: hi}), float)
            k = min(len(x), len(y))
            x, y = x[:k] / max(abs(x).max(), 1.0), y[:k] / max(abs(y).max(), 1.0)
            d = float(np.sqrt(np.mean((x - y) ** 2) / max(np.mean(x ** 2), 1e-12)))
            # Seed only redraws the noise parts: on a tonal drum (the kick, tom, conga) the noise is a small share of the energy by design, so Seed is held to
            # 0.5 % instead of 3 % (the manual says so)
            if d < (0.005 if p["label"] == "Seed" else 0.03):
                bad.append("%s: %s does nothing audible (difference %.3f)" % (t, p["label"], d))
    # the shapes of the recipes
    k = at["Kick"]
    if not 0.4 < m["Kick"]["t40"] < 0.9:
        bad.append("Kick -40 dB time %.0f ms (want 400-900)" % (m["Kick"]["t40"] * 1000))
    hf_early = _hf_early(k)
    if hf_early < 0.7:
        bad.append("Kick: only %.0f %% of the energy above 2 kHz is in the first 5 ms (want 70 %%)" % (hf_early * 100))
    if not 0.025 < m["Hat Close"]["t40"] < 0.09:
        bad.append("Hat Close -40 dB time %.0f ms (want 25-90)" % (m["Hat Close"]["t40"] * 1000))
    if c("Hat Close") < 5500.0:
        bad.append("Hat Close centroid %.0f Hz (want above 5.5 kHz)" % c("Hat Close"))
    if not 0.15 < m["Hat Open"]["t40"] < 0.9:
        bad.append("Hat Open -40 dB time %.0f ms (want 150-900)" % (m["Hat Open"]["t40"] * 1000))
    if m["Cymbal"]["t40"] < 3.0 * m["Hat Open"]["t40"] / 2.0 or m["Cymbal"]["t40"] < 0.6:
        bad.append("Cymbal -40 dB time %.0f ms is not much longer than the open hat's %.0f" % (m["Cymbal"]["t40"] * 1000, m["Hat Open"]["t40"] * 1000))
    n = bursts(at["Clap"])
    if n < 3:
        bad.append("Clap shows %d bursts in 60 ms (want at least 3)" % n)
    if not m["Clap"]["t40"] > 0.1:
        bad.append("Clap has no tail: -40 dB at %.0f ms" % (m["Clap"]["t40"] * 1000))
    if not 0.01 < m["Clave"]["t40"] < 0.12 or not 0.01 < m["Rimshot"]["t40"] < 0.15:
        bad.append("Clave/Rimshot -40 dB times %.0f/%.0f ms (want 10-120/150)" % (m["Clave"]["t40"] * 1000, m["Rimshot"]["t40"] * 1000))
    if not 2000.0 < peak_freq(at["Clave"], 800, 6000) < 3200.0:
        bad.append("Clave peak at %.0f Hz (want about 2.5 kHz)" % peak_freq(at["Clave"], 800, 6000))
    # Room: a tail that is not in the dry hit, and Room 0 is the dry hit exactly
    dry = r({"Type": 5, "Room": 0})
    wet = r({"Type": 5, "Room": 100})
    if len(wet) <= len(dry) + 8000:
        bad.append("Rimshot with Room 100 is %d frames, the dry one %d (want a tail of at least 0.18 s)" % (len(wet), len(dry)))
    # Seed: a different seed is a different noise
    if r({"Type": 2, "Seed": 1}) == r({"Type": 2, "Seed": 2}):
        bad.append("Seed does not change the snare")
    return bad


def _hf_early(x):
    import numpy as np
    X = np.asarray(x, float)
    f = np.fft.rfftfreq(len(X), 1.0 / 44100)
    S = np.fft.rfft(X)
    S[f < 2000.0] = 0.0
    h = np.fft.irfft(S, len(X)) ** 2
    return float(h[:220].sum() / max(h.sum(), 1e-12))


# ---- Break Forge (spec 5.2): the loop ----

BF_BACK = {"Breakbeat": [4, 12], "Jungle": [4, 12], "DnB": [4, 12], "Halftime": [8], "HipHop": [4, 12], "Boom Bap": [4, 12], "House": [4, 12],
           "Techno": [4, 12], "Electro": [4, 12], "Garage": [4, 12], "Funk": [4, 12], "Trap": [8], "Dub": [8], "Latin": [12], "Shuffle": [4, 12]}


def _onset_fn(x, rate=44100):
    """The onset strength per sample: the rise of the 1 ms RMS over its value 3 ms earlier."""
    import numpy as np
    x = np.asarray(x, float)
    n = max(1, int(rate * 0.001))
    e = np.sqrt(np.convolve(x * x, np.ones(n) / n, "same"))
    d = int(rate * 0.003)
    return np.maximum(e - np.roll(e, d), 0.0)


def _peak_onset(f, a, b):
    """The sample of the strongest onset in [a, b) (modulo the loop), or None when there is none."""
    import numpy as np
    idx = np.arange(a, b) % len(f)
    w = f[idx]
    return a + int(np.argmax(w)) if w.max() > 0 else None


def check_break_forge(built, r, show):
    """Spec 5.2 'Test': the length formula, the seamless join, onsets on step 1 and the backbeat, Swing, Vari."""
    import numpy as np
    R = RENDER
    bad = []
    styles = built.params[0]["options"]
    # the length: round(beats * 60 / BPM * rate); 1 Bar (4 beats) steps down to 1st Half (2 beats) when it passes the 88,200 frames, a half to 1 Beat
    for bpm in (60, 90, 119, 120, 140, 174, 240):
        for sel, beats0 in ((0, 4), (1, 2), (2, 2), (3, 1)):
            for rate in (44100, 48000, 96000):
                beats = beats0
                while beats > 1 and int(beats * 60 * rate + bpm // 2) // bpm > 88200:
                    beats = 2 if beats == 4 else 1
                want = min(int(beats * 60 * rate + bpm // 2) // bpm, 88200)
                x = built.render({"BPM": bpm, "Length": sel, "Room": 0}, rate)[0]
                if len(x) != want:
                    bad.append("BPM %d Length %d at %d Hz: %d frames, want %d" % (bpm, sel, rate, len(x), want))
    # the worst case of memory and time: a 96 kHz host with the longest room at 60, 120 and 131 BPM, a bar and a 2nd Half (a write past the
    # scratch raises: the loop buffer is the last region, so the guard bytes after the scratch see an overrun of it)
    for bpm in (60, 120, 131):
        for sel in (0, 2):
            try:
                x, rets = built.render({"BPM": bpm, "Length": sel, "Room": 100, "Glue": 100, "Drive": 100}, 96000)
            except RuntimeError as e:
                bad.append("96 kHz Room 100 BPM %d Length %d: %s" % (bpm, sel, e))
                continue
            bad += ["96 kHz Room 100 BPM %d Length %d: %s" % (bpm, sel, p) for p in rules(R, x, rets, True, 96000)]
    # the join is seamless: the sample step at the join is no larger than the largest step inside (spec 5.2; 1.5x slack on the full-length loops)
    at = {}
    for i, name in enumerate(styles):
        for glue, room in ((0, 0), (30, 10), (100, 100)):
            x = r({"Style": i, "Glue": glue, "Room": room, "Drive": 100 if room == 100 else 20})
            a = np.asarray(x, float)
            steps = np.abs(np.diff(a))
            if abs(a[0] - a[-1]) > 1.5 * steps.max():
                bad.append("%s Glue %d Room %d: the join steps %.0f, the largest step inside is %.0f" % (name, glue, room, abs(a[0] - a[-1]), steps.max()))
        at[name] = np.asarray(r({"Style": i, "Ghosts": 0, "Room": 0, "Glue": 0}), float)
    # the bus runs over the end of the loop first (its state at the join is the state of the end): a loud 1 Beat loop at 240 and 120 BPM with
    # the compressor, drive and room all up has a join step no larger than the largest step inside (1.0x; without the pre-roll it is 1.4x)
    for name in ("House", "Techno", "Trap", "Funk", "Latin"):
        for bpm in (240, 120):
            for tone, drive, room in ((50, 100, 100), (0, 100, 50), (100, 0, 100)):
                a = np.asarray(r({"Style": styles.index(name), "BPM": bpm, "Length": 3, "Ghosts": 0, "Vari": 2, "Room": room, "Glue": 100,
                                  "Drive": drive, "Tone": tone}), float)
                if abs(a[0] - a[-1]) > 1.0 * np.abs(np.diff(a)).max():
                    bad.append("%s 1 Beat %d BPM Tone %d Drive %d Room %d: the join steps %.0f, the largest step inside is %.0f (no bus pre-roll?)"
                               % (name, bpm, tone, drive, room, abs(a[0] - a[-1]), np.abs(np.diff(a)).max()))
    # the tails wrap: a 1 Beat loop at 240 BPM (0.25 s, the room rings for 2.6 loops) is a loop that repeats the same beat, so it must be the
    # steady state of the same beat inside a bar, where the tails of the previous beats are really there (House: beat 3 of the bar has the
    # same kick and hat as beat 1; the sum is linear with Drive 0 and Glue 0, so the two agree up to the +-12 % velocity play). With the tail wrap the
    # residual is 0.03-0.07, without it (no fold of the room tail, or no wrap of a hit past the end) 0.11-0.21.
    for vari in (2, 3, 4):
        for room in (30, 100):
            g = {"Style": styles.index("House"), "BPM": 240, "Ghosts": 0, "Vari": vari, "Room": room, "Glue": 0, "Drive": 0, "Tone": 50}
            bar, one = np.asarray(r(dict(g, Length=0)), float), np.asarray(r(dict(g, Length=3)), float)
            n = len(one)
            seg = bar[2 * n:3 * n]
            res = float(np.linalg.norm(one - np.dot(one, seg) / np.dot(seg, seg) * seg) / np.linalg.norm(one))
            if res > 0.09:
                bad.append("House 1 Beat at 240 BPM, Vari %d Room %d: differs from beat 3 of the bar by %.3f (want under 0.09; the tails do not wrap?)" % (vari, room, res))
    # onset energy on step 1 and on the backbeat (Random: a snare on 4 and 12, or on 8)
    def onset(x, i, cnt=16):
        n = len(x)
        pos = i * n // cnt
        win = int(0.01 * 44100)
        after = x[pos:pos + int(0.3 * n / cnt)]
        before = np.take(x, np.arange(pos - win, pos), mode="wrap")
        return float(np.sqrt(np.mean(after ** 2)) / (np.sqrt(np.mean(before ** 2)) + 30.0))
    for name in styles:
        x = at[name]
        need = [0] + BF_BACK.get(name, [])
        for i in need:
            if onset(x, i) < 2.0:
                bad.append("%s: no onset on step %d (energy ratio %.1f, need 2)" % (name, i + 1, onset(x, i)))
    # the tempo is always the BPM: under 120 BPM 1 Bar is the 1st Half sample for sample; 2nd Half holds steps 9-16 of the Style
    if r({"BPM": 90, "Length": 0}) != r({"BPM": 90, "Length": 1}):
        bad.append("at 90 BPM 1 Bar is not the 1st Half")
    for i, name in enumerate(styles):
        h1, h2 = r({"Style": i, "Length": 1}), r({"Style": i, "Length": 2})
        if h1 == h2 or len(h1) != len(h2):
            bad.append("%s: the two halves are the same or differ in length" % name)
    for name, local in (("Breakbeat", 4), ("Halftime", 0), ("Trap", 0), ("Funk", 4)):  # the snare of steps 13 and 9 of the bar: local steps 5 and 1 of the half
        x = np.asarray(r({"Style": styles.index(name), "Length": 2, "Ghosts": 0, "Room": 0, "Glue": 0}), float)
        if onset(x, local, 8) < 2.0:
            bad.append("%s 2nd Half: no snare onset on its step %d (step %d of the bar)" % (name, local + 1, local + 9))
    if len(r({"BPM": 140, "Length": 2})) != 37800:
        bad.append("2nd Half at 140 BPM is not 37800 frames")
    # the 2nd Half is the second half of the bar: dry (Room 0, Glue 0, Drive 0 are linear) at 120 BPM the second half of a 1 Bar render and the
    # 2nd Half render agree sample for sample up to the level, away from the start where the tails of the other half differ, so the ghosts
    # and Vari agree between the halves and the bar
    for i, name in enumerate(styles):
        for vari in (1, 7):
            g = {"Style": i, "BPM": 120, "Room": 0, "Glue": 0, "Drive": 0, "Vari": vari}
            bar, half = np.asarray(r(dict(g, Length=0)), float), np.asarray(r(dict(g, Length=2)), float)
            a, c = bar[44100 + 27500:], half[27500:]
            res = float(np.linalg.norm(c - np.dot(c, a) / np.dot(a, a) * a) / np.linalg.norm(c))
            if len(bar) != 88200 or len(half) != 44100 or res > 0.01:
                bad.append("%s Vari %d: the 2nd Half is not the second half of the 1 Bar (%d, %d frames, residual %.3f)" % (name, vari, len(bar), len(half), res))
    # a 2nd Half that does not fit 2 s (48 kHz, 60 BPM) steps down to steps 9-12, its first beat, not to steps 1-4 (Halftime: snare on step 9,
    # kick on step 11, onset ratio 249; steps 1-4 have the kick on step 1 and only a hat on step 3, ratio 5)
    g = {"Style": styles.index("Halftime"), "BPM": 60, "Ghosts": 0, "Room": 0, "Glue": 0}
    h2, h3 = (np.asarray(built.render(dict(g, Length=k), 48000)[0], float) for k in (2, 3))
    if len(h2) != 48000 or len(h3) != 48000:
        bad.append("48 kHz 60 BPM: 2nd Half and 1 Beat are %d and %d frames, want 48000" % (len(h2), len(h3)))
    elif onset(h2, 2, 4) < 20.0 or onset(h3, 2, 4) >= 20.0 or onset(h2, 0, 4) < 2.0:
        bad.append("48 kHz 60 BPM: the 2nd Half is not steps 9-12 (onsets on its steps 1 and 3: %.1f, %.1f; the 1 Beat's step 3: %.1f)"
                   % (onset(h2, 0, 4), onset(h2, 2, 4), onset(h3, 2, 4)))
    xr = at["Random"]
    if onset(xr, 4) < 2.0 and onset(xr, 8) < 2.0:
        bad.append("Random: no snare on the backbeat (steps 5, 9 or 13)")
    # Swing 100 delays the off 16ths by 25-34 % of a 16th; every Style that has an onset on an odd step is checked, at least 10 of them
    tested = 0
    for i, name in enumerate(styles):
        if name == "Random":
            continue
        x0 = at[name]
        x1 = np.asarray(r({"Style": i, "Ghosts": 0, "Room": 0, "Glue": 0, "Swing": 100}), float)
        f0, f1 = _onset_fn(x0), _onset_fn(x1)
        n = len(x0)
        s = n / 16.0
        shifts = []
        for k in range(1, 16, 2):
            pos = k * n // 16
            a0 = _peak_onset(f0, pos - int(0.1 * s), pos + int(0.1 * s))
            if a0 is None or f0[a0] < 0.1 * f0.max():
                continue
            # the swung onset is the strongest one within 0.2-0.45 of a 16th after (the next straight onset is a whole 16th away)
            a1 = _peak_onset(f1, pos + int(0.2 * s), pos + int(0.45 * s))
            if a1 is not None and f1[a1] > 0.1 * f1.max():
                shifts.append((a1 - a0) / s)
        if shifts:
            tested += 1
            m = float(np.median(shifts))
            if not 0.25 <= m <= 0.34:
                bad.append("%s: Swing 100 moves the off 16ths by %.2f of a 16th (want 0.25-0.34; %d steps)" % (name, m, len(shifts)))
    if tested < 10:
        bad.append("Swing was measurable on only %d Styles" % tested)
    # Vari: two seeds differ, one seed is the same twice (the generic rules already check that)
    for i, name in enumerate(styles):
        a, b = r({"Style": i, "Vari": 1}), r({"Style": i, "Vari": 2})
        if a == b:
            bad.append("%s: Vari 1 and Vari 2 give the same loop" % name)
    # the Styles and the Kits are different sounds (spectra and envelopes, `distinct`)
    names = list(styles)
    for a in range(len(names)):
        for b in range(a + 1, len(names)):
            ds, de = distinct(at[names[a]], at[names[b]], 2.0)
            if ds < 1.0 and de < 2.0:
                bad.append("%s and %s are alike: spectra differ %.1f dB, envelopes %.1f dB" % (names[a], names[b], ds, de))
    kits = built.params[3]["options"]
    kx = [np.asarray(r({"Kit": k, "Ghosts": 0, "Room": 0}), float) for k in range(len(kits))]
    for a in range(len(kits)):
        for b in range(a + 1, len(kits)):
            ds, de = distinct(kx[a], kx[b], 2.0)
            if ds < 2.0 and de < 2.0:
                bad.append("Kits %s and %s are alike: spectra differ %.1f dB, envelopes %.1f dB" % (kits[a], kits[b], ds, de))
    show("  break_forge: 140 BPM %d frames, 174 BPM %d frames" % (len(r({"BPM": 140})), len(r({"BPM": 174}))))
    return bad


def _fx_cent(x, a, b, rate=44100):
    """Spectral centroid of the part of x from a to b seconds."""
    return RENDER.centroid(list(x[int(a * rate):int(b * rate)]), rate)


def _runs_below(x, db, ms, win_ms=5.0, rate=44100):
    """Number of runs of at least `ms` milliseconds whose `win_ms` RMS is more than `db` under the peak."""
    import numpy as np
    x = np.asarray(x, float)
    n = int(win_ms * 0.001 * rate)
    k = len(x) // n
    e = 20 * np.log10(np.sqrt((x[:k * n].reshape(k, n) ** 2).mean(1)) / max(abs(x).max(), 1.0) + 1e-9)
    need = max(1, int(ms / win_ms))
    runs = run = 0
    for v in e:
        run = run + 1 if v < -db else 0
        if run == need:
            runs += 1
    return runs


def _join_ratio(x, order=12, w=12):
    """How odd the frames around the join of a loop are: the energy of the linear-prediction error of the first `w` frames (predicted from the wrapped end of
    the loop, the way it plays) over the median of the same energy in every other window of `w` frames. A seamless loop gives about 1 (noise: below 4); a loop
    cut anywhere in its sound gives 20 and more."""
    import numpy as np
    x = np.asarray(x, float)
    x = x - x.mean()
    ac = np.array([np.dot(x, np.roll(x, k)) for k in range(order + 1)])
    t = np.array([[ac[abs(i - j)] for j in range(order)] for i in range(order)]) + 1e-6 * ac[0] * np.eye(order)
    a = np.linalg.solve(t, ac[1:order + 1])
    e = (x - sum(a[k] * np.roll(x, k + 1) for k in range(order))) ** 2
    k = len(x) // w
    ew = e[:k * w].reshape(k, w).sum(1)
    return float(ew[0] / max(np.median(ew), 1e-12))


def check_fx_forge(built, r, show):
    import numpy as np
    bad = []
    types = built.params[0]["options"]
    at = {t: np.asarray(r({"Type": i}), float) for i, t in enumerate(types)}
    # the sweeps (spec 5.5: the Riser's centroid in the last quarter is at least 2x that of the first), at the defaults and at the extreme Range
    for t, up in (("Riser", True), ("Downer", False), ("Noise Up", True), ("Noise Down", False)):
        for given in ({}, {"Range": 100}, {"Curve": 3}):
            x = np.asarray(r(dict(given, Type=types.index(t))), float)
            n = len(x)
            c0, c1 = _fx_cent(x, 0, n / 4 / 44100), _fx_cent(x, n * 0.75 / 44100, n / 44100)
            lo, hi = (c0, c1) if up else (c1, c0)
            if hi < 2.0 * lo:
                bad.append("%s %s: centroid %.0f Hz in the first quarter, %.0f in the last (want x2 %s)" % (t, given or "defaults", c0, c1, "up" if up else "down"))
    x = at["Riser"]
    loud = max(_rms_db(x, a * 0.05, a * 0.05 + 0.05) for a in range(40))
    if _rms_db(x, 1.95, 2.0) < loud - 3.0 or _rms_db(x, 1.95, 2.0) < _rms_db(x, 0.0, 0.1) + 12.0:
        bad.append("Riser does not end at full level (last 50 ms %.1f dB, loudest 50 ms %.1f, first 100 ms %.1f dB)" % (_rms_db(x, 1.95, 2.0), loud, _rms_db(x, 0, 0.1)))
    for seed in (0, 5):  # the tremolo at full Depth must not leave the end in a trough
        y = np.asarray(r({"Type": types.index("Riser"), "Depth": 100, "Seed": seed}), float)
        loud = max(_rms_db(y, a * 0.05, a * 0.05 + 0.05) for a in range(40))
        if _rms_db(y, 1.95, 2.0) < loud - 3.0:
            bad.append("Riser at Depth 100, Seed %d does not end at full level (last 50 ms %.1f dB, loudest 50 ms %.1f)" % (seed, _rms_db(y, 1.95, 2.0), loud))
    for t in ("Downer", "Noise Down"):
        if _rms_db(at[t], len(at[t]) / 44100 - 0.1, len(at[t]) / 44100) > _rms_db(at[t], 0, 0.1) - 25.0:
            bad.append("%s does not fade out" % t)
    # Impact: a boom whose pitch falls fast to the 30s Hz, a crash in the first moments, and a decay
    x = at["Impact"]
    f_a, f_b = peak_freq(x, 20, 500, 0.0, 0.05), peak_freq(x, 20, 500, 0.3, 0.5)
    if not (f_a > 1.5 * f_b and f_b < 60):
        bad.append("Impact boom falls from %.0f Hz to %.0f Hz (want it to start 1.5x higher and settle under 60 Hz)" % (f_a, f_b))
    for given in ({}, {"Room": 100}):  # the hit is at frame 0: the first 10 ms hold most of the peak (the room must not swell the boom first)
        y = np.asarray(r(dict(given, Type=types.index("Impact"))), float)
        q = abs(y[:441]).max() / abs(y).max()
        if q < 0.7:
            bad.append("Impact %s does not hit at frame 0: the first 10 ms reach %.2f of the peak (want 0.7)" % (given or "defaults", q))
    if _fx_cent(x, 0, 0.03) < 5.0 * _fx_cent(x, 0.5, 0.7):
        bad.append("Impact has no crash at the start (centroid %.0f Hz, later %.0f Hz)" % (_fx_cent(x, 0, 0.03), _fx_cent(x, 0.5, 0.7)))
    if _rms_db(x, 1.5, 1.6) > _rms_db(x, 0.2, 0.3) - 20.0:
        bad.append("Impact rings too long: %.1f dB at 1.5 s against %.1f at 0.25 s" % (_rms_db(x, 1.5, 1.6), _rms_db(x, 0.2, 0.3)))
    # Sub Drop: the pitch falls by at least 4x and stays low
    x = at["Sub Drop"]
    f_a, f_b = peak_freq(x, 15, 2000, 0.0, 0.1), peak_freq(x, 15, 2000, 1.7, 1.9)
    if not f_a > 4.0 * f_b:
        bad.append("Sub Drop falls from %.0f Hz to %.0f Hz (want 4x)" % (f_a, f_b))
    # Rev Crash: a long swell, then the hit
    x = at["Rev Crash"]
    if _rms_db(x, 1.8, 1.9) < _rms_db(x, 0.0, 0.1) + 25.0 or _fx_cent(x, 1.0, 2.0) < 4000.0:
        bad.append("Rev Crash does not swell (first 100 ms %.1f dB, 1.8 s %.1f dB, centroid %.0f Hz)" % (_rms_db(x, 0, 0.1), _rms_db(x, 1.8, 1.9), _fx_cent(x, 1.0, 2.0)))
    # Laser: one zap, bright at the start and dark 0.2 s later
    x = np.asarray(r({"Type": types.index("Laser"), "Rate": 0, "Length": 2}), float)
    if _fx_cent(x, 0.0, 0.03) < 2.0 * _fx_cent(x, 0.15, 0.25):
        bad.append("Laser does not sweep down: centroid %.0f Hz at the start, %.0f Hz at 0.2 s" % (_fx_cent(x, 0, 0.03), _fx_cent(x, 0.15, 0.25)))
    if _runs_below(at["Laser"], 30.0, 20.0) < 3:
        bad.append("Laser at the default Rate has fewer than three gaps between zaps")
    # Siren: a steady level, a wail of at least 1.5x
    x = at["Siren"]
    pf = [peak_freq(x, 150, 1500, a * 0.05, a * 0.05 + 0.05) for a in range(4, 36)]
    if np.percentile(pf, 90) < 1.5 * np.percentile(pf, 10):
        bad.append("Siren wails over only %.0f to %.0f Hz" % (np.percentile(pf, 10), np.percentile(pf, 90)))
    # Alarm: beeps with gaps; Computer: steps of different pitch; Glitch: gaps
    dry = lambda t, **g: np.asarray(r(dict(g, Type=types.index(t), Room=0)), float)  # a room fills the gaps
    if _runs_below(dry("Alarm"), 40.0, 20.0) < 8:
        bad.append("Alarm has fewer than eight gaps in 2 s")
    steps = {round(float(np.log2(peak_freq(dry("Computer"), 100, 6000, a * 0.025, a * 0.025 + 0.025))) * 4) for a in range(0, 80)}
    if len(steps) < 6:
        bad.append("Computer plays only %d different pitches (want 6)" % len(steps))
    if _runs_below(dry("Glitch"), 40.0, 15.0) < 2:
        bad.append("Glitch has fewer than two silences of 15 ms")
    # Tape Stop: the pitch falls to nothing and the level with it
    x = at["Tape Stop"]
    f_a, f_b = _fx_cent(x, 0.0, 0.3), _fx_cent(x, 1.8, 1.95)  # the centroid: a saw's strongest partial is not its pitch
    if not (f_a > 3.0 * f_b and _rms_db(x, 1.9, 2.0) < _rms_db(x, 0.0, 0.2) - 12.0):
        bad.append("Tape Stop falls from a centroid of %.0f Hz to %.0f Hz, last 100 ms at %.1f dB" % (f_a, f_b, _rms_db(x, 1.9, 2.0)))
    # Bubbles: separate blips at Rate 0
    x = dry("Bubbles", Rate=0)
    if _runs_below(x, 30.0, 15.0) < 3:
        bad.append("Bubbles at Rate 0 are not separate blips (fewer than three gaps of 15 ms)")
    # the loops: Wind moves, Vinyl crackles over a 50 Hz hum, and both join without a seam (at the defaults and at other values)
    x = at["Wind"]
    cs = [_fx_cent(x, a * 0.25, a * 0.25 + 0.25) for a in range(8)]
    if max(cs) < 1.5 * min(cs):
        bad.append("Wind does not move: centroids %.0f to %.0f Hz" % (min(cs), max(cs)))
    x = at["Vinyl"]
    if R_crest(x) < 12.0:
        bad.append("Vinyl does not crackle: crest factor %.1f dB (want 12)" % R_crest(x))
    hum = peak_freq(dry("Vinyl", Drive=0), 30, 120)  # Drive and Room make harmonics of the hum
    if not 48.0 < hum < 52.0:
        bad.append("Vinyl hum at %.1f Hz (want 50)" % hum)
    joins = {}
    for t in ("Wind", "Vinyl"):
        ti = types.index(t)
        for given in ({}, {"Length": 0}, {"Length": 1, "Room": 100}, {"Rate": 100, "Depth": 100, "Seed": 7}, {"Pitch": -12, "Length": 0, "Room": 100},
                      {"Pitch": -24, "Reso": 100, "Length": 0}, {"Pitch": -24, "Reso": 100},
                      {"Curve": 1, "Range": 100, "Reso": 100, "Room": 0, "Drive": 0}):
            x = np.asarray(r(dict(given, Type=ti)), float)
            q = _join_ratio(x)
            joins[t] = max(joins.get(t, 0.0), q)
            if q > 5.0:
                bad.append("%s %s: the join is not seamless (prediction error %.1fx the usual)" % (t, given or "defaults", q))
    show("  fx_forge: worst join ratio Wind %.2f Vinyl %.2f" % (joins["Wind"], joins["Vinyl"]))
    # every Type is a different sound
    names = list(types)
    worst = (99.0, "")
    for a in range(len(names)):
        for b in range(a + 1, len(names)):
            ds, de = distinct(at[names[a]], at[names[b]], 2.0)
            worst = min(worst, (ds + de, "%s/%s" % (names[a], names[b])))
            if ds < 2.5 and de < 2.5:
                bad.append("%s and %s are alike: spectra differ %.1f dB, envelopes %.1f dB (need 2.5 dB in one)" % (names[a], names[b], ds, de))
    show("  fx_forge: least different pair %s (%.1f dB)" % (worst[1], worst[0]))
    # every knob is audible on every Type (spec rule 6): the extremes differ by at least 3 % of the RMS once both are scaled to the same peak (Seed: 0.5 %), at 0.5 s
    for i, t in enumerate(types):
        for p in built.params[1:]:
            if p["label"] == "Length":
                continue
            lo, hi = (1, 2) if p["label"] == "Seed" else ((-12, 12) if p["label"] == "Pitch" else ((0, len(p["options"]) - 1) if p["type"] == "l" else (0, 100)))
            x = np.asarray(r({"Type": i, "Length": 1, p["label"]: lo}), float)
            y = np.asarray(r({"Type": i, "Length": 1, p["label"]: hi}), float)
            k = min(len(x), len(y))
            x, y = x[:k] / max(abs(x).max(), 1.0), y[:k] / max(abs(y).max(), 1.0)
            d = float(np.sqrt(np.mean((x - y) ** 2) / max(np.mean(x ** 2), 1e-12)))
            if d < (0.005 if p["label"] == "Seed" else 0.03):
                bad.append("%s: %s does nothing audible (difference %.3f)" % (t, p["label"], d))
    return bad


def R_crest(x):
    import numpy as np
    x = np.asarray(x, float)
    return float(20 * np.log10(abs(x).max() / np.sqrt(np.mean(x ** 2))))


def _lines(x, rate=44100, lo=20.0, hi=20000.0):
    """Hann-windowed magnitude spectrum, zero-padded to 2^20: (frequencies, magnitudes)."""
    import numpy as np
    x = np.asarray(x, float)
    f = np.fft.rfftfreq(1 << 20, 1 / rate)
    p = np.abs(np.fft.rfft(x * np.hanning(len(x)), 1 << 20))
    m = (f >= lo) & (f <= hi)
    return f[m], p[m]


def _peak_hz(x, lo, hi, rate=44100):
    """The strongest line between lo and hi Hz, parabolic interpolation on the log magnitude."""
    import numpy as np
    f, p = _lines(x, rate, lo * 0.5, hi * 2.0)
    m = np.nonzero((f >= lo) & (f <= hi))[0]
    k = m[np.argmax(p[m])]
    a, b, c = np.log(p[k - 1] + 1e-9), np.log(p[k] + 1e-9), np.log(p[k + 1] + 1e-9)
    d = 0.5 * (a - c) / (a - 2 * b + c) if (a - 2 * b + c) != 0 else 0.0
    return float(f[k] + d * (f[1] - f[0]))


def _rms_db(x, a=None, b=None, rate=44100):
    """RMS in dBFS of x, or of the part from a to b seconds."""
    import numpy as np
    x = np.asarray(x if a is None else x[int(a * rate):int(b * rate)], float)
    return 20 * np.log10(np.sqrt(np.mean(x ** 2)) / 32768.0 + 1e-9)


SF_PLAIN = {"Model": "Saw", "Detune": 0, "Cutoff": 100, "Reso": 0, "EnvAmt": 0, "Drive": 0, "Amp": "Gate", "Length": 2}


def check_synth_forge(built, r, show):
    """Spec 5.3 'Test': the fundamental of Saw at every octave, aliasing at octave 5, Cutoff 0 against 100, Pluck against Hold; and the lengths, the
    chords, the notes, Sub Bass under 100 Hz, every Model's own character, every knob audible on every Model."""
    import numpy as np
    bad = []
    models = built.params[0]["options"]
    # the fundamental: Saw, filter open, every octave and a spread of notes, within 1 %
    for octave in range(7):
        for note in (0, 5, 9):
            want = 440.0 * 2.0 ** ((12 * (octave + 1) + note - 69) / 12.0)
            g = dict(SF_PLAIN, Octave=octave, Note=note)
            got = _peak_hz(r(g), want * 0.8, want * 1.25)
            if abs(got / want - 1.0) > 0.01:
                bad.append("Saw octave %d note %d: fundamental %.2f Hz, want %.2f Hz (1 %%)" % (octave, note, got, want))
    # aliasing: Saw at C5 and F#5, non-harmonic bins at least 50 dB under the fundamental up to 19 kHz, 40 dB between 19 and 21 kHz
    for note in (0, 6):
        f0 = 440.0 * 2.0 ** ((12 * 6 + note - 69) / 12.0)
        x = np.asarray(r(dict(SF_PLAIN, Octave=5, Note=note, Length=2)), float)[22050:66150]
        f = np.fft.rfftfreq(1 << 18, 1 / 44100)
        w = np.blackman(len(x))
        p = np.abs(np.fft.rfft(x * w, 1 << 18))
        near = np.zeros(len(f), bool)
        for n in range(1, int(22050 / f0) + 2):
            near |= np.abs(f - n * f0) < 40.0
        for lo, hi, want in ((30.0, 19000.0, -50.0), (19000.0, 21000.0, -40.0)):
            far = (~near) & (f > lo) & (f < hi)
            alias = 20 * np.log10(p[far].max() / p.max())
            if alias > want:
                bad.append("Saw octave 5 note %d: the strongest non-harmonic line between %.0f and %.0f Hz is %.1f dB under the fundamental (want %.0f)" % (note, lo, hi, alias, want))
    # Cutoff 0 against 100: the centroid moves by at least 3x
    R = RENDER
    lo = R.centroid(r(dict(SF_PLAIN, Octave=3, Cutoff=0)))
    hi = R.centroid(r(dict(SF_PLAIN, Octave=3, Cutoff=100)))
    if hi < 3.0 * lo:
        bad.append("Cutoff 0 / 100: centroid %.0f / %.0f Hz (want 3x)" % (lo, hi))
    # Amp: Pluck 40 dB down before the end on every Model, Hold has not (EnvAmt 0 so only the amplitude shape moves)
    for mi, name in enumerate(models):
        x = np.asarray(r({"Model": mi, "EnvAmt": 0, "Detune": 0, "Amp": "Pluck", "Length": 2}), float)
        n = len(x)
        if _rms_db(x[int(0.88 * n):int(0.98 * n)]) > _rms_db(x[:int(0.1 * n)]) - 40.0:
            bad.append("%s Pluck: the last part is not 40 dB under the start" % name)
        x = np.asarray(r({"Model": mi, "EnvAmt": 0, "Detune": 0, "Amp": "Hold", "Length": 2}), float)
        if abs(_rms_db(x[int(0.4 * n):int(0.6 * n)]) - _rms_db(x[int(0.1 * n):int(0.3 * n)])) > 4.0:
            bad.append("%s Hold: the middle is %.1f dB from the start" % (name, _rms_db(x[int(0.4 * n):int(0.6 * n)]) - _rms_db(x[int(0.1 * n):int(0.3 * n)])))
    # Length: min(88,200, round(seconds * rate)) frames at every host rate
    for rate in (44100, 48000, 96000):
        for sel, sec in enumerate((0.25, 0.5, 1.0, 2.0)):
            want = min(88200, int(sec * rate + 0.5))
            got = len(built.render({"Length": sel}, rate)[0])
            if got != want:
                bad.append("Length %.2f s at %d Hz: %d frames, want %d" % (sec, rate, got, want))
    # Note and Octave: Sub Bass is a sine, so its line is the note
    for note in (0, 7):
        want = 440.0 * 2.0 ** ((12 * 3 + note - 69) / 12.0)
        got = _peak_hz(r({"Model": "Sub Bass", "Note": note, "Octave": 2, "Amp": "Gate", "Detune": 0}), want * 0.8, want * 1.25)
        if abs(got / want - 1.0) > 0.01:
            bad.append("Sub Bass note %d: %.2f Hz, want %.2f Hz" % (note, got, want))
    # Chords: the lines of Major, Minor and Octave on a Sub Bass (a sine), each at its interval within 1 %
    chords = built.params[3]["options"]
    for cname, ivs in (("Major", (0, 4, 7)), ("Minor", (0, 3, 7)), ("Octave", (0, 12)), ("Fifth", (0, 7)), ("Sus4", (0, 5, 7)), ("Maj7", (0, 4, 7, 11))):
        x = r({"Model": "Sub Bass", "Octave": 3, "Chord": cname, "Amp": "Gate", "Detune": 0, "Drive": 0, "Cutoff": 100, "EnvAmt": 0})
        f, p = _lines(x, 44100, 50.0, 2000.0)
        pmax = p.max()
        for iv in ivs:
            want = 130.81 * 2.0 ** (iv / 12.0)
            m = np.abs(f - want) < want * 0.01
            if p[m].max() < pmax * 0.1:
                bad.append("Chord %s: no line at +%d semitones (%.1f Hz)" % (cname, iv, want))
        if len(ivs) < 4:   # no line a semitone off the chord: the notes are the chord's
            off = 130.81 * 2.0 ** ((ivs[-1] + 1) / 12.0)
            if p[np.abs(f - off) < off * 0.01].max() > pmax * 0.1:
                bad.append("Chord %s: a line at +%d semitones that is not a note" % (cname, ivs[-1] + 1))
    if len(chords) != 11:
        bad.append("expected 11 Chords, have %d" % len(chords))
    # Sub Bass is clean under 100 Hz: nothing but the note between 20 and 100 Hz
    x = r({"Model": "Sub Bass", "Amp": "Gate"})
    f, p = _lines(x, 44100, 20.0, 100.0)
    fund = p[np.abs(f - 65.41) < 4.0].max()
    rest = p[np.abs(f - 65.41) > 8.0].max()
    if rest > fund * 0.01:
        bad.append("Sub Bass: a line under 100 Hz only %.1f dB under the note (want 40)" % (20 * np.log10(fund / rest)))
    # every Model its own instrument, from the spectra and envelopes
    xs = [np.asarray(r({"Model": m}), float) for m in range(len(models))]
    for a in range(len(models)):
        for b in range(a + 1, len(models)):
            ds, de = distinct(xs[a], xs[b], 1.0)
            if ds < 2.0 and de < 2.0:
                bad.append("Models %s and %s are alike: spectra differ %.1f dB, envelopes %.1f dB" % (models[a], models[b], ds, de))
    # every knob audible on every Model: the two extremes differ in spectrum or envelope by at least 0.3 dB (distinct(): a phase drift does not count).
    # The Organ's drawbars all lie under 2 kHz, where its filter sits at the defaults: EnvAmt barely moves it.
    for mi, name in enumerate(models):
        for p in built.params:
            if p["label"] in ("Cutoff", "Reso", "EnvAmt", "FltDcy", "Detune", "Drive") and (name, p["label"]) != ("Organ", "EnvAmt"):
                ds, de = distinct(r({"Model": mi, p["label"]: p["min"]}), r({"Model": mi, p["label"]: p["max"]}), 1.0)
                if max(ds, de) < 0.3:
                    bad.append("%s: %s from %g to %g changes the sound by only %.2f dB (spectrum) and %.2f dB (envelope)" % (name, p["label"], p["min"], p["max"], ds, de))
    # Noise Tone rings at the note: the strongest line of the settled part is within 3 % of C2
    x = np.asarray(r({"Model": "Noise Tone"}), float)
    got = _peak_hz(x[22050:44100], 65.406 * 0.5, 65.406 * 2.0)
    if abs(got / 65.406 - 1.0) > 0.03:
        bad.append("Noise Tone at the defaults rings at %.2f Hz, want C2 (65.41 Hz) within 3 %%" % got)
    # the Hoover falls in: the first 60 ms are above the note, the fundamental has settled by 200 ms
    x = r({"Model": "Hoover", "Cutoff": 100, "Amp": "Gate", "Octave": 3, "Detune": 0, "EnvAmt": 0})
    early = _peak_hz(x[441:2200], 120.0, 300.0)
    late = _peak_hz(x[8820:17640], 120.0, 300.0)
    if not early > late * 1.04:
        bad.append("Hoover: the pitch at the start (%.1f Hz) is not above the settled pitch (%.1f Hz)" % (early, late))
    show("  synth_forge: %d Models, centroids (Hz) %s" % (len(models), " ".join("%.0f" % R.centroid(xs[i]) for i in range(len(models)))))
    return bad


PF_SEMI = {"Kalimba": 12, "Glock": 24, "Steel Drum": 12}      # the register the Model sounds in above the written Octave


def _pf_note_hz(name, octave, note, chord_iv=0):
    f = 440.0 * 2.0 ** ((12 * (octave + 1) + note + PF_SEMI.get(name, 0) + chord_iv - 69) / 12.0)
    while f > 4200.0 and f > 440.0:
        f *= 0.5
    return f


def _t40(x, rate=44100):
    """Seconds until the 5 ms RMS envelope is 40 dB under its peak for good (the length of the sound if it never is)."""
    import numpy as np
    w = int(0.005 * rate)
    k = len(x) // w
    e = np.sqrt((np.asarray(x[:k * w], float).reshape(k, w) ** 2).mean(1)) + 1e-9
    e = 20 * np.log10(e / e.max())
    above = np.nonzero(e > -40.0)[0]
    return (above[-1] + 1) * w / rate


def _cent(x, a=0.0, b=None, rate=44100):
    import numpy as np
    x = np.asarray(x[int(a * rate):int(b * rate) if b else None], float)
    f = np.fft.rfftfreq(len(x), 1 / rate)
    p = np.abs(np.fft.rfft(x * np.hanning(len(x)))) ** 2
    return float((f * p).sum() / p.sum())


def _hf_db(x, f0, a, b, rate=44100):
    """Energy above 3 x f0 against the energy under it, in dB, of x between a and b seconds."""
    import numpy as np
    x = np.asarray(x[int(a * rate):int(b * rate)], float)
    f = np.fft.rfftfreq(len(x), 1 / rate)
    p = np.abs(np.fft.rfft(x * np.hanning(len(x)))) ** 2
    return 10.0 * np.log10(p[f > 3.0 * f0].sum() / (p[f <= 3.0 * f0].sum() + 1e-9) + 1e-12)


def _onset_ms(x, f, rate=44100):
    """When the line at f (a band of +-4 %) first reaches 20 % of its own peak, in ms."""
    import numpy as np
    x = np.asarray(x, float)
    X = np.fft.rfft(x)
    fr = np.fft.rfftfreq(len(x), 1 / rate)
    X[(fr < f * 0.96) | (fr > f * 1.04)] = 0
    y = np.abs(np.fft.irfft(X, len(x)))
    w = int(0.002 * rate)
    e = np.convolve(y, np.ones(w) / w, "same")
    return float(np.nonzero(e > 0.2 * e.max())[0][0]) / rate * 1000.0


def check_pluck_forge(built, r, show):
    """Spec 5.4 'Test': the tuning of every Model at five octaves, the chords, Strum, Decay, Bright and Hard moving the right way, every knob audible on
    every Model, every Model its own instrument."""
    import numpy as np
    bad = []
    models = built.params[0]["options"]
    cents = {}
    # tuning: within 3 cents at octaves 1-5 (the strings: 0-6) and three notes on every Model (Tubular and Bell are measured on a partial: the
    # strike tone is virtual)
    for mi, name in enumerate(models):
        worst = 0.0
        for octave in (range(0, 7) if mi <= 5 else range(1, 6)):
            for note in (0, 6, 9):
                f = _pf_note_hz(name, octave, note)
                x = r({"Model": mi, "Octave": octave, "Note": note, "Detune": 0})
                if name == "Tubular":
                    got = _peak_hz(x[2205:], f * 1.9, f * 2.1) / 2.0
                elif name == "Bell":
                    got = _peak_hz(x[2205:], f * 0.95, f * 1.05)
                else:
                    got = _peak_hz(x[1323:], f * 0.9, f * 1.1)
                worst = max(worst, abs(1200.0 * np.log2(got / f)))
        cents[name] = worst
        if worst > 3.0:
            bad.append("%s: tuning is %.2f cents off at its worst (want 3)" % (name, worst))
    # Length and the chords
    for rate in (44100, 48000, 96000):
        for sel, sec in enumerate((0.5, 1.0, 2.0)):
            want = min(88200, int(sec * rate + 0.5))
            got = len(built.render({"Length": sel}, rate)[0])
            if got != want:
                bad.append("Length %.1f s at %d Hz: %d frames, want %d" % (sec, rate, got, want))
    chords = built.params[3]["options"]
    if len(chords) != 8:
        bad.append("expected 8 Chords, have %d" % len(chords))
    for cname, ivs in (("Octave", (0, 12)), ("Fifth", (0, 7)), ("Major", (0, 4, 7)), ("Minor", (0, 3, 7)), ("Maj7", (0, 4, 7, 11)), ("Sus4", (0, 5, 7))):
        x = r({"Model": "Marimba", "Chord": cname, "Detune": 0, "Body": 0})
        f, p = _lines(x[1323:], 44100, 50.0, 1000.0)
        pmax = p.max()
        for iv in ivs:
            want = 130.81 * 2.0 ** (iv / 12.0)
            if p[np.abs(f - want) < want * 0.01].max() < pmax * 0.1:
                bad.append("Chord %s: no line at +%d semitones (%.1f Hz)" % (cname, iv, want))
    # Strum 100: the last note of a Major chord starts 40-200 ms later than with Strum 0
    a = _onset_ms(r({"Model": "Marimba", "Chord": "Major", "Strum": 0, "Detune": 0, "Body": 0}), 196.0)
    b = _onset_ms(r({"Model": "Marimba", "Chord": "Major", "Strum": 100, "Detune": 0, "Body": 0}), 196.0)
    if not 40.0 <= b - a <= 200.0:
        bad.append("Strum 100 moves the last note of a Major chord by %.0f ms (want 40-200)" % (b - a))
    # Decay: the -40 dB time grows with it (Length 2 s), on a string and on a bar
    for name in ("Nylon", "Marimba", "Kalimba"):
        t = [_t40(r({"Model": name, "Decay": d}), 44100) for d in (0, 25, 75)]
        if not (t[0] < t[1] < t[2] or (t[0] < t[1] and t[2] >= 1.7)):
            bad.append("%s: Decay 0 / 25 / 75 give -40 dB times %.2f / %.2f / %.2f s (want rising)" % (name, t[0], t[1], t[2]))
    # Bright (the first 0.5 s) and Hard (the first 0.1 s) raise the share of energy above three times the note on every Model by at least 1 dB
    for mi, name in enumerate(models):
        f0 = _pf_note_hz(name, 3, 0)
        lo, hi = _hf_db(r({"Model": mi, "Bright": 0}), f0, 0, 0.5), _hf_db(r({"Model": mi, "Bright": 100}), f0, 0, 0.5)
        if hi < lo + 1.0:
            bad.append("%s: Bright 0 / 100 put %.1f / %.1f dB above 3 x the note (want 1 dB more)" % (name, lo, hi))
        lo, hi = _hf_db(r({"Model": mi, "Hard": 0}), f0, 0, 0.1), _hf_db(r({"Model": mi, "Hard": 100}), f0, 0, 0.1)
        want = 3.0 if name in ("Koto", "Clav") else 1.0      # the two stiff strings once moved by only 1 dB
        if hi < lo + want:
            bad.append("%s: Hard 0 / 100 put %.1f / %.1f dB above 3 x the note (want %.0f dB more)" % (name, lo, hi, want))
    # the body of the note: the RMS over 50-300 ms is at least -20 dBFS on a string (-22 on a mallet or a bell) at the defaults and across Hard,
    # so that a pick's click, which sets the peak, does not leave the note 20 dB under it
    body = {}
    for mi, name in enumerate(models):
        floor = -20.0 if mi <= 5 else -22.0
        lv = [_rms_db(np.asarray(r({"Model": mi, "Hard": h}), float)[int(0.05 * 44100):int(0.3 * 44100)]) for h in (0, 25, 50, 75, 100)]
        body[name] = min(lv)
        if min(lv) < floor:
            bad.append("%s: the RMS over 50-300 ms is %.1f dBFS at its quietest across Hard (want %.0f)" % (name, min(lv), floor))
    # every knob audible on every Model (spectrum or envelope), through distinct()
    for mi, name in enumerate(models):
        for p in built.params[5:11]:
            ds, de = distinct(r({"Model": mi, p["label"]: p["min"]}), r({"Model": mi, p["label"]: p["max"]}), 1.0)
            if max(ds, de) < 0.3:
                bad.append("%s: %s from %g to %g changes the sound by only %.2f dB (spectrum) and %.2f dB (envelope)" % (name, p["label"], p["min"], p["max"], ds, de))
    # Body: the share of the energy at the Model's first two body resonances (+-12 %) rises by at least 0.5 dB from Body 0 to Body 100
    body_hz = ((105, 210), (98, 205), (120, 250), (160, 320), (60, 110), (150, 450), (250, 500), (90, 180), (130, 260), (800, 1600), (180, 400), (130, 300),
               (180, 500), (200, 500))
    for mi, name in enumerate(models):
        rise = -99.0
        for octave, note in ((4, 6), (3, 0), (2, 3)):      # a note that sits on a resonance leaves nothing to add: the best of three
            sh = []
            for bd in (0, 100):
                x = np.asarray(r({"Model": mi, "Body": bd, "Detune": 0, "Note": note, "Octave": octave}), float)[:44100]
                f = np.fft.rfftfreq(len(x), 1 / 44100)
                q = np.abs(np.fft.rfft(x * np.hanning(len(x)))) ** 2
                inb = np.zeros(len(f), bool)
                for hz in body_hz[mi]:
                    inb |= (f > hz * 0.88) & (f < hz * 1.12)
                sh.append(10 * np.log10(q[inb].sum() / q.sum() + 1e-12))
            rise = max(rise, sh[1] - sh[0])
        if rise < 0.5:
            bad.append("%s: Body 100 puts at most %.1f dB more of the energy at its body resonances than Body 0 (want 0.5 dB)" % (name, rise))
    # Detune: a second voice about 25 cents up beats with the first: the slow ripple of the envelope of the note's own band grows
    def ripple(x, f0):
        x = np.asarray(x, float)[:44100]
        fr = np.fft.fftfreq(len(x), 1 / 44100)
        a = np.abs(np.fft.ifft(np.fft.fft(x) * (np.abs(fr - f0) < f0 * 0.1) * 2.0))     # the analytic signal of the band round f0
        k = 4410
        sm = np.convolve(a, np.ones(k) / k, "same")
        sl = slice(4410, 40000)
        return float(np.std(a[sl] / (sm[sl] + 1e-9)))
    for mi, name in enumerate(models):
        if name in ("Tubular", "Bell"):
            continue      # no strike tone to follow: the band of the written note holds no line
        f0 = _pf_note_hz(name, 3, 0)
        d0 = ripple(r({"Model": mi, "Detune": 0, "Body": 0}), f0)
        d1 = ripple(r({"Model": mi, "Detune": 100, "Body": 0}), f0)
        if d1 < d0 + 0.05:
            bad.append("%s: Detune 0 / 100 give an envelope ripple of %.2f / %.2f in the note's band (want a beat: 0.05 more)" % (name, d0, d1))
    # the worst case for the delay lines and the work: Octave 0, a four-note chord, Detune 100, Strum 100, at 96 kHz, every Model, the rules of section 3
    for mi, name in enumerate(models):
        samples, rets = built.render({"Model": mi, "Octave": 0, "Chord": "Maj7", "Detune": 100, "Strum": 100}, 96000)
        for p in rules(RENDER, samples, rets, False, 96000):
            bad.append("%s Octave 0 Maj7 Detune 100 Strum 100 at 96 kHz: %s" % (name, p))
    # Strum 100: the last note of a Maj7 chord (180 ms) is there on every Model, also at the shortest Decay (the early-end rule does not cut it)
    for mi, name in enumerate(models):
        x = np.asarray(r({"Model": mi, "Chord": "Maj7", "Strum": 100, "Decay": 0, "Length": 0}), float)
        a, b = int(0.185 * 44100), int(0.215 * 44100)
        if len(x) < b or _rms_db(x[a:b]) < -45.0:
            bad.append("%s: Maj7 with Strum 100 and Decay 0 has %d frames and %.0f dBFS at the last note's onset (want it sounding)" % (name, len(x), _rms_db(x[a:b]) if len(x) >= b else -99.0))
    # every Model its own instrument
    xs = [np.asarray(r({"Model": m}), float) for m in range(len(models))]
    for a in range(len(models)):
        for b in range(a + 1, len(models)):
            ds, de = distinct(xs[a], xs[b], 1.0)
            if ds < 2.0 and de < 2.0:
                bad.append("Models %s and %s are alike: spectra differ %.1f dB, envelopes %.1f dB" % (models[a], models[b], ds, de))
    R = RENDER
    show("  pluck_forge: %d Models, worst tuning (cents) %s" % (len(models), " ".join("%s %.2f" % (m, cents[m]) for m in models)))
    show("  pluck_forge: -40 dB time (s) %s" % " ".join("%s %.2f" % (models[i], _t40(xs[i])) for i in range(len(models))))
    show("  pluck_forge: body RMS 50-300 ms (dBFS) %s" % " ".join("%s %.1f" % (m, body[m]) for m in models))
    show("  pluck_forge: centroids (Hz) %s" % " ".join("%.0f" % R.centroid(xs[i]) for i in range(len(models))))
    return bad


def _bands(x, rate=44100, n=24):
    """Power in n log-spaced bands from 100 Hz to 16 kHz (dB) of a Hann-windowed block."""
    import numpy as np
    f = np.fft.rfftfreq(len(x), 1 / rate)
    p = np.abs(np.fft.rfft(np.asarray(x, float) * np.hanning(len(x)))) ** 2
    e = np.geomspace(100, 16000, n + 1)
    return 10 * np.log10(np.array([p[(f >= e[i]) & (f < e[i + 1])].sum() for i in range(n)]) + 1e-3)


# the native render of three settings of the pad of the first release (Motion 0, Air 0): sha256 of the 16-bit samples, first 16 hex digits
PAD_HASHES = (
    ({}, 65402, "0af38f1b0cb78d44"),
    ({"Type": "Choir Ah", "Chord": "Minor", "Length": "Long"}, 65402, "9a586c4e2f6c5e24"),
    ({"Type": "Glass", "Length": "Max"}, 87989, "98b2395065d1b098"),
)


def check_pad_forge(built, r, show):
    """Spec 5.6 'Test': Motion 0 and Air 0 are the pad of the commit before (hashes of the native render), Motion 100 varies the centroid over the
    loop, Air 100 adds energy above 4 kHz that follows the Type, and the join stays continuous with either or both up."""
    import hashlib
    import numpy as np
    bad = []
    types = built.params[0]["options"]
    if [p["label"] for p in built.params[10:]] != ["Motion", "Air"]:
        bad.append("parameters 11 and 12 are %s, want Motion and Air" % [p["label"] for p in built.params[10:]])
    for given, frames, want in PAD_HASHES:
        x = np.asarray(r(given), "<i2")
        got = hashlib.sha256(x.tobytes()).hexdigest()[:16]
        if len(x) != frames or got != want:
            bad.append("%s with Motion 0 and Air 0: %d frames, hash %s (want %d, %s): the first pad is not kept sample for sample" % (given or "defaults", len(x), got, frames, want))

    def windows(x, n=8):
        w = len(x) // n
        return [np.asarray(x[i * w:(i + 1) * w], float) for i in range(n)]

    def centroid(x):
        f = np.fft.rfftfreq(len(x), 1 / 44100)
        p = np.abs(np.fft.rfft(x * np.hanning(len(x)))) ** 2
        return (f * p).sum() / p.sum()

    def tilt(x):
        f = np.fft.rfftfreq(len(x), 1 / 44100)
        p = np.abs(np.fft.rfft(x * np.hanning(len(x)))) ** 2
        return 10 * np.log10(p[f > 1500].sum() / p[f <= 1500].sum() + 1e-12)

    swing, share, added = {}, {}, {}
    for ti, name in enumerate(types):
        x0 = np.asarray(r({"Type": ti}), float)
        x1 = np.asarray(r({"Type": ti, "Motion": 100}), float)
        c = [centroid(w) for w in windows(x1)]
        var = (max(c) - min(c)) / np.mean(c)
        t0, t1 = [tilt(w) for w in windows(x0)], [tilt(w) for w in windows(x1)]
        swing[name] = (var, max(t0) - min(t0), max(t1) - min(t1))
        if var < 0.2:
            bad.append("%s: Motion 100 moves the spectral centroid by only %.0f %% over the loop (want 20)" % (name, var * 100))
        if swing[name][2] < swing[name][1] + 3.0:
            bad.append("%s: the high/low balance swings %.1f dB over the loop at Motion 100 and %.1f dB at Motion 0 (want 3 dB more)" % (name, swing[name][2], swing[name][1]))
        if abs(_rms_db(x1) - _rms_db(x0)) > 2.5:
            bad.append("%s: Motion 100 changes the level by %.1f dB (want under 2.5: it swells in colour, not in loudness)" % (name, _rms_db(x1) - _rms_db(x0)))
        # Air: the share of the energy above 4 kHz
        a1 = np.asarray(r({"Type": ti, "Air": 100}), float)

        def hf(x):
            f = np.fft.rfftfreq(len(x), 1 / 44100)
            p = np.abs(np.fft.rfft(x * np.hanning(len(x)))) ** 2
            return p[(f >= 4000) & (f < 14000)].sum() / p.sum()
        share[name] = (hf(x0), hf(a1))
        added[name] = share[name][1] - share[name][0]
        if name != "Organ" and name != "Glass" and share[name][1] < share[name][0] * 2.0:
            bad.append("%s: Air 100 takes the share above 4 kHz from %.4f to %.4f (want twice)" % (name, share[name][0], share[name][1]))
        if abs(_rms_db(a1) - _rms_db(x0)) > 2.5:
            bad.append("%s: Air 100 changes the level by %.1f dB (want under 2.5)" % (name, _rms_db(a1) - _rms_db(x0)))
        # Motion and Air change the sound, and a seed changes the breath
        if not np.array_equal(x1, x0) and np.array_equal(a1, x0):
            bad.append("%s: Air 100 is the pad" % name)
    # the breath follows the Type: a Type with nothing above its sixteenth harmonic (Organ) gets nothing there, a dark one (Choir Oo, Brass) less
    # than a bright one (SuperSaw, Strings)
    if added["Organ"] > 0.0005:
        bad.append("Organ: Air 100 adds %.4f of the energy above 4 kHz, where the Type has none" % added["Organ"])
    if added["SuperSaw"] < 2.0 * added["Choir Oo"] or added["Strings"] < 2.0 * added["Brass"]:
        bad.append("Air above 4 kHz does not follow the Type: added share SuperSaw %.4f, Choir Oo %.4f, Strings %.4f, Brass %.4f (want twice the dark ones)" %
                   (added["SuperSaw"], added["Choir Oo"], added["Strings"], added["Brass"]))
    # the join: the 2048 frames before the end and the 2048 after the start (as a loop plays them) differ in spectrum no more than two neighbours
    # inside the loop do (+1 dB), and the step across it is no larger than the largest step inside
    for given in ({"Motion": 100}, {"Air": 100}, {"Motion": 100, "Air": 100, "Length": "Max"}):
        for ti, name in enumerate(types):
            x = np.asarray(r(dict(given, Type=ti)), float)
            W = 2048
            dj = np.abs(_bands(x[-W:]) - _bands(x[:W])).mean()
            di = max(np.abs(_bands(x[p - W:p]) - _bands(x[p:p + W])).mean() for p in np.linspace(W, len(x) - W, 12).astype(int))
            step = abs(x[0] - x[-1])
            if dj > di + 1.0:
                bad.append("%s %s: the spectrum jumps %.1f dB across the join (neighbours inside: %.1f)" % (name, given, dj, di))
            if step > np.abs(np.diff(x)).max():
                bad.append("%s %s: the step across the join (%.0f) is larger than the largest inside" % (name, given, step))
    # Motion and Air on the worst chord, at the other host rates (the rules of section 3, the loop join exempt from the tail rules)
    for rate in (48000, 96000):
        for given in ({"Motion": 100, "Air": 100, "Chord": "Maj7", "Voices": 16, "Length": "Max"}, {"Motion": 100, "Air": 100, "Octave": 1, "Length": "Max"}):
            samples, rets = built.render(given, rate)
            for p in rules(RENDER, samples, rets, True, rate, PEAK_LO["pad_forge"]):
                bad.append("%s at %d Hz: %s" % (given, rate, p))
    show("  pad_forge: centroid swing over the loop at Motion 100 (%%) %s" % " ".join("%s %.0f" % (n, swing[n][0] * 100) for n in types))
    show("  pad_forge: high/low balance swing (dB) Motion 0 / 100 %s" % " ".join("%s %.0f/%.0f" % (n, swing[n][1], swing[n][2]) for n in types))
    show("  pad_forge: share of energy above 4 kHz at Air 0 -> 100 %s" % " ".join("%s %.4f>%.4f" % (n, share[n][0], share[n][1]) for n in types))
    return bad



CHECKS = {"drum_forge": check_drum_forge, "break_forge": check_break_forge, "synth_forge": check_synth_forge, "pluck_forge": check_pluck_forge, "pad_forge": check_pad_forge, "fx_forge": check_fx_forge}


# ---- the generic rules ----

def param_sets(built, type_index, rng):
    """Defaults, all-minimum, all-maximum and 8 random sets, each with the first list parameter at `type_index`."""
    first = built.params[0]
    sets = [("defaults", {})]
    lo, hi = {}, {}
    for p in built.params[1:]:
        if p["type"] == "l":
            lo[p["label"]], hi[p["label"]] = 0, len(p["options"]) - 1
        else:
            lo[p["label"]], hi[p["label"]] = p["min"], p["max"]
    sets.append(("minimum", lo))
    sets.append(("maximum", hi))
    for k in range(8):
        v = {}
        for p in built.params[1:]:
            if p["type"] == "l":
                v[p["label"]] = rng.randrange(len(p["options"]))
            else:
                step = p["step"] or 1.0
                v[p["label"]] = p["min"] + step * rng.randrange(int((p["max"] - p["min"]) / step) + 1)
        sets.append(("random %d" % k, v))
    out = []
    for name, v in sets:
        v = dict(v)
        v[first["label"]] = type_index
        out.append((name, v))
    return out


def rules(R, samples, rets, loop, rate=44100, peak_lo=-3.0, open_end=False):
    """The problems of section 3 rules 1-3 that one render shows."""
    bad = []
    m = R.metrics(samples, rate)
    if m["frames"] == 0:
        return ["no sound"]
    if not peak_lo <= m["peak_db"] <= -0.3:
        bad.append("peak %.2f dBFS (want %g to -0.3)" % (m["peak_db"], peak_lo))
    if m["full_run"] > 4:
        bad.append("%d samples in a row at full scale" % m["full_run"])
    if m["dc"] > 0.01:
        bad.append("DC %.2f %% of the peak" % (m["dc"] * 100))
    if not loop and not open_end:
        if m["tail_zero_ms"] > 10.0:
            bad.append("%.1f ms of zeros at the end" % m["tail_zero_ms"])
        if abs(samples[-1]) > 327:
            bad.append("the last frame is %d, not silence" % samples[-1])
    if m["frames"] > 88200 or any(r > 8192 for r in rets):
        bad.append("too long or a call returned more than offered")
    return bad


def main():
    global RENDER
    host = load("ptfx_host", os.path.join(ROOT, "tools", "ptfx_host.py"))
    cc = host.find_cc()
    if not cc:
        print("ptfx_sound: %s: no native C compiler%s" % ("FAILED" if ci() else "skipped", ", and O3_CI=1" if ci() else ""))
        return 1 if ci() else 77
    try:
        import numpy  # noqa: F401
    except ImportError:
        print("ptfx_sound: %s: no numpy%s" % ("FAILED" if ci() else "skipped", ", and O3_CI=1" if ci() else ""))
        return 1 if ci() else 77
    RENDER = R = load("ptfx_render", os.path.join(ROOT, "tools", "ptfx_render.py"))
    failed = 0
    ran = 0
    only = os.environ.get("O3_PTFX_ONLY", "").split()  # while iterating on one plugin: O3_PTFX_ONLY=fx_forge
    if only and not any(stem in PLUGINS for stem in only):
        print("ptfx_sound: FAILED: O3_PTFX_ONLY names no known plugin (%s; known: %s)" % (" ".join(only), " ".join(PLUGINS)))
        return 1
    with tempfile.TemporaryDirectory() as tmp:
        for stem in PLUGINS:
            if only and stem not in only:
                continue
            built = R.Built(stem, tmp, cc)
            ran += 1
            first = built.params[0]
            rng = random.Random(20261211)
            runs = 0
            problems = []
            for ti, item in enumerate(first["options"]):
                for name, given in param_sets(built, ti, rng):
                    samples, rets = built.render(given)
                    runs += 1
                    for p in rules(R, samples, rets, stem in LOOPS or (stem, item) in LOOP_TYPES, 44100, PEAK_LO.get(stem, -3.0), (stem, item) in OPEN_END_TYPES):
                        problems.append("%s %s: %s" % (item, name, p))
                    if name in ("defaults", "random 0") and built.render(given)[0] != samples:
                        problems.append("%s %s: two runs with the same values differ" % (item, name))
            # the host's own sample rate (48 and 96 kHz are possible): every Type once with Room 100, rules 1-3 only; a write past the scratch raises
            for rate in (48000, 96000):
                for ti, item in enumerate(first["options"]):
                    try:
                        samples, rets = built.render({first["label"]: ti, "Room": 100} if any(q["label"] == "Room" for q in built.params) else {first["label"]: ti}, rate)
                    except RuntimeError as e:
                        problems.append("%s at %d Hz: %s" % (item, rate, e))
                        continue
                    runs += 1
                    for p in rules(R, samples, rets, stem in LOOPS or (stem, item) in LOOP_TYPES, rate, PEAK_LO.get(stem, -3.0), (stem, item) in OPEN_END_TYPES):
                        problems.append("%s at %d Hz: %s" % (item, rate, p))
            # the pitched generators: the all-minimum and all-maximum sets at the other host rates too (the longest chords and delay lines)
            if stem in PITCHED:
                for rate in (48000, 96000):
                    for ti, item in enumerate(first["options"]):
                        for name, given in param_sets(built, ti, rng)[1:3]:
                            try:
                                samples, rets = built.render(given, rate)
                            except RuntimeError as e:
                                problems.append("%s %s at %d Hz: %s" % (item, name, rate, e))
                                continue
                            runs += 1
                            for p in rules(R, samples, rets, stem in LOOPS, rate, PEAK_LO.get(stem, -3.0)):
                                problems.append("%s %s at %d Hz: %s" % (item, name, rate, p))
            render = lambda g, b=built: b.render(g)[0]
            problems += CHECKS[stem](built, render, print)
            if problems:
                failed += 1
                print("ptfx_sound: FAILED: %s: %d problem(s) in %d renders" % (stem, len(problems), runs))
                for p in problems[:40]:
                    print("  " + p)
            else:
                print("ptfx_sound: OK %s: %d renders, %d Types" % (stem, runs, len(first["options"])))
    if failed:
        return 1
    print("ptfx_sound: OK (%d of %d generator(s) run)" % (ran, len(PLUGINS)))
    return 0


RENDER = None

if __name__ == "__main__":
    sys.exit(main())
