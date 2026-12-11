#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The ears of the generator plugins (OS-GENPACK2 G0): render a .ptfx generator of modules/ptfx on the build machine and measure the sound.

usage:
  ptfx_render.py STEM [Label=value ...] [-o out.wav]
  ptfx_render.py --demo [DIR]            one WAV per list item of the first list parameter for every generator of ours, plus the named
                                         parameter sets of DEMO_SETS (DIR defaults to build-ptfx-demo, which is untracked)

STEM is the folder of modules/ptfx (drum_forge). The source is compiled natively against libm with the stand-in host of tools/ptfx_host.py (the
harness of tests/ptfx_pack_test.py), all parameters are set (the defaults of the source, then the Label=value pairs: a number, or the name of a list
item) and the generator is called the way the host does it: blocks of 8,192 frames until it returns 0 or 88,200 frames are made. The result is
written as a 16-bit mono WAV at 44.1 kHz, and its metrics are printed (peak, RMS, DC, length, time to -40 dB, spectral centroid).

tests/ptfx_sound_test.py imports this file for `render`, `metrics` and `spectrum`. numpy is needed for the metrics only. Not part of any firmware.
"""
import importlib.util
import math
import os
import sys
import tempfile
import wave

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "modules", "ptfx")
RATE = 44100


def _load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


HOST = _load("ptfx_host", os.path.join(ROOT, "tools", "ptfx_host.py"))
PACK = _load("ptfx_pack", os.path.join(ROOT, "tools", "ptfx_pack.py"))

# Named parameter sets for --demo: stem -> [(file name, {label: value})]. Values as on the command line. A plugin adds its own sets here.
DEMO_SETS = {
    "pad_forge": [
        ("strings_motion", {"Type": "Strings", "Note": "A", "Octave": 2, "Chord": "Minor", "Motion": 70, "Length": "Max"}),
        ("choir_air_motion", {"Type": "Choir Ah", "Note": "D", "Octave": 3, "Chord": "Maj7", "Motion": 60, "Air": 55, "Length": "Max"}),
    ],
    "pluck_forge": [
        ("nylon_chord_strum", {"Model": "Nylon", "Note": "A", "Octave": 3, "Chord": "Minor", "Strum": 60, "Length": "2 s"}),
        ("steel_pick_bright", {"Model": "Steel", "Note": "E", "Octave": 3, "Hard": 80, "Bright": 65, "Length": "2 s"}),
        ("koto_twang", {"Model": "Koto", "Note": "D", "Octave": 3, "Chord": "Fifth", "Strum": 30, "Length": "1 s"}),
        ("clav_funk", {"Model": "Clav", "Note": "E", "Octave": 3, "Chord": "Min7", "Length": "0.5 s"}),
        ("kalimba_sus4", {"Model": "Kalimba", "Note": "C", "Octave": 3, "Chord": "Sus4", "Strum": 20, "Length": "2 s"}),
        ("marimba_major", {"Model": "Marimba", "Note": "G", "Octave": 3, "Chord": "Major", "Strum": 15, "Length": "1 s"}),
        ("vibes_maj7", {"Model": "Vibes", "Note": "F", "Octave": 3, "Chord": "Maj7", "Strum": 25, "Decay": 70, "Length": "2 s"}),
        ("bell_deep", {"Model": "Bell", "Note": "C", "Octave": 2, "Detune": 40, "Length": "2 s"}),
        ("epiano_bark", {"Model": "E-Piano", "Note": "A", "Octave": 3, "Chord": "Min7", "Hard": 80, "Strum": 10, "Length": "2 s"}),
    ],
    "break_forge": [
        ("jungle_170", {"Style": "Jungle", "BPM": 170, "Kit": "Hard", "Ghosts": 50, "Glue": 50}),
        ("boom_bap_120", {"Style": "Boom Bap", "BPM": 120, "Kit": "LoFi", "Swing": 55, "Room": 20}),
        ("house_124", {"Style": "House", "BPM": 124, "Kit": "Analog", "Glue": 45}),
        ("trap_140", {"Style": "Trap", "BPM": 140, "Kit": "Hard", "Drive": 35}),
        ("latin_120", {"Style": "Latin", "BPM": 120, "Kit": "Acoustic", "Room": 25}),
        ("shuffle_acoustic", {"Style": "Shuffle", "BPM": 120, "Kit": "Acoustic", "Swing": 30}),
        ("random_7", {"Style": "Random", "Vari": 7, "BPM": 130, "Kit": "Metal"}),
    ],
    "fx_forge": [
        ("riser_8", {"Type": "Riser", "Range": 70, "Curve": "Exp", "Rate": 55, "Room": 45}),
        ("downer", {"Type": "Downer", "Length": "1 s", "Curve": "Log", "Room": 40}),
        ("noise_up_whistle", {"Type": "Noise Up", "Reso": 75, "Tone": 70, "Room": 40}),
        ("impact_big", {"Type": "Impact", "Pitch": -4, "Range": 80, "Room": 60, "Drive": 35}),
        ("sub_drop_1s", {"Type": "Sub Drop", "Length": "1 s", "Tone": 70, "Drive": 40}),
        ("rev_crash", {"Type": "Rev Crash", "Room": 25}),
        ("laser_burst", {"Type": "Laser", "Rate": 75, "Reso": 60}),
        ("siren_wide", {"Type": "Siren", "Range": 85, "Rate": 30}),
        ("alarm_fast", {"Type": "Alarm", "Rate": 70, "Depth": 70}),
        ("computer_steps", {"Type": "Computer", "Rate": 55, "Reso": 65, "Seed": 11}),
        ("glitch_crushed", {"Type": "Glitch", "Depth": 70, "Reso": 50, "Seed": 5}),
        ("wind_loop", {"Type": "Wind", "Length": "2 s", "Reso": 55, "Rate": 30}),
        ("vinyl_loop", {"Type": "Vinyl", "Length": "2 s", "Rate": 50, "Depth": 55}),
        ("tape_stop_exp", {"Type": "Tape Stop", "Curve": "Exp", "Length": "1 s"}),
        ("bubbles_pond", {"Type": "Bubbles", "Rate": 60, "Depth": 70, "Room": 35}),
    ],
    "synth_forge": [
        ("supersaw_stab_minor", {"Model": "SuperSaw", "Note": "A", "Octave": 3, "Chord": "Minor", "Amp": "Stab", "Cutoff": 45, "EnvAmt": 70, "Detune": 45, "Length": "0.5 s"}),
        ("reese_growl", {"Model": "Reese", "Octave": 1, "Drive": 55, "Reso": 40, "Amp": "Hold", "Length": "2 s"}),
        ("hoover_rave", {"Model": "Hoover", "Note": "D", "Octave": 3, "Chord": "Fifth", "Amp": "Stab", "Length": "1 s"}),
        ("sync_lead_sweep", {"Model": "Sync Lead", "Note": "E", "Octave": 3, "EnvAmt": 85, "FltDcy": 55, "Amp": "Hold", "Length": "1 s"}),
        ("fm_bass_pluck", {"Model": "FM Bass", "Note": "F", "Octave": 1, "Amp": "Pluck", "Length": "1 s"}),
        ("organ_chord", {"Model": "Organ", "Note": "G", "Octave": 3, "Chord": "Maj7", "Amp": "Gate", "Detune": 50, "Length": "1 s"}),
        ("sub_bass_c1", {"Model": "Sub Bass", "Octave": 1, "Amp": "Bass", "Length": "1 s"}),
        ("noise_tone_zap", {"Model": "Noise Tone", "Octave": 4, "EnvAmt": 100, "FltDcy": 40, "Amp": "Pluck", "Length": "0.5 s"}),
    ],
    "drum_forge": [
        ("kick_deep", {"Type": "Kick", "Tune": -5, "Decay": 70, "Punch": 65, "Bend": 45, "Body": 80, "Drive": 35}),
        ("kick_punchy", {"Type": "Kick", "Punch": 85, "Bend": 15, "Snap": 80, "Decay": 35, "Drive": 40}),
        ("kick_hard_tech", {"Type": "Kick Hard", "Drive": 60, "Decay": 45}),
        ("snare_tight_room", {"Type": "Snare", "Decay": 30, "Snap": 80, "Room": 35}),
        ("clap_big", {"Type": "Clap", "Color": 70, "Room": 45, "Decay": 60}),
        ("hat_metal", {"Type": "Hat Close", "Color": 60, "Tone": 70}),
        ("hat_open_long", {"Type": "Hat Open", "Decay": 80}),
        ("tom_low", {"Type": "Tom", "Tune": -8, "Punch": 70, "Decay": 65}),
        ("zap_fm", {"Type": "Zap", "Color": 70, "Bend": 40}),
    ],
}


class RenderError(Exception):
    pass


def source_path(stem):
    return os.path.join(SRC, stem, stem + ".c")


def own_generators():
    """The stems of our own generators: the GENERATOR flag and the author track3r-os (the tracker-ce ones are kept as they are)."""
    out = []
    for stem in sorted(os.listdir(SRC)):
        path = source_path(stem)
        if not os.path.isfile(path):
            continue
        with open(path) as f:
            text = f.read()
        flags = HOST.tag(text, "FLAGS") or ""
        if "GENERATOR" in flags and (HOST.tag(text, "AUTHOR") or "") == "track3r-os":
            out.append(stem)
    return out


class Built:
    """One generator, compiled once into `workdir`; `render` makes any number of runs from it (each from a fresh copy of the .so: the plugin keeps
    its state in statics)."""

    def __init__(self, stem, workdir, cc=None, opt="-O2"):
        self.stem = stem
        self.workdir = workdir
        self.side = PACK.side_from_source(source_path(stem))
        self.params = self.side["params"]
        self.scratch = self.side["scratch"]
        self.so = os.path.join(workdir, stem + ".so")
        err = HOST.compile_native(source_path(stem), os.path.join(SRC, "sdk"), self.so, cc, opt)
        if err is not None:
            raise RenderError("%s did not compile natively:\n%s" % (stem, err))
        self._runs = 0

    def defaults(self):
        return {p["label"]: p["default"] for p in self.params}

    def value(self, label, v):
        """A number from a number or the name of a list item, checked against the range of the parameter."""
        for p in self.params:
            if p["label"].lower() == label.lower():
                break
        else:
            raise RenderError("%s has no parameter %r (it has %s)" % (self.stem, label, ", ".join(q["label"] for q in self.params)))
        if p["type"] == "l":
            items = p["options"]
            if isinstance(v, str):
                for i, o in enumerate(items):
                    if o.lower() == v.lower():
                        return p["label"], float(i)
                try:
                    v = float(v)
                except ValueError:
                    raise RenderError("%s: %s has no item %r (it has %s)" % (self.stem, p["label"], v, ", ".join(items)))
            if not 0 <= v < len(items):
                raise RenderError("%s: %s item %d is out of 0..%d" % (self.stem, p["label"], v, len(items) - 1))
            return p["label"], float(v)
        v = float(v)
        if not p["min"] <= v <= p["max"]:
            raise RenderError("%s: %s = %g is out of %g..%g" % (self.stem, p["label"], v, p["min"], p["max"]))
        return p["label"], v

    def values(self, given):
        vals = self.defaults()
        for k, v in (given or {}).items():
            label, num = self.value(k, v)
            vals[label] = num
        return [vals[p["label"]] for p in self.params]

    def render(self, given=None, rate=RATE):
        """Run the generator with the defaults and the `given` {label: value} at the host sample rate `rate`. Returns (int16 samples as a list,
        the return of each call). A write past the declared scratch raises RuntimeError."""
        self._runs += 1
        so = os.path.join(self.workdir, "%s_run%d.so" % (self.stem, self._runs))
        with open(self.so, "rb") as f, open(so, "wb") as g:
            g.write(f.read())
        plug = HOST.Plugin(so, self.scratch, rate)
        plug.set_params(self.values(given))
        try:
            res = plug.generate()
            if not plug.guard_ok():
                raise RuntimeError("%s wrote past its declared scratch (%d bytes) at %d Hz" % (self.stem, self.scratch, rate))
            return res
        finally:
            os.remove(so)


def render(stem, given=None, workdir=None):
    """One-off: compile and run. Returns (samples, returns)."""
    if workdir:
        return Built(stem, workdir).render(given)
    with tempfile.TemporaryDirectory() as tmp:
        return Built(stem, tmp).render(given)


def write_wav(path, samples):
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(b"".join(int(v).to_bytes(2, "little", signed=True) for v in samples))


def spectrum(x, rate=RATE):
    """(frequencies, power) of the whole signal (a Hann window, zero padded to a power of two)."""
    import numpy as np
    x = np.asarray(x, dtype=np.float64)
    n = 1 << max(10, int(math.ceil(math.log2(max(len(x), 2)))))
    w = np.hanning(len(x)) if len(x) > 1 else np.ones(1)
    sp = np.fft.rfft(x * w, n)
    return np.fft.rfftfreq(n, 1.0 / rate), (sp.real ** 2 + sp.imag ** 2)


def envelope_db(x, win=0.002, rate=RATE):
    """RMS in windows of `win` seconds, in dB re the loudest window: (times of the window starts, dB)."""
    import numpy as np
    x = np.asarray(x, dtype=np.float64)
    n = max(1, int(win * rate))
    k = len(x) // n
    if k == 0:
        return np.zeros(1), np.zeros(1)
    rms = np.sqrt(np.mean(x[:k * n].reshape(k, n) ** 2, axis=1))
    peak = rms.max()
    db = 20.0 * np.log10(np.maximum(rms, 1e-9) / peak) if peak > 0 else np.full(k, -180.0)
    return np.arange(k) * n / rate, db


def time_to(x, level_db=-40.0, rate=RATE):
    """The time (s) after which the 2 ms RMS envelope stays under `level_db` re its loudest window."""
    import numpy as np
    t, db = envelope_db(x, rate=rate)
    above = np.nonzero(db > level_db)[0]
    return float(t[above[-1]] + 0.002) if len(above) else 0.0


def centroid(x, rate=RATE):
    import numpy as np
    f, p = spectrum(x, rate)
    s = p.sum()
    return float((f * p).sum() / s) if s > 0 else 0.0


def metrics(samples, rate=RATE):
    """The numbers the sound test and the engineer read: peak (dBFS), longest run at full scale, RMS (dBFS), DC (fraction of the peak), length (s),
    the trailing zeros (ms), the time to -40 dB (s) and the spectral centroid (Hz)."""
    import numpy as np
    x = np.asarray(samples, dtype=np.float64)
    if len(x) == 0:
        return {"frames": 0, "peak_db": -180.0, "full_run": 0, "rms_db": -180.0, "dc": 0.0, "seconds": 0.0, "tail_zero_ms": 0.0, "t40": 0.0,
                "centroid": 0.0}
    peak = float(np.max(np.abs(x)))
    full = 0
    run = 0
    for v in x:
        if abs(v) >= 32767:
            run += 1
            full = max(full, run)
        else:
            run = 0
    nz = np.nonzero(x)[0]
    tail = (len(x) - 1 - nz[-1]) if len(nz) else len(x)
    rms = float(np.sqrt(np.mean(x ** 2)))
    return {"frames": len(x), "peak_db": 20 * math.log10(max(peak, 1e-9) / 32768.0), "full_run": full,
            "rms_db": 20 * math.log10(max(rms, 1e-9) / 32768.0), "dc": float(abs(x.mean()) / peak) if peak > 0 else 0.0,
            "seconds": len(x) / rate, "tail_zero_ms": tail * 1000.0 / rate, "t40": time_to(x, -40.0, rate), "centroid": centroid(x, rate)}


def format_metrics(m):
    return ("%6.3f s  peak %6.2f dB  rms %6.2f dB  dc %.4f  t-40 %6.3f s  centroid %7.0f Hz  tail0 %5.1f ms"
            % (m["seconds"], m["peak_db"], m["rms_db"], m["dc"], m["t40"], m["centroid"], m["tail_zero_ms"]))


def demo(outdir):
    """One WAV per item of the first list parameter, for every generator of ours, then the named sets."""
    os.makedirs(outdir, exist_ok=True)
    count = 0
    with tempfile.TemporaryDirectory() as tmp:
        for stem in own_generators():
            b = Built(stem, tmp)
            lists = [p for p in b.params if p["type"] == "l"]
            jobs = []
            if lists:
                first = lists[0]
                for i, name in enumerate(first["options"]):
                    jobs.append(("%s_%s_%02d_%s" % (stem, first["label"].lower(), i, "".join(c if c.isalnum() else "" for c in name.lower())),
                                 {first["label"]: i}))
            else:
                jobs.append((stem, {}))
            for name, given in DEMO_SETS.get(stem, []):
                jobs.append(("%s_set_%s" % (stem, name), given))
            for fname, given in jobs:
                samples, _ = b.render(given)
                path = os.path.join(outdir, fname + ".wav")
                write_wav(path, samples)
                print("%-44s %s" % (fname, format_metrics(metrics(samples))))
                count += 1
    print("ptfx_render: %d file(s) in %s" % (count, outdir))
    return 0


def main(argv):
    if not argv or argv[0] in ("-h", "--help"):
        print(__doc__)
        return 0 if argv else 2
    if argv[0] == "--demo":
        return demo(argv[1] if len(argv) > 1 else os.path.join(ROOT, "build-ptfx-demo"))
    stem = argv[0]
    given = {}
    out = None
    i = 1
    while i < len(argv):
        a = argv[i]
        if a in ("-o", "--out"):
            out = argv[i + 1]
            i += 2
            continue
        if "=" not in a:
            print("ptfx_render: %r is not Label=value" % a, file=sys.stderr)
            return 2
        k, v = a.split("=", 1)
        given[k] = v
        i += 1
    if not os.path.isfile(source_path(stem)):
        print("ptfx_render: no modules/ptfx/%s/%s.c" % (stem, stem), file=sys.stderr)
        return 2
    try:
        samples, rets = render(stem, given)
    except (RenderError, RuntimeError, PACK.PackError) as e:
        print("ptfx_render: %s" % e, file=sys.stderr)
        return 1
    out = out or os.path.join(ROOT, "build-ptfx-demo", stem + ".wav")
    write_wav(out, samples)
    print("%s: %d call(s), %s" % (out, len(rets), format_metrics(metrics(samples))))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
