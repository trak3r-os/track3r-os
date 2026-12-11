# OS-GENPACK2 — A second pack of Sample Editor generators

Status: specified 2026-12-11 · **Level B** (offline `.ptfx` plugins on the card; no firmware change, no format change, 0 flash, 0 SRAM, 0 CPU per block) · asked by the maintainer 2026-12-11 ("the generators do not do much and their sounds are not very interesting").

All of this is `new Community OS behaviour`.

## 1. Goal

The Sample Editor PLUGINS page (F4 NEW INS) can make drums, a drum loop to slice, synth notes and stabs, plucked and struck instruments, and transition effects, each good enough to use in a track as it comes out. Today's generators give one sine kick, a few 8-bit voices and static loops.

## 2. Facts and limits (from the audit of 2026-12-11)

- `analog_kick_gen` and `chiptune_gen` are tracker-ce files kept verbatim (SHA pinned in `tests/ptfx_pack_test.py`): **not changed**. New sounds go into new plugins of our own (MIT, `(c) 2026 the track3r-os contributors`, `// SPDX-License-Identifier: MIT`).
- A generator gets `channels = 1`, at most 88,200 frames (2 s at 44.1 kHz) and at most 8,192 frames per call; a return of 0 ends the run; returning more than offered fails it. 2,000 ms per call on the unit.
- At most 12 parameters; label 7 characters, unit 5, a list has at most 16 items of at most 10 characters; values arrive as floats.
- Host table only: `sinf cosf tanf tanhf powf expf sqrtf logf log10f fminf fmaxf fabsf memcpy memset rand`. No `floor`, `fmod`, `atan2`. Code plus `.bss` at most 32 KiB; scratch at most 640 KiB (`PTFX_SCRATCH`); 12 KiB stack. `-fPIC` with no relocation: no table of pointers in `.data`; `const` number tables are fine.
- Parameter values are never saved with a project, so names, ranges and counts are free to choose.
- Adding a plugin means: its folder, `modules/ptfx/CMakeLists.txt` (`O3_PTFX_STEMS`), `tools/release/starter_manifest.json` (`ptfx`), `PTFX_OWN` in `tools/release/make_starter.py`, the count in `tools/release/README.md` and `docs/manual/getting_started.md`, the section in `docs/manual/sample_edit.md`, QA rows in `docs/qa/catalogue/sample_edit.md` (block `QA-SED-060..079`).

## 3. Rules for every plugin of this pack

1. **Level.** The result peaks between -3 and -0.3 dBFS for every Type at every parameter extreme (render to scratch, measure, scale; or stage the gain so it holds). No run of more than 4 full-scale samples. DC under 1 % of the peak.
2. **Ends clean.** A one-shot ends at silence: a 5 ms fade at the cut when the 2 s limit is reached; no trailing run of zeros longer than 10 ms. A loop is seamless (see each plugin).
3. **Deterministic.** Own xorshift from `Seed`, never `rand()`. Two runs with the same values are identical.
4. **Bounded work per call.** No call does more than about 30 M simple float operations (about 0.5 s on the unit, a quarter of the limit). A plugin that must see the whole sound first renders it into scratch across the first calls only if every call still returns frames; otherwise it renders all of it in the first `process_block` and says in a comment why the bound holds.
5. **Quality over speed.** It runs offline: use PolyBLEP or 2x oversampling on bright oscillators, tanh saturation, zero-delay filters, a small reverb where it helps. Float only.
6. **Every Type is a different instrument,** not the same formula with other constants; every parameter is audible on every Type (say in the manual what it does when the meaning changes by Type).
7. The code keeps the style of `pad_forge.c` (header comments `// PTFX_NAME|AUTHOR|FLAGS|SCRATCH`, statics for state, `PLUGIN_PARAMS[]`).

## 4. The render tool and the sound test (slice G0)

- `tools/ptfx_render.py <stem> [Label=value ...] [-o out.wav]`: compiles the plugin's source natively against libm with the harness `tests/ptfx_pack_test.py` already uses (move the harness into a shared helper; do not copy it), runs it as the host would (all 12 `set_param`, blocks of 8,192, stop at 0 or 88,200) and writes a 16-bit mono WAV. `--demo <dir>` writes one WAV per list item of the first list parameter for every own generator, plus a few named parameter sets kept in the tool (`build-ptfx-demo/` by default, untracked).
- New ctest `ptfx_sound` (`tests/ptfx_sound_test.py`, numpy is available): for every generator of this pack, for every Type at the defaults and at 8 seeded random parameter sets: rules 1-3 of section 3, length within the limit, and the per-plugin checks of section 5. Skips as `ptfx_pack` does when there is no native compiler.

## 5. The plugins

Parameter tables give label, range, default. `%` parameters are 0..100.

### 5.1 Drum Forge (`drum_forge`, slice G1)

One drum hit. 16 Types: `Kick`, `Kick Hard`, `Snare`, `Snare Rim`, `Clap`, `Rimshot`, `Hat Close`, `Hat Open`, `Cymbal`, `Ride`, `Tom`, `Conga`, `Cowbell`, `Clave`, `Shaker`, `Zap`.

| Label | Range, default | Meaning |
|---|---|---|
| Type | list, Kick | |
| Tune | -24..24 st, 0 | base pitch of the tone part, and of the metal oscillators |
| Decay | %, 50 | scales the type's own decay from x0.25 to x4 (exponential) |
| Tone | %, 50 | brightness: the output low-pass, or the band of the noise or metal part |
| Punch | %, 50 | depth of the pitch envelope (kick, toms: up to 3 octaves), else the transient level |
| Bend | %, 30 | time of the pitch envelope (3..120 ms) |
| Snap | %, 50 | click or noise: kick click, snare wires, clap spread, hat noise |
| Body | %, 50 | tone against noise, or the sub level |
| Color | %, 0 | per type: kick harmonics, hat metal ratios from "808" squares towards ring-modulated inharmonic, clap burst count and spacing, snare shell interval |
| Drive | %, 20 | tanh saturation, level compensated |
| Room | %, 0 | a short room (4 combs and 2 all-passes, or a small FDN), 0.2-0.6 s tail |
| Seed | 0..999, 1 | noise and jitter |

Recipes (starting points; the engineer tunes by the metrics and the WAVs):
- **Kick:** a sine whose frequency is `f0 * (1 + A*exp(-t/tp) + B*exp(-t/0.0015))`, `f0` 50 Hz at Tune 0, A from Punch, `tp` from Bend; amplitude holds 5 ms then decays exponentially (60..900 ms); Color mixes in `tanh(k*sin)` (odd harmonics) and a second harmonic; click = 2 ms band-passed noise plus one cycle of a 1-3 kHz sine (Snap); Body adds a clean sub sine one octave below with a slower decay. **Kick Hard:** a tanh-shaped triangle, shorter pitch envelope, a louder click, more drive at the same setting.
- **Snare:** two shell modes (about 180 and 330 Hz, the interval moved by Color) with a 10 ms pitch drop, plus white noise through a band-pass (2-8 kHz by Tone) with its own envelope and a 3 ms burst at the start (Snap); Body sets tone against noise. **Snare Rim:** adds the rimshot's two resonators and a shorter, brighter noise.
- **Clap:** noise through a band-pass (0.7-2.5 kHz by Tone, Q about 2); the envelope is 3 to 5 bursts 8-14 ms apart (Color sets count and spacing, Seed jitters them) and then an exponential tail.
- **Rimshot, Clave:** a 1-2 ms impulse into two or three high-Q resonators (rim about 480 Hz and 1.7 kHz, clave about 2.5 kHz), 10-60 ms.
- **Hat Close, Hat Open, Cymbal, Ride:** six PolyBLEP squares at 205.3, 304.4, 369.6, 522.7, 540 and 800 Hz times Tune, through two band-passes (about 3.4 and 7.1 kHz) and a high-pass (5-10 kHz by Tone); Color crossfades to ring-modulated pairs with inharmonic ratios; Snap adds high-passed noise. Decay: closed 20-80 ms, open 150-900 ms; the cymbal splits into a low band that dies fast and a high band that rings up to 2 s; the ride adds a bell partial pair and a stick click.
- **Tom, Conga:** a sine with a pitch drop (Punch, Bend) at 100 Hz (tom) or 260 Hz (conga) times Tune; the tom adds low-passed noise breath, the conga a second mode at about 1.6x and a slap.
- **Cowbell:** two squares at 540 and 800 Hz through a band-pass near 2.6 kHz, a fast first decay then a slower one.
- **Shaker:** band-passed noise (5-9 kHz) with a 20 ms swell and a decay; Color makes it grainy (random impulses of beads).
- **Zap:** an exponential sine sweep from up to 8 kHz down to 40 Hz (Punch depth, Bend time), Color adds FM.

Test: the spectral centroid orders Kick < Tom < Snare < Hat Close at the defaults; Decay 100 is at least 3x longer than Decay 0 (time to -40 dB); Tune +12 doubles the kick's fundamental (within 3 %); every Type differs from every other (normalised cross-correlation under 0.9).

### 5.2 Break Forge (`break_forge`, slice G2)

One bar of drums to slice with the Beat Slice or Slice play mode. It uses the voices of Drum Forge (a shared header both plugins include; keep each plugin under the code limit).

| Label | Range, default | Meaning |
|---|---|---|
| Style | list: `Breakbeat`, `Jungle`, `DnB`, `Halftime`, `HipHop`, `Boom Bap`, `House`, `Techno`, `Electro`, `Garage`, `Funk`, `Trap`, `Dub`, `Latin`, `Shuffle`, `Random` | the 16-step pattern of kick, snare, closed hat, open hat and one percussion voice, with accents |
| BPM | 60..240, 140 | |
| Length | list: `1 Bar`, `2 Beats`, `1 Beat` | 1 Bar falls back to 2 Beats under 120 BPM and to 1 Beat under 60 (2 s limit) |
| Kit | list: `Analog`, `Hard`, `Acoustic`, `LoFi`, `Metal`, `Tiny` | the voices' settings |
| Swing | %, 0 | delays the off 16ths, up to a triplet feel |
| Ghosts | %, 30 | density of quiet extra snare and hat notes (seeded) |
| Vari | 0..999, 1 | seed: ghost places, small pattern changes, velocity |
| Tune | -12..12 st, 0 | all voices |
| Tone | %, 50 | bus brightness |
| Drive | %, 20 | bus saturation |
| Glue | %, 30 | bus compressor (fast attack, release about an 8th): pumps at high values |
| Room | %, 10 | one room for the whole kit |

Rules: the length is exactly `round(beats * 60 / BPM * 44100)` frames; step `i` of 16 starts at `i * length / 16` before swing, so sixteen equal slices land on the grid; tails wrap (what rings past the end is added to the start, the room and the compressor state included: render two passes, or render 2 bars and fold), so the loop is seamless. The patterns are our own, written as step tables; `Random` builds one from the seed with a kick on step 1 and a snare on a backbeat.

Test: the length formula; the join (last frame to first) is no larger a step than the largest step inside the loop times 1.5; onset energy on steps 1 and the backbeat for every Style; Swing 100 moves the off-16th onsets later by 25-34 % of a 16th; two different Vari values differ.

### 5.3 Synth Forge (`synth_forge`, slice G3)

One synth note or chord through a filter with its own envelope: basses, leads, stabs, plucks.

| Label | Range, default | Meaning |
|---|---|---|
| Model | list: `Saw`, `Square`, `PWM`, `SuperSaw`, `Reese`, `Hoover`, `Sync Lead`, `FM Bass`, `Organ`, `Fifth`, `Sub Bass`, `Noise Tone` | the oscillator section |
| Note | list C..B, C | |
| Octave | 0..6, 2 | |
| Chord | list: `Single`, `Octave`, `Fifth`, `Major`, `Minor`, `Maj7`, `Min7`, `Sus4`, `Min9`, `Dim`, `Stack5` | up to 4 notes |
| Cutoff | %, 40 | 30 Hz..18 kHz, exponential |
| Reso | %, 30 | up to just under self-oscillation |
| EnvAmt | -100..100 %, 60 | filter envelope depth, up to 7 octaves |
| FltDcy | %, 35 | filter envelope decay, 10 ms..2 s |
| Amp | list: `Pluck`, `Stab`, `Bass`, `Hold`, `Swell`, `Gate` | the amplitude shape; Hold and Gate keep a steady part to loop |
| Detune | %, 30 | unison width (SuperSaw 7 voices; others 2-3), Reese beat rate, PWM rate |
| Drive | %, 20 | into the filter (tanh), level compensated |
| Length | list: `0.25 s`, `0.5 s`, `1 s`, `2 s`; 1 s | |

DSP: oscillators at 2x the sample rate with PolyBLEP, then a half-band decimator; a 4-pole zero-delay ladder with tanh (or the TPT ladder with one nonlinearity); the filter envelope is exponential. SuperSaw: seven saws with the classic uneven detune spread and free random phases (seeded from the parameters). Reese: two saws a few cents apart, low-passed. Hoover: three PWM-modulated saws in octaves with a pitch fall-in of about a tone over 80 ms and a chorus. Sync Lead: a hard-synced slave swept by the filter envelope. FM Bass: two operators with a decaying index. Organ: drawbar sines with key click. Noise Tone: noise through the resonant filter tracking the note.

Test: the fundamental matches the note within 1 % for Saw at every octave; aliasing: for Saw at octave 5, energy at non-harmonic bins under -50 dB of the fundamental; Cutoff 0 against 100 moves the centroid by at least 3x; Amp Pluck has decayed by 40 dB before the end, Hold has not.

### 5.4 Pluck Forge (`pluck_forge`, slice G4)

Plucked strings, mallets, bells and an electric piano.

| Label | Range, default | Meaning |
|---|---|---|
| Model | list: `Nylon`, `Steel`, `Harp`, `Koto`, `Bass`, `Clav`, `Kalimba`, `Marimba`, `Vibes`, `Glock`, `Bell`, `Tubular`, `E-Piano`, `Steel Drum` | |
| Note | list C..B, C | |
| Octave | 0..6, 3 | |
| Chord | list: `Single`, `Octave`, `Fifth`, `Major`, `Minor`, `Maj7`, `Min7`, `Sus4` | |
| Strum | %, 0 | time between the chord's notes, 0..60 ms |
| Decay | %, 50 | |
| Bright | %, 50 | string damping, or the upper partials' level |
| Hard | %, 50 | pick or mallet hardness (excitation low-pass) |
| Pos | %, 20 | pick or strike position (comb on the excitation, or which modes are driven) |
| Body | %, 30 | a resonant body (3-4 fixed resonances per model) |
| Detune | %, 10 | a second string or partial set a few cents off (12-string, chorus beat) |
| Length | list: `0.5 s`, `1 s`, `2 s`; 2 s | |

DSP: strings are Karplus-Strong with fractional delay (all-pass or Lagrange interpolation, tuned within 3 cents), a one-pole loss filter (Bright, Decay), an all-pass chain for stiffness (Steel, Koto, Clav), and a pick-position comb. Mallets and bells are modal: 4 to 8 partials with the model's ratios (marimba 1 : 3.9 : 9.2, vibes 1 : 4 : 10 with a slow tremolo, glock and bell inharmonic sets, tubular 2 : 3 : 4.16 : 5.43 : 6.79 : 8.21 over a missing fundamental), each with its own decay, driven by a short noise or half-sine mallet. E-Piano: an FM tine (carrier 1, a modulator at 14 that dies in 30 ms, plus a 1:1 pair with a decaying index).

Test: tuning within 5 cents for Nylon over octaves 1-5; Decay and Bright move the -40 dB time and the centroid the right way; Strum 100 delays the last chord note onset by 40-200 ms in total.

### 5.5 FX Forge (`fx_forge`, slice G5)

Transitions and one-shot effects.

| Label | Range, default | Meaning |
|---|---|---|
| Type | list: `Riser`, `Downer`, `Noise Up`, `Noise Down`, `Impact`, `Sub Drop`, `Rev Crash`, `Laser`, `Siren`, `Alarm`, `Computer`, `Glitch`, `Wind`, `Vinyl`, `Tape Stop`, `Bubbles` | |
| Length | list: `0.25 s`, `0.5 s`, `1 s`, `2 s`; 2 s | |
| Pitch | -24..24 st, 0 | centre |
| Range | %, 60 | sweep range, up to 6 octaves |
| Curve | list: `Linear`, `Exp`, `Log`, `S` | the sweep's shape in time |
| Tone | %, 50 | |
| Reso | %, 40 | |
| Rate | %, 40 | tremolo, stutter, step or grain rate, rising with the sweep for the risers |
| Depth | %, 50 | amount of that modulation |
| Drive | %, 20 | |
| Room | %, 30 | |
| Seed | 0..999, 1 | |

Riser and Downer: a detuned saw stack plus noise, pitch and filter rising (falling) together, tremolo speeding up; the riser ends at full level with no fade (it is cut by the next bar), the downer fades. Impact: a sub boom with a pitch drop, a noise crash and the room. Rev Crash: the Drum Forge cymbal recipe rendered and reversed. Computer: sample-and-hold sine bleeps. Glitch: seeded bursts of bit-reduced tones, stutters and silences. Vinyl: crackle and hum, seamless loop. Wind: noise through a slowly wandering resonant band-pass, seamless loop. Tape Stop: a chord falling to 0 Hz.

Test: rules of section 3 (the Riser is exempt from "ends at silence"); the Riser's centroid in the last quarter is at least 2x that of the first; every Type differs from every other.

### 5.6 Pad Forge 2 (`pad_forge`, slice G6)

Two parameters added at the end (10 to 12), defaults 0 giving today's output sample for sample:
- `Motion` %, 0: partial levels move over the loop, each with a whole number of cycles per loop (1..3, seeded phase), and the brightness swells once per loop; the loop stays seamless.
- `Air` %, 0: a breath layer, noise shaped by the type's spectrum, built as random-phase sines on the loop's own frequency grid so it loops.

Test: Motion 0 and Air 0 give the output of the commit before (hash of the native render); with Motion 100 the centroid varies over the loop by at least 20 %; the loop join stays continuous.

## 6. Done when

- `ptfx_pack`, `ptfx_sound`, `starter` and the manual checks pass (`tools/remote_ci.sh` filtered while iterating); every new `.ptfx` builds under 32 KiB with the Arm toolchain and `tools/ptfx_inspect.py` reads it.
- The four count places and `docs/manual/sample_edit.md` are updated; QA rows written.
- One reviewer per engineer batch: APPROVE or folded.
- Unit (owed after merge, not a merge gate: offline plugins under the fault gate): each new plugin runs from F4 NEW INS at the defaults and at a heavy setting without `PLUGIN TIMEOUT`; the maintainer's ear.

## 7. Out of scope

Stereo generators (the host gives `channels = 1`), results longer than 2 s (`kPtfxGeneratorFrames`), saving parameter values, changes to the two tracker-ce generators, the pattern apps (rhythmgen and the others).

## 8. State for implementer

Slices and commits, one per ID: G0+G1 `[OS-GENPACK2-G1]`, G2 `[OS-GENPACK2-G2]`, G3, G4, G5, G6, on branch `feat/OS-GENPACK2`.
