#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""ctest `modpreset_render` (OS-MODSOUND T1): renders every factory preset of the four instrument modules through the module's host build and checks the sound.

usage: modpreset_render_test.py REPO_ROOT RENDER_EXE STEM=SO [STEM=SO ...]            the check (exit 0 = pass)
       modpreset_render_test.py REPO_ROOT RENDER_EXE STEM=SO ... --report [NAME]      the sound designer's table of every preset (or of NAME) of the given stems

RENDER_EXE is `o3m_render` (modules/tests/o3m_render.cpp): the module's host shared object driven through the ABI as the OS drives it, a note held and released, raw float32 on
stdout. The instance starts at the module's defaults and the preset's values go on top, which is what a preset load does (the unlisted parameters take their defaults).

Per preset, for C-3 (note 36) and C-5 (note 60, the default "middle C" of the Pattern's names; velocity 127, the worst case for the level): held 0.5 s, released, 1.5 s in all:
  - not silent and not clipping: the peak is between -24 dBFS and 0 dBFS (|x| <= 1.0), every sample finite;
  - a `PC ` preset (a drum or a percussion hit) is also played for a 50 ms gate (a tracker step cut short): it must still speak (peak above -30 dBFS) and not clip;
  - the pack's presets differ: the spectral distance of every pair (below) is at least MIN_NEW_DB, or MIN_LEGACY_DB between two of the presets that shipped before OS-MODSOUND.
The spectral distance is the RMS difference, over both notes, four time windows (0-60 ms, 60-250 ms, 250-500 ms held, 500-900 ms released) and 24 bands from 60 Hz to 16 kHz, of the
band levels in dB, each note's levels normalised to its own loudest band of its loudest window and floored at -60 dB: a level change alone is no difference, a different timbre, pitch
or envelope is. Names are 1..12 characters with one of the prefixes below (a pack's convention for the F5 list: it sorts the pack by kind).
"""
import json
import os
import subprocess
import sys

import numpy as np

RATE = 44100
NOTES = (36, 60)  # C-3, C-5 (the pattern's note names start at C0: note 60 is C-5, the default MIDDLE C)
HOLD = 22050  # 0.5 s
TOTAL = 66150  # 1.5 s
GATE = 2205  # 50 ms
PEAK_MIN_DB = -24.0
PEAK_MAX_DB = 0.0
GATE_MIN_DB = -30.0
MIN_LEGACY_DB = 3.0  # between two original presets (kept as they were): their closest pairs are TB-303 Acid Bass / Slide Bass 3.7, FM Electric Piano / Noisy Tom 5.2, Chip Square Lead / Pwm Pad 5.7
MIN_NEW_DB = 5.0  # any pair with a new preset: the closest pair measures 6.4 dB (most are above 8); 5.0 leaves a margin for float differences across machines
NAME_MAX = 12
PREFIXES = ("BS ", "LD ", "KY ", "PD ", "PC ", "FX ")  # factory presets by kind; the four originals keep their names
LEGACY = {"chip": ("Square Lead", "Tri Bass", "Noise Hat", "Arp Chord", "Zap", "Pwm Pad"),
          "fm": ("Electric Piano", "Bell", "Fm Bass", "Brass", "Noisy Tom"),
          "sid": ("Saw Lead", "Pulse Bass", "Noise Drum", "Tri Arp", "Filter Sweep"),
          "tb303": ("Acid Bass", "Squelch", "Deep Sub", "Slide Bass", "Zap Lead")}
COUNTS = {"chip": 24, "fm": 24, "sid": 24, "tb303": 16}
WINDOWS = ((0.0, 0.06), (0.06, 0.25), (0.25, 0.5), (0.5, 0.9))
BAND_EDGES = np.geomspace(60.0, 16000.0, 25)
FLOOR_DB = -60.0

FAILS = []


def check(cond, msg):
    if not cond:
        FAILS.append(msg)
        print("FAIL: " + msg)


def load_pack(root, stem):
    with open(os.path.join(root, "modules", stem, "module.json")) as f:
        params = json.load(f)["params"]
    index = {}
    for i, p in enumerate(params):
        index.setdefault(p["name"].lower(), i)
    with open(os.path.join(root, "modules", stem, "presets.json")) as f:
        pack = json.load(f)["presets"]
    return index, pack


def render(exe, so, index, values, note, hold, total):
    args = [exe, so, str(note), "127", str(hold), str(total)]
    for name, value in values.items():
        args.append("%d=%r" % (index[name.lower()], float(value)))
    out = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)
    if out.returncode != 0:
        raise RuntimeError("o3m_render failed: %s" % out.stderr.decode(errors="replace"))
    return np.frombuffer(out.stdout, dtype="<f4").astype(np.float64)


def peak_db(x):
    p = float(np.max(np.abs(x))) if len(x) else 0.0
    return 20.0 * np.log10(p) if p > 0.0 else -200.0


def band_levels(x, t0, t1):
    """Band energies (dB, 24 bands) of x[t0:t1] seconds (Hann window, one FFT of up to 4096 points)."""
    a, b = int(t0 * RATE), min(int(t1 * RATE), len(x))
    seg = x[a:b][:4096]
    n = len(seg)
    if n < 64:
        return np.full(len(BAND_EDGES) - 1, -200.0)
    spec = np.abs(np.fft.rfft(seg * np.hanning(n), 4096)) ** 2 / n
    freqs = np.fft.rfftfreq(4096, 1.0 / RATE)
    out = np.empty(len(BAND_EDGES) - 1)
    for k in range(len(out)):
        sel = (freqs >= BAND_EDGES[k]) & (freqs < BAND_EDGES[k + 1])
        out[k] = 10.0 * np.log10(float(spec[sel].sum()) + 1e-20)
    return out


def feature(renders):
    """One preset's feature vector: for each note the band levels of the four windows, normalised to the loudest and floored."""
    parts = []
    for x in renders:
        lv = np.array([band_levels(x, a, b) for a, b in WINDOWS])
        lv = lv - lv.max()
        parts.append(np.maximum(lv, FLOOR_DB).ravel())
    return np.concatenate(parts)


def distance(fa, fb):
    return float(np.sqrt(np.mean((fa - fb) ** 2)))


def centroid(x, t0, t1):
    a, b = int(t0 * RATE), min(int(t1 * RATE), len(x))
    seg = x[a:b][:4096]
    if len(seg) < 64:
        return 0.0
    spec = np.abs(np.fft.rfft(seg * np.hanning(len(seg)), 4096))
    freqs = np.fft.rfftfreq(4096, 1.0 / RATE)
    s = float(spec.sum())
    return float((spec * freqs).sum() / s) if s > 1e-9 else 0.0


def rms_db(x, t0, t1):
    seg = x[int(t0 * RATE):min(int(t1 * RATE), len(x))]
    if len(seg) == 0:
        return -200.0
    r = float(np.sqrt(np.mean(seg ** 2)))
    return 20.0 * np.log10(r) if r > 0 else -200.0


def render_pack(exe, so, index, pack):
    out = []
    for preset in pack:
        r = [render(exe, so, index, preset["values"], n, HOLD, TOTAL) for n in NOTES]
        g = render(exe, so, index, preset["values"], NOTES[0], GATE, RATE)
        out.append((r, g))
    return out


def report(root, exe, sos, only):
    f0 = 440.0 * 2.0 ** ((NOTES[1] - 69) / 12.0)
    for stem, so in sos.items():
        index, pack = load_pack(root, stem)
        print("== %s: %d presets (C-5 = %.1f Hz; brightness = spectral centroid / f0)" % (stem, len(pack), f0))
        print("%-13s %6s %6s | rms dB at C-5: 0-50ms 50-150 150-500 500-700 700-1500 | brightness 10-60ms 100-300 400-500 | gate50" % ("name", "pk36", "pk60"))
        for preset in pack:
            if only and preset["name"] != only:
                continue
            r = [render(exe, so, index, preset["values"], n, HOLD, TOTAL) for n in NOTES]
            g = render(exe, so, index, preset["values"], NOTES[0], GATE, RATE)
            x = r[1]
            env = " ".join("%7.1f" % rms_db(x, a, b) for a, b in ((0, .05), (.05, .15), (.15, .5), (.5, .7), (.7, 1.5)))
            cen = " ".join("%6.1f" % (centroid(x, a, b) / f0) for a, b in ((0.01, 0.06), (0.1, 0.3), (0.4, 0.5)))
            print("%-13s %6.1f %6.1f | %s | %s | %6.1f" % (preset["name"], peak_db(r[0]), peak_db(r[1]), env, cen, peak_db(g)))
        feats = [feature(r) for r, _ in render_pack(exe, so, index, pack)]
        worst = sorted(((distance(feats[i], feats[j]), pack[i]["name"], pack[j]["name"]) for i in range(len(pack)) for j in range(i + 1, len(pack))))[:8]
        print("closest pairs: " + "; ".join("%s / %s %.1f" % (a, b, d) for d, a, b in worst))


def run_check(root, exe, sos):
    for stem, so in sos.items():
        index, pack = load_pack(root, stem)
        names = [p["name"] for p in pack]
        check(len(pack) == COUNTS[stem], "%s: %d presets, wanted %d" % (stem, len(pack), COUNTS[stem]))
        check(len(set(n.lower() for n in names)) == len(names), "%s: a name twice" % stem)
        for legacy in LEGACY[stem]:
            check(legacy in names, "%s: the original preset %r is gone" % (stem, legacy))
        with open(os.path.join(root, "tests", "modpreset_legacy.json")) as f:  # the presets of origin/dev before OS-MODSOUND: values pinned, not only names
            pinned = json.load(f)["synths"][stem]
        by_name = {p["name"]: p["values"] for p in pack}
        for lname, lvalues in pinned.items():
            check(by_name.get(lname) == lvalues, "%s: the original preset %r changed its values" % (stem, lname))
        for n in names:
            check(len(n) <= NAME_MAX or n in LEGACY[stem], "%s/%s: name over %d characters" % (stem, n, NAME_MAX))
            check(n in LEGACY[stem] or n.startswith(PREFIXES), "%s/%s: no kind prefix (%s)" % (stem, n, ", ".join(PREFIXES)))
        feats = []
        for preset in pack:
            name = "%s/%s" % (stem, preset["name"])
            renders = []
            for note in NOTES:
                x = render(exe, so, index, preset["values"], note, HOLD, TOTAL)
                renders.append(x)
                check(bool(np.all(np.isfinite(x))), "%s note %d: a sample is not finite" % (name, note))
                p = peak_db(x)
                check(PEAK_MIN_DB <= p <= PEAK_MAX_DB, "%s note %d: peak %.1f dBFS outside %.0f..%.0f" % (name, note, p, PEAK_MIN_DB, PEAK_MAX_DB))
                check(float(np.max(np.abs(x))) <= 1.0, "%s note %d: clips (|x| > 1)" % (name, note))
            if preset["name"].startswith("PC "):
                g = render(exe, so, index, preset["values"], NOTES[0], GATE, RATE)
                gp = peak_db(g)
                check(GATE_MIN_DB <= gp <= PEAK_MAX_DB, "%s: 50 ms gate peak %.1f dBFS outside %.0f..%.0f" % (name, gp, GATE_MIN_DB, PEAK_MAX_DB))
            feats.append(feature(renders))
        for i in range(len(pack)):
            for j in range(i + 1, len(pack)):
                d = distance(feats[i], feats[j])
                floor = MIN_LEGACY_DB if names[i] in LEGACY[stem] and names[j] in LEGACY[stem] else MIN_NEW_DB
                check(d >= floor, "%s: %r and %r are near copies (spectral distance %.1f dB < %.1f)" % (stem, names[i], names[j], d, floor))
        print("%s: %d presets rendered" % (stem, len(pack)))
    print("modpreset_render: %d checks failed" % len(FAILS))
    return 1 if FAILS else 0


def main(argv):
    root, exe = os.path.abspath(argv[1]), argv[2]
    rest = argv[3:]
    do_report = "--report" in rest
    only = None
    if do_report:
        at = rest.index("--report")
        tail = rest[at + 1:]
        rest = rest[:at]
        only = tail[0] if tail else None
    sos = {}
    for a in rest:
        stem, _, path = a.partition("=")
        sos[stem] = path
    if do_report:
        report(root, exe, sos, only)
        return 0
    return run_check(root, exe, sos)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
