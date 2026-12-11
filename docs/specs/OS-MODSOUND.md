# OS-MODSOUND — Better sounds from the instrument and effect modules

Status: specified 2026-12-11 · **Level B** (preset data; one new instrument module on the published ABI, unchanged) · asked by the maintainer 2026-12-11 ("the .tmod modules do not do much and their sounds are not very interesting").

All of this is `new Community OS behaviour`. No ABI change, no project format change, no flash (modules and presets live on the card).

## 1. Facts (audit of 2026-12-11)

- The four synths ship 5 or 6 factory presets each (`modules/<m>/presets.json`, built into `.o3mp` packs by `tools/release/make_starter.py`, checked by `tests/modpreset_packs_test.py`), and most of them sit near the defaults. A pack may hold 32.
- Five effects have no factory preset (biquad, crush, drive, envfilter, fold); their presets are ABI 1.12 descriptor presets in `module.json`.
- The engines cannot grow much: FM uses 32 of 32 parameters, SID 31, Chip 30; Chip and TB-303 output is pinned by golden hashes (`o3m_chip_golden_test`, `kTb303AudioGolden`, `kChipGolden`) and must not move; TB-303 already costs 14.8 % a voice. A project stores module parameters by index, so no parameter of a published module is reordered, removed or given a new range or default.
- A new module name is free of all of that.

## 2. Slices

### T1 — Factory presets for the four synths `[OS-MODSOUND-T1]`

Chip, FM, SID to 24 presets each, TB-303 to 16 (it has 14 parameters). The existing presets keep their names and values. No engine, parameter, default or `module.json` change for the instruments.

Each pack covers, by name prefix: `BS ` basses, `LD ` leads, `KY ` keys and plucks, `PD ` sustained sounds, `PC ` percussion and drums, `FX ` effects and noises. Names at most 12 characters (check the limit `tests/modpreset_packs_test.py` enforces).

Rules:
- Every preset sets every parameter that matters for it (not three values over the defaults) and no two presets of a pack are near copies: a new host check renders each preset (the module's host build, one note C-3 held 0.5 s and released, plus C-5) and asserts: not silent, peak between -24 and 0 dBFS (no clipping: `|x| <= 1.0`), and the pairwise spectra of a pack differ (normalised spectral distance above a threshold the engineer sets from the existing presets).
- Use the whole engine: FM across the algorithms (10 of 16 used: 1-8, 12, 14), ratios (also non-integer for bells and metal), feedback and per-operator envelopes (electric piano, bell, brass, organ, slap bass, marimba, metallic hits, kick, tom, cowbell); SID with PWM, ring and sync, combined waves, the filter modes and the arpeggio (classic leads, a filter-swept bass, sync lead, ring bell, drums by noise and sweep, arpeggio chords); Chip across its 12 waves, arp, sweep, crush and decimate (NES leads, duty-cycle bass, arpeggio chords, noise hats and snares, zaps, the tracker-ce waves); TB-303 over cutoff, resonance, envelope, decay, accent and waveform (squelch, rubber, hollow square, deep sub, screaming, soft, long decay).
- Chip drum and percussion presets may reuse what the engine already has; do not add waves.

### T2 — Factory presets for the effects `[OS-MODSOUND-T2]`

biquad, crush, drive, envfilter and fold get 4 to 6 descriptor presets each in `module.json`; chorus, phaser (if it has none), comp, autopan, pingpong and wide are topped up to 6 where useful. The module version of each changed effect is raised by one minor. No DSP change; the committed `*_gen.h` files are regenerated (`o3m_gen_check_<m>` must pass). A test asserts every preset value is inside its parameter's range.

### T3 — A new instrument module: VA `[OS-MODSOUND-T3]`

File stem `va`, name `VA SYNTH`: the two-oscillator subtractive synth the set lacks (the other four are a chip voice, FM, a SID voice and a 303). One voice per instance like the others. MIT like the SDK examples, written from scratch (PolyBLEP and the TPT state-variable filter are textbook methods; no code is taken from anywhere).

Signal path: osc 1 (saw, pulse, triangle) + osc 2 (saw, pulse, triangle; tune and fine; optional hard sync to osc 1) + a sub square one octave under osc 1 + white noise, mixed; a soft drive; a zero-delay state-variable filter (LP 12, LP 24 as two cascaded stages only if the budget allows it, BP, HP); the amplifier. Two ADSR envelopes (amplifier, filter), one LFO (triangle, saw, square, sample-and-hold) to pitch, cutoff and pulse width, glide, velocity to level and to cutoff, key tracking.

Parameters (30 of 32, four pages of 8; names at most 15 characters; the engineer may rename to fit the labels):

| Page | Parameters |
|---|---|
| OSC | Osc1 Wave, Osc2 Wave, Osc2 Tune (-24..24 st), Osc2 Fine (-50..50 ct), Osc Mix, Sub Level, Noise Level, Pulse Width |
| FILTER | Mode, Cutoff, Resonance, Env Amount (-100..100), Key Track, Drive, Vel to Cutoff, Sync (off/on) |
| ENV | Attack, Decay, Sustain, Release, F Attack, F Decay, F Sustain, F Release |
| MOD | LFO Rate, LFO Shape, LFO Pitch, LFO Cutoff, LFO PW, Glide |

MOD-flagged (modulation targets): Cutoff, Resonance, Osc Mix, Pulse Width; their `set_param` does not run `derive()`.

Budget and rules (`tmod-perf`, `sd-module`, `rt-optimize` skills; `modules/templates/instrument` as the start):
- **CPU: at most 5 points a voice on the unit** (the rule for a new instrument). Envelopes, LFO, glide and coefficient maths at control rate (once per block, linear ramps inside the block for cutoff and level); no `tanh`, division or libm call in the sample loop; PolyBLEP only near the discontinuities; hot part about 2.5 KB.
- Output 1.0 = full scale; the sum of the mixer is scaled so a default patch peaks near -6 dBFS; no denormals (a tiny DC offset or flush in the filter state).
- Host test `o3m_va_test`: tuning within 2 cents over C-1..C-7; alias components of a saw at C-6 under -40 dB of the fundamental; the filter modes pass and stop the right bands; envelope times within 10 %; every parameter clamps; a released voice reaches exact silence and reports idle; same input gives the same output; state size as declared.
- The QEMU suite (`tests/module_builtin_run_test.cpp`) gets the module with a golden hash and an instruction count, as Chip and TB-303 have, if the builtin table for host and QEMU tests takes a fifth module without touching the unit image; the unit image must not grow by a byte (check the mk66 size before and after).
- 16 factory presets in `modules/va/presets.json` (basses, leads, a sync lead, PWM strings, a brass stab, plucks, a noise sweep, a kick and a hat), under the T1 rules.
- Packaging: `modules/CMakeLists.txt`, `tools/release/starter_manifest.json` (instruments), the counts and lists in `tools/release/README.md` and the manual (`docs/manual/`), `THIRD_PARTY.md` only if something is taken (nothing is). QA rows `QA-MOD-270..289`. A README like `modules/sid/README.md` with the parameter table and the measured or estimated cost marked as such.
- **Unit gate:** the branch stops before the merge until the cost of one voice (defaults, and the worst patch: sync on, LP 24, all LFO depths up) is measured on the unit with `diag cpu`; over 5 points goes back to the engineer.

## 3. Done when

- T1, T2: `modpreset_packs`, the new render check, `o3m_gen_check_*`, `starter` pass; the Chip and TB-303 goldens are untouched (their tests pass unchanged); reviewer APPROVE.
- T3: host tests, `tools/ci.sh qemu` and the mk66 build green on the remote; reviewer APPROVE; the unit figure recorded in the README and `docs/architecture/cpu-budget.md`.

## 4. Out of scope

Engine changes to Chip, FM, SID and TB-303; polyphony inside a module; new effects; the F5 PRESET list's own behaviour.

## 5. State for implementer

Branch `feat/OS-MODSOUND`, one commit per slice ID.
