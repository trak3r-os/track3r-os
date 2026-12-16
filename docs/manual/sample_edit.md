<!-- manual-sync: 571f81a -->
# Sample edit
<!-- sync: src=app/src/bindings.cpp,app/src/sample_edit_actions.cpp,app/src/save_actions.cpp,app/src/screens/sample_edit_screen.cpp,app/include/o3os/app/screens/sample_edit_screen.h qa=QA-SED-001,QA-SED-002,QA-SED-003,QA-SED-004,QA-SED-019,QA-SED-020,QA-SED-021 -->

Status: draft

Sample edit changes the sample itself: crop, normalize, reverse, the fades and the volume. Each process is one undo step. It differs from the original firmware's editor in three small ways. **NORM** always takes the loudest point to full scale, and has no level setting. **AMP** sets the volume as a percentage, from 10 to 800. A pad picks the instrument (so does `Shift` + `F5`, the next one, and holding `Instrument` opens the list of sample instruments), and `F7` (**PREVIEW**) plays it. New in track3r-os, on the Shift row: the Amiga conversion with its 8-bit option (`Shift` + `F1`, `F2` and `F3`), DC removal (`Shift` + `F4`), **NEXT INS** (`Shift` + `F5`) and **SAVE WAV** (`Shift` + `F6`), and a second page, **FX**, with a **FILTER** and a **COMPRESSOR** (press `Sample Edit` again). <!-- map 6.3: Normalizer, Amplifier, Preview with the pads: different; DC, Amiga, 8-bit, SAVE WAV: new -->

There is no preview before an edit is applied: an edit applies at once. Each edit is one undo step, and three steps are kept. To compare, apply the edit, hold `F7` (**PREVIEW**) to listen, and take the edit back with `F8` (**UNDO**). <!-- E-EDIT-04 (audit row 16): whether the original firmware previews an edit before applying it is an open research question; this way of comparing is new Community OS behaviour -->

## What it is for

Use Sample edit to change a loaded sample: crop, normalize, reverse, fade, change its volume, remove its DC offset, filter it, compress it or convert it to an Amiga rate. Open it with the `Sample Edit` button. A process acts on the selection, or on all of the sample when nothing is selected. `F8` takes it back, up to three steps. <!-- TODO: ask: the printed label of the Sample Edit button (code: no answer) -->

## The screen at a glance

![Sample edit: a sample on screen and the key row from CROP to UNDO.](img/sample_edit_typical.png)

| Area | What it shows |
|---|---|
| Header | The three pages **SELECTION**, **FX** and **PLUGINS**, the one in view underlined; at the right **SAMPLE EDIT next page** and **SHIFT+F7/F8 instrument**. |
| Main area | The lane with the **A** / **B** markers, the waveform and the ruler; on the SELECTION page the thumbnail and the cells **A START**, **B END**, **SELECTION**, **AMPLIFY**, then the state row (**ZOOM**, **UNDO**, **REDO**, **FREE**; while an effect runs, the operation and **F8 CANCEL**; with `Shift`, the AMIGA conversion keys). On FX and PLUGINS a shorter lane, the summary row (**START**, **END**, **SELECTION**, **UNDO**) and the two areas: FILTER / COMPRESSOR rows, or the plugin list and its parameters. |
| Memory note | The free sample memory is shown in the state row (for example **1789 KB**, rounded down: the same sample memory as the Sample load card and Config show; new in the Community OS). An effect needs a work buffer as big as the sample. When no buffer set aside earlier is free and big enough, the effect sets a new one aside (at most four), and the figure drops by that much, also when you cancel the effect; a cancelled effect's buffer is used again by the next effect. The buffers are given back when a project loads, on New project with **ALL** and at power-on; New project with **KEEP INSTRUMENTS** keeps them. <!-- QA-SED-018 --> |
| Info line | The selection in frames, or "no selection". |
| Strip | Messages, for example **EDIT DC REMOVE** or **NOTHING TO NORMALISE**. |
| Key row and Shift row | See "Keys on this screen". |

## More tasks

### Select a part
<!-- sync: src=app/src/sample_edit_actions.cpp -->

Start on Sample edit. With no selection, a process acts on all of the sample.

1. Turn the encoder. A selection appears and the encoder moves its start edge.
2. Press `Right` for the end edge, `Left` for the start, and turn the encoder. `Shift` + the encoder moves 16 times as far. `Up` and `Down` zoom.

You should see the selection in frames on the info line. `Delete` clears it.

### Normalize and take it back
<!-- sync: src=app/src/sample_edit_actions.cpp qa=QA-SED-002,QA-SED-004 -->

1. Press `F2` (**NORM**). The loudest point of the range goes to full scale. <!-- QA-SED-002 -->
2. Press `F8` (**UNDO**) to get the sample back exactly. `Shift` + `F5` (**REDO**) does it again. <!-- QA-SED-004 -->

If the sample is already at full scale or silent, the strip says **NOTHING TO NORMALISE**.

### Crop, reverse, fade or change the volume
<!-- sync: src=app/src/sample_edit_actions.cpp qa=QA-SED-005,QA-SED-006,QA-SED-007,QA-SED-008,QA-SED-009,QA-SED-010,QA-SED-011,QA-SED-015 -->

1. Select the part. Press `F1` (**CROP**) to keep it. <!-- QA-SED-005 --> Press `F3` (**REVERSE**), `F4` (**FADE IN**) or `F5` (**FADE OUT**). <!-- QA-SED-006, QA-SED-007, QA-SED-008 --> The strip says, for example, **EDIT REVERSE DONE**.
2. Press `F6` (**AMP**) to multiply the range by the **AMP** percentage, which starts at 200 %. Loud peaks are clipped, not wrapped. <!-- QA-SED-009 -->
3. `Shift` + `Up` or `Down` sets **AMP**, from 10 to 800 in steps of 10. It only sets the factor for the next `F6`: the sample is not touched. <!-- QA-SED-011 -->
4. Hold `F7` (**PREVIEW**) to hear it. `Shift` + `Play` plays from the edge (this key has no label). <!-- QA-SED-010, QA-SED-015 -->

**CROP** needs a selection that is smaller than the sample, or it refuses and makes no step. A crop moves the instrument's points and slices to the new length.

### Remove the DC offset
<!-- sync: src=app/src/sample_edit_actions.cpp qa=QA-SED-003 -->

A DC offset means the sample sits above or below its centre line. Press `Shift` + `F4` (**DC REM**). <!-- QA-SED-003 --> The strip says **EDIT DC REMOVE** and **DONE**. A centred range says **NO DC OFFSET TO REMOVE**, and a full-scale one **NO ROOM: SAMPLE AT FULL SCALE** or **DC PARTLY REMOVED: FULL SCALE LIMIT**.

### Filter or compress
<!-- sync: src=app/src/sample_edit_actions.cpp,app/src/screens/sample_edit_screen.cpp qa=QA-SED-019,QA-SED-020,QA-SED-021,QA-SED-022,QA-SED-023 -->

New in track3r-os (the original firmware's editor has neither). Both act on the selection, or on all of the sample when nothing is selected, run as a job with a progress bar in the strip, and are one undo step each. A result that is too loud is clipped at the top, like **AMP**.

1. Make the selection on the edit page, then press `Sample Edit` again. This is the **FX** page. <!-- QA-SED-019 -->
2. Press `Up` or `Down` to pick a row and turn the encoder to change its value. `Shift` + the encoder changes it in bigger steps.
3. For the **FILTER**, set **TYPE** (low pass, high pass or band pass), **CUTOFF** in Hz and **RESONANCE** (the Q: 0.5 to 15). Press `F1` (**FILTER**). A low pass takes away what is above the cutoff, a high pass what is below. <!-- QA-SED-020 -->
4. For the **COMPRESSOR**, set **THRESHOLD** (dB), **RATIO**, **ATTACK** and **RELEASE** in ms, **MAKEUP** (**AUTO**, or 0 to 24 dB) and **DETECTOR** (**PEAK** or **RMS**). Press `F2` (**COMPRESS**). Above the threshold the level comes down by the ratio. **AUTO** makeup brings a full-scale peak back to full scale. <!-- QA-SED-021 -->
5. Press `F8` (**UNDO**) to take it back. Press `Sample Edit` again to reach the **PLUGINS** page (new in the Community OS; it lists the plugins in the card's `Effects` folder and their parameters; see **Run a plugin** below), and once more to return to the edit page. <!-- QA-SED-030 -->

A long process, such as the compressor on a sample of tens of seconds, can be stopped: while the strip shows its progress the key row reads **CANCEL** on `F8`. Press it and the strip says **EDIT COMPRESSOR CANCELLED**. The sample stays exactly as it was and nothing is added to the undo steps. When the process has ended, `F8` is **UNDO** again. <!-- QA-SED-023 -->

The filter starts from silence at the first frame of the selection, so a selection that starts in the middle of a loud sound may click at its start. The exception is a looping instrument whose processed range starts at its loop start (in practice a loop that starts at the first frame, with the whole sample or a selection from 0): the filter and the compressor first run over the end of the loop, so the loop wraps without a click. Edge handles do not snap to the loop markers. If the loop starts in the middle of the sample (a sustain loop) and you process the whole sample, a click can remain at the wrap; process from the loop start instead. <!-- QA-SED-022 --> A long sample takes a while, the compressor longer than the filter Listen to the result before you keep it. The values you set stay until you switch the unit off.

### Run a plugin
<!-- sync: src=app/src/sample_edit_actions.cpp,app/src/ptfx_page.cpp,app/src/app.cpp qa=QA-SED-033,QA-SED-034,QA-SED-035,QA-SED-036,QA-SED-037,QA-SED-038,QA-SED-039,QA-SED-040,QA-SED-041,QA-SED-042,QA-SED-043,QA-SED-044,QA-SED-045,QA-SED-046,QA-SED-047,QA-SED-048,QA-SED-055,QA-SED-056 -->

New in track3r-os. A plugin is a small `.ptfx` file in the `Effects` folder at the root of the card. On the **PLUGINS** page (press `Sample Edit` twice) it works on the sample like the other processes.

1. Copy the `.ptfx` files into `/Effects` on the card. Press `F2` (**RESCAN**) if the page was open when you did. <!-- QA-SED-040 -->
2. Pick the plugin in the list on the left and its values on the right: `Up` and `Down` pick a row, the encoder changes it (`Shift` for bigger steps), `Delete` or `F3` (**DEFAULTS**) brings the plugin's own values back. <!-- QA-SED-042 -->
3. Make a selection on the edit page first if you want the plugin to act on a part only. Press `F1` (**APPLY**). The strip shows **PLUGIN** and the plugin's name with a percentage, then **DONE**. Without a selection it acts on all of the sample. <!-- QA-SED-033 --><!-- QA-SED-034 -->
4. Press `F8` (**UNDO**) to take it back. While the strip shows the progress `F8` reads **CANCEL**: press it and the plugin stops and the sample stays as it was. <!-- QA-SED-039 -->
5. A plugin marked **GEN** makes a sound from nothing. Press `F4` (**NEW INS**) instead of `F1` and it fills the first empty instrument with the result, named `Gen` and a number, and then shows that instrument. The instrument you had open is not touched. The strip says why it did not run: **NEW INS NEEDS A GENERATOR** for an effect, **NO FREE INSTRUMENT** when all 64 are in use. If you cancel with `F8`, nothing is made. <!-- QA-SED-046 --><!-- QA-SED-047 --><!-- QA-SED-048 -->

The plugin is one undo step, like the other processes. The strip says why a plugin does not run:

- **NO SAMPLE**: an effect needs a sample; the slot is empty.
- **NOT FOR THIS TRACKER**: the file was made for another device.
- **PTFX VERSION NOT SUPPORTED**, **PLUGIN FILE DAMAGED**, **PLUGIN QUARANTINED**: the row is greyed and the strip names the reason. <!-- QA-SED-041 -->
- **THE EDIT COULD NOT BE KEPT**: there was no room to keep the result; the sample is as it was.
- **PLUGINS RUN ON THE TRACKER**: the simulator can only run its demo **Mono Tool** (its **AMOUNT** is a gain); every other plugin needs the unit.

A stereo sample stays stereo. A plugin made for both sides runs once on the left and the right together. <!-- QA-SED-043 --> One made for a single channel runs twice, on the left and then on the right, and both sides change the same way. <!-- QA-SED-044 --> **Stereo to Mono** makes the whole sample mono (the left side, whatever the selection), and `F8` brings the stereo one back. <!-- QA-SED-045 --> A generator replaces a stereo sample with a mono one, and `F8` brings it back too.

The plugin's values are kept for the last 8 plugins while the unit stays on; they are not saved with the project.

Three kinds of plugin act differently from an effect:

- **A generator** (tag **GEN**) makes a sound from nothing: up to two seconds, mono. It ignores the selection and replaces the whole sample, as one undo step: `F8` brings the old sample back. On an empty slot it needs no sample: the result goes in like a loaded sample and the instrument is named **Gen NN**, with NN the slot number as the screens show it; the strip says **GENERATED** (then the waveform preview line), and there is nothing to undo. A generator does not run on a stereo sample (make it mono first). <!-- QA-SED-035 --><!-- QA-SED-036 -->
- **A wavetable plugin** (tag **WT**) also sets the instrument's play mode to **WAVETABLE** after the run. `F8` takes the sound back and the play mode with it (the play mode and the wavetable window go back to what they were); `Shift` + `F8` does both again. <!-- QA-SED-037 -->
- **A wavetable plugin also sets WT SIZE.** Its result is made for windows of 2048 frames, so after the run the instrument's WT SIZE is 2048, whatever size the instrument had before (a result shorter than 2048 frames gets the largest size it can hold). `F8` brings the old size back together with the old sound and the old play mode. <!-- QA-SED-055 QA-SED-056 -->
- **A plugin that adds silence** makes the sample longer. Your start, loop and end points keep pointing at the same sound. `F8` brings back the old length and points. <!-- QA-SED-038 -->

The strip also says **NO SAMPLE INSTRUMENT HERE** when you run a generator on an empty-looking slot that holds a MIDI or other non-sample instrument, and **NOTHING PRODUCED** when a generator made no sound.

Status: the effect path is verified in the simulator and on the host; generators, the wavetable mode and Add Silence are verified on the host only (the simulator has no stand-in for them); all of it is still to be checked on the unit.

### The track3r-os plugins
<!-- sync: src=modules/ptfx/wt_forge/wt_forge.c,modules/ptfx/wt_notes/wt_notes.c,modules/ptfx/grain_lock/grain_lock.c,modules/ptfx/pad_forge/pad_forge.c,modules/ptfx/drum_forge/drum_forge.c,modules/ptfx/break_forge/break_forge.c,modules/ptfx/synth_forge/synth_forge.c,modules/ptfx/pluck_forge/pluck_forge.c,modules/ptfx/fx_forge/fx_forge.c,modules/ptfx/forge_drums.h,modules/ptfx/wt_resynth/wt_resynth.c,modules/ptfx/pad_stretch/pad_stretch.c qa=QA-SED-049,QA-SED-050,QA-SED-051,QA-SED-052,QA-SED-053,QA-SED-054,QA-SED-060,QA-SED-061,QA-SED-062,QA-SED-063,QA-SED-064,QA-SED-065,QA-SED-066,QA-SED-067,QA-SED-068,QA-SED-069,QA-SED-070,QA-SED-071,QA-SED-072,QA-SED-073,QA-SED-074 -->

New in track3r-os. Eleven of the plugins in `Effects` are not in the official firmware's set: nine generators that make an instrument, a drum or a sound effect from nothing, and two effects that turn a sample you have into something else.

| Plugin | Kind | What it makes |
|---|---|---|
| **WT Forge** | GEN, WT | A wavetable whose timbre moves from the first window to the last, in nine ways (**Mode**) |
| **WT Notes** | GEN, WT | A wavetable whose windows are notes: the wavetable position plays an arpeggio, a scale or chords on one held key |
| **Grain Lock** | GEN | A bed for the **GRANULAR** play mode, built on the grain length, shape and loop you give it |
| **Pad Forge** | GEN | A pad that loops with no seam: strings, choirs, organ, brass or glass, as one note or a chord |
| **Drum Forge** | GEN | One drum hit: kick, snare, clap, hats, cymbals, toms, percussion or a laser zap |
| **Break Forge** | GEN | One bar of drums, in sixteen styles, to cut into 16 slices (or a half bar, or a beat) |
| **Synth Forge** | GEN | One synth note or chord through a resonant filter: SuperSaw stabs, Reese and Sub basses, Hoover, Sync leads, FM bass, organ |
| **Pluck Forge** | GEN | One plucked or struck note, or a strummed chord: nylon, steel, harp, koto, bass and clav strings, kalimba, marimba, vibes, glock, bells, E-piano, steel drum |
| **FX Forge** | GEN | A riser, a downer, an impact, a laser, a siren, wind, vinyl crackle and eight more transitions and one-shot effects, in sixteen Types |
| **WT Resynth** | effect, WT | Your sample as a wavetable of its own timbre, with the pitch taken out |
| **Pad Stretch** | effect | Your sample up to 16 times longer, smeared into a pad or a drone |

**Make a wavetable (WT Forge, WT Notes).** Pick the plugin and press `F4` (**NEW INS**). The new instrument is already in **WAVETABLE** mode with a window of 2,048. Move the wavetable position, by hand or with an LFO, to hear the table move. <!-- QA-SED-049 --> <!-- QA-SED-050 -->

**Make a granular bed (Grain Lock).** Set the plugin's grain length, shape and loop to the values you will use on the instrument's granular page, then `F4`. Set the instrument's play mode to **GRANULAR** with the same values: the grain then holds whole cycles of the sound and loops with no click. **Motion** makes the timbre change along the sample, so the granular position becomes a timbre control. <!-- QA-SED-051 -->

**Make a pad (Pad Forge).** Pick **Type**, **Note**, **Octave** and, if you want one, a **Chord**; press `F4`. On the Instrument screen loop the whole sample forward: the sample is exactly one loop, so it holds for as long as the note. Leave **Note** at C and the keys play the notes they name. **Detune** sets how wide the pad is (0 is almost still, 100 a wash), **Voices** how smooth, **Length** how long the loop is (up to 2 seconds). A pad has at most 1,024 sines: a chord of four notes with 16 voices is duller than one with 8. **Motion** (0 is a still pad) moves the pad over the loop: every sine swells and fades on its own slow cycle, and the whole pad grows brighter, then darker, once per loop, at the same loudness; the loop still has no seam. **Air** (0 is none) adds a soft breath of noise in the colour of the **Type**, up to 128 more sines: on Strings or SuperSaw it is bright, on Choir Oo dark, and on Organ, which has no partial above its sixteenth harmonic, there is almost none. With both at 0 the pad is exactly the one of the earlier versions. <!-- QA-SED-052 --><!-- QA-SED-075 -->

**Make a drum hit (Drum Forge).** Pick a **Type** and press `F4`. You get one hit of 0.02 to 2 seconds, mono, at a good level, that ends in silence; put it on a pad or a slice like any sample. There are sixteen drums: **Kick**, **Kick Hard** (shorter, harder, more drive), **Snare**, **Snare Rim**, **Clap**, **Rimshot**, **Hat Close**, **Hat Open**, **Cymbal**, **Ride**, **Tom**, **Conga**, **Cowbell**, **Clave**, **Shaker** and **Zap** (a laser sweep). The knobs work on every drum, but what they do depends on it: <!-- QA-SED-060 --> <!-- QA-SED-061 -->

- **Tune** moves the pitch in semitones (the pitched part of a kick, snare or tom; the metal of the hats and the cowbell).
- **Decay** makes the hit shorter or longer, from a quarter of its length to four times.
- **Tone** is how bright it is: the cut-off of the kick, tom and zap, the filter of the snare, clap and shaker, the high-pass of the hats.
- **Punch** is how far the pitch drops at the start of a kick, tom or zap, and how hard the first moment hits on a hat or a snare rim. **Bend** is how long that drop takes.
- **Snap** is the click of the kick, the snare wires, how spread out the clap is, the hiss in the hats. **Body** balances the tone against the noise (on the kick it is the sub underneath).
- **Color** adds harmonics to the kick, moves the second pitch of the snare, adds more bursts to the clap, and bends the hats and cymbals towards a more inharmonic, ring-modulated sound.
- **Drive** saturates; **Room** adds a small room (0.2 to 0.6 s) and makes the sample longer by its tail; **Seed** redraws the noise parts, so the same Seed always gives the same hit (on tonal drums such as the kick the change is small). <!-- QA-SED-062 -->

**Make a drum loop to slice (Break Forge).** Pick a **Style**, set the **BPM** and press `F4`. You get one loop of drums, mono, that repeats with no seam; put it on a pad, press `Shift` + `F1` (**MODE**), choose **BEAT SLICE** or **SLICE** and press `F2` (**EVEN**) with 16 slices: each slice is one sixteenth of the bar. The sixteen **Style** items are our own patterns: **Breakbeat**, **Jungle** (busy, syncopated snares), **DnB**, **Halftime**, **HipHop** and **Boom Bap** (lazy, the snare a little late), **House** (four on the floor, an open hat on the off-beat), **Techno**, **Electro**, **Garage**, **Funk**, **Trap** (hat rolls), **Dub** (one drop), **Latin** (a clave, congas), **Shuffle** (swung eighths) and **Random** (a new pattern from **Vari**). <!-- QA-SED-063 -->

- **BPM** (60 to 240) is always the tempo of the pattern, and **Length** says how much of it you get: **1 Bar** is all sixteen steps (four beats), **1st Half** is steps 1 to 8 and **2nd Half** steps 9 to 16 (two beats each, eight slices of a sixteenth), **1 Beat** is steps 1 to 4. The length is exactly the beats at that tempo, so the slices land on the grid, and each part repeats on its own with no seam. A sample can be at most 2 seconds, so under 120 BPM **1 Bar** is made as the **1st Half**: for a slow Style such as Boom Bap at 90 BPM make the **1st Half** and the **2nd Half** as two samples and play them one after the other (they come from the same bar, so the ghost notes and variations belong together). When even a half does not fit 2 seconds (for example 60 BPM at 48 kHz), a half is made as one beat: the **1st Half** as steps 1 to 4 and the **2nd Half** as steps 9 to 12. <!-- QA-SED-063 -->
- **Kit** picks the drums: **Analog**, **Hard** (harder, more drive), **Acoustic** (warm, short kick), **LoFi** (dark and dirty), **Metal** (tuned up, ringing) or **Tiny**. **Tune** moves all the drums. <!-- QA-SED-064 -->
- **Swing** pushes the off sixteenths later, up to a triplet feel at 100 (the **Shuffle** Style swings its eighths on top). **Ghosts** adds quiet extra snare and hat notes. **Vari** is a seed: it moves the ghost notes, adds or drops a weak kick and varies the velocities, and the same number always gives the same loop. <!-- QA-SED-064 -->
- **Tone** darkens (below 50) or brightens (above 50) the whole loop; **Drive** saturates it; **Glue** is a compressor that releases in about an eighth note, so at high values the loop pumps; **Room** is one room for the whole kit. A tail that rings past the end of the loop comes back in at the start. <!-- QA-SED-065 -->

**Make a synth note or chord (Synth Forge).** Pick a **Model**, a **Note**, an **Octave** (the default C2 is a bass note) and, if you want one, a **Chord** (up to four notes), then press `F4`. You get one note of 0.25 to 2 seconds (**Length**), mono, at a good level, that ends in silence; play it from a pad or on the keyboard like any sample. At a 96 kHz host rate a note is at most 88,200 frames (0.92 s), so **Length** 1 s and 2 s give the same note there. Every **Model** sounds right at the defaults, and the same knobs do what suits it: <!-- QA-SED-066 --> <!-- QA-SED-067 -->

- **Model** is the oscillator: **Saw**, **Square**, **PWM** (the pulse width moves), **SuperSaw** (seven detuned saws a note: wide and bright, five a note in a chord of four), **Reese** (three saws that beat slowly, and growl with **Drive**), **Hoover** (PWM pulses that fall into the pitch in the first 80 ms, with a chorus), **Sync Lead** (a hard-synced second oscillator that the filter envelope sweeps), **FM Bass** (two operators, the index falls with the envelope), **Organ** (drawbars, key click, a vibrato), **Fifth** (saws on the root, the fifth and the octave), **Sub Bass** (sines: nothing but the note under 100 Hz) and **Noise Tone** (noise through a filter that rings at the note).
- **Cutoff** (30 Hz to 18 kHz, each Model with its own offset and a little key tracking), **Reso** (up to just under self-oscillation) and **Drive** (saturation before the filter) shape the sound; **EnvAmt** (-100 to 100, up to 7 octaves) opens the filter at the start and lets it fall (a negative value closes it first), **FltDcy** is how long it takes (10 ms to 2 s, longer on some Models). On Sync Lead **EnvAmt** also sweeps the slave, on FM Bass it is the depth of the index, on Noise Tone **Cutoff** tunes the ring around the note (the default rings on it) and **EnvAmt** makes it fall onto the note.
- **Amp** is the loudness shape over **Length**: **Pluck** (decays all the way), **Stab**, **Bass**, **Hold** (steady, then it dies away at the end: loop the steady part), **Swell** (rises, holds, falls) and **Gate** (steady to the end). **Detune** is the unison width (SuperSaw, Saw, Square, Fifth, Sync Lead), the beat of the Reese, the vibrato of the Organ, the speed of the PWM, the width of the Hoover. <!-- QA-SED-068 -->

**Pluck a string or strike a bar (Pluck Forge).** Pick a **Model**, a **Note**, an **Octave**, a **Chord** (up to four notes) and a **Length** of 0.5, 1 or 2 seconds, then press `F4`. You get one sound, mono, at a good level, that rings and ends in silence: a long ring is cut to the **Length** on a soft fade, so choose 2 s for the full tail. At a 96 kHz host rate a sound is at most 88,200 frames (0.92 s), so **Length** 1 s and 2 s give the same sound there. The strings (**Nylon**, **Steel**, **Harp**, **Koto**, **Bass**, **Clav**) are a plucked string each, in tune to within 3 cents on every note from Octave 0 to 6; **Kalimba**, **Marimba**, **Vibes**, **Glock**, **Bell**, **Tubular** and **Steel Drum** are bars, tines and bells with their own set of partials (the **Tubular** bell has no energy at the note itself: you hear it as the pitch above its first partials); **E-Piano** is an electric piano tine. Three of them sound in their instrument's own register, above the written **Octave**: **Kalimba** and **Steel Drum** one octave, **Glock** two, like the written part of a glockenspiel. <!-- QA-SED-069 -->

- **Strum** (0 to 60 ms between the notes of a chord, low note first), **Decay** (a quarter to four times the natural ring time; low notes ring longer) and **Length** shape the time. **Bright** is how much the upper partials last on a string and how loud they are on a bar or a bell; **Hard** is how hard the pick or the mallet hits (a hard strike has more upper partials and a sharper attack; the nylon string and the steel drum are softer than the others at the same value). <!-- QA-SED-070 -->
- **Pos** is where the string is plucked (it puts a comb on the sound: near the bridge it is thin, towards the middle round) or where the bar is struck (it decides which partials are driven). **Body** adds the resonances of the box, the tube or the pickup, four fixed ones for each **Model**. **Detune** adds a second string or a second set of partials a few cents above the first: a chorus, from 0 to 25 cents; 0 leaves one. On **Vibes** the whole sound has the slow tremolo of the motor; on **E-Piano** **Hard** is the bark of the tine, **Bright** the FM index and **Pos** the pickup position. <!-- QA-SED-071 -->

**Make a transition or an effect (FX Forge).** Pick a **Type** and a **Length** (0.25, 0.5, 1 or 2 s) and press `F4`. You get one sound, mono, at a good level. At 96 kHz the 2 s item is cut to 0.92 s, because a sample is at most 88,200 frames. Every sound ends in silence except the **Riser**, which ends at full level: the next bar is meant to cut it. **Wind** and **Vinyl** are loops with no seam: loop the whole sample forward. The sixteen **Type** items:

- **Riser** and **Downer**: a stack of four slightly detuned saws and noise through a resonant filter. Pitch, cutoff and tremolo speed rise together (fall together on the Downer); the Riser grows louder and sends more and more into the room, the Downer fades. **Noise Up** and **Noise Down** are noise only, through two sweeping band-pass filters (a whistle that rises or falls).
- **Impact**: a sub boom whose pitch drops fast, a knock, a crash of noise that darkens and a long room.
- **Sub Drop**: one low sine that falls to 30 Hz. **Rev Crash**: a cymbal played backwards, swelling to its hit.
- **Laser**: zaps, each a saw sweeping down through a resonant filter. **Siren**: two detuned saws wailing up and down. **Alarm**: two beeping tones that alternate.
- **Computer**: sample-and-hold bleeps with a seeded rhythm. **Glitch**: bursts of bit-crushed tones, stutters of the last 20 to 80 ms and gaps. **Bubbles**: short rising blips at random times.
- **Wind**: noise through a slowly wandering band-pass (loop). **Vinyl**: crackle, pops, a 50 Hz hum and hiss (loop). **Tape Stop**: a chord whose playback slows to nothing.

The knobs work on every Type, and what they do depends on it:

- **Pitch** moves every frequency by semitones (the hum of the Vinyl, the centre of the Wind, the boom of the Impact, the metal of the Rev Crash).
- **Range** is how many octaves the sweep covers, from 0 to 6. On the **Tape Stop** it is how much of the Length the slowing takes (20 to 100 %), on the **Rev Crash** how deep the swell starts (up to 60 dB), on the **Vinyl** how much the clicks differ in size.
- **Curve** is when the change comes: **Linear**, **Exp** (late, then fast), **Log** (early, then slow) or **S**. On the **Impact** it shapes the decay, on the **Wind** the way the centre wanders, on the **Vinyl** and **Bubbles** how the density changes.
- **Tone** is the brightest cutoff the Riser, Downer and noise Types reach; the brightness of the crash on the **Impact**; the harmonics of the **Sub Drop**; how far above the pitch the filter of the **Laser**, **Siren** and **Tape Stop** sits; the output filter of the **Alarm**, **Computer**, **Glitch** and **Bubbles**; the pitch of the clicks and the hiss of the **Vinyl**; the centre of the **Wind**.
- **Reso** is the resonance of the filter (the risers, the crash of the Impact, the Wind, the Laser, the Siren, the Tape Stop and the Alarm); the index of the FM on the **Computer**; the ring modulation of the **Glitch**; how long the **Vinyl** clicks ring and the **Bubbles** last; the body of the **Rev Crash**; the detuned twin of the **Sub Drop**.
- **Rate** is the speed of the modulation: the tremolo of the risers and the wobble of the **Impact** and **Sub Drop**; the zaps of the **Laser**; the wail of the **Siren**; the beeps of the **Alarm**; the steps of the **Computer**; shorter and busier slices on the **Glitch**; how many slow waves fit in the **Wind**; the density of the **Vinyl** crackle and the **Bubbles**; the wow of the **Tape Stop**; the hiss of the **Rev Crash**.
- **Depth** is how much: the tremolo; the vibrato of the **Laser**; the detune of the **Siren**; how much of each **Alarm** beep is silent; the chance that a **Computer** step plays; the bit and sample-rate reduction of the **Glitch**; the gusts of the **Wind**; the hum and hiss of the **Vinyl**; the pitch spread of the **Bubbles**; the wow of the **Tape Stop**.
- **Drive** saturates; **Room** adds a small room (the Impact always has some, and on the Wind and Vinyl it is part of the loop); **Seed** redraws the random parts, so the same Seed always gives the same sound. <!-- QA-SED-072 --> <!-- QA-SED-073 --> <!-- QA-SED-074 -->

Some knobs do little on some Types. On the **Rev Crash**, **Depth** has no effect, and **Tone** and **Reso** shape only the end of the swell. On the **Computer**, **Tone** is slight. On the **Siren**, **Depth** is only a slight detune. On the **Impact** the room swells in after the hit, so the hit itself stays dry and loud.

**Turn a sample into a wavetable (WT Resynth).** Open a sample with one voice or one held note, then `F1` (**APPLY**). Every 2,048 frames of the sample become one window with the sample's timbre at that moment, all at one pitch; the sample becomes mono and the play mode **WAVETABLE**. A spoken word gives a table that speaks as the position moves. Crop to the part you want first: a long sample gives a long table. <!-- QA-SED-053 -->

**Stretch a sample into a pad (Pad Stretch).** Open the sample, set **Stretch** (x1 to x16) and `F1`. The attack and the rhythm go; the colour of the sound stays and moves slowly. **Room** is the most the sample may grow, in seconds: if the strip says **NO ROOM FOR THE EDIT**, lower it. **Shimmer** and **Sub** add the octave above and below, **Blur** holds the colour for longer. Only the first 6.3 seconds of the sample are used, so crop a long one first. Look at the instrument's loop and end points afterwards. <!-- QA-SED-054 -->

These plugins work in small pieces, so a long result takes a moment: the strip shows the progress, and `F8` cancels.

Status: verified on the host only (each plugin was rendered on a desktop computer and measured); still to be checked on the unit.

### Convert to an Amiga rate
<!-- sync: src=app/src/sample_edit_actions.cpp qa=QA-SED-001,QA-SED-012,QA-SED-013,QA-SLD-009 -->

1. Press `Shift` + `F1` (**AMG 8K**) for 8,287 Hz, or `Shift` + `F2` (**AMG 16K**) for 16,574 Hz. <!-- QA-SED-001 --> All of the sample is converted in one step, and the strip says **EDIT AMIGA 8287 DONE**. <!-- QA-SED-012 -->
2. `Shift` + `F3` (**Q8**) switches the 8-bit option on and off for the next conversion. The line under the sample and the strip say **8-BIT ON** or **OFF**. <!-- QA-SED-013 -->

The sample still plays at its original pitch. <!-- QA-SLD-009 -->

### Edit a stereo sample
<!-- sync: src=app/src/sample_edit_actions.cpp,app/src/app.cpp qa=QA-SED-024,QA-SED-025,QA-SED-026 -->

New in track3r-os. A sample loaded with **STEREO** on Sample load (its instrument's **STEREO** row reads **STEREO**) keeps its left and right sides, and the edit page works on both. <!-- QA-SED-024 --> **CROP**, **REVERSE**, the fades and **AMP** do the same to both sides. **NORM** finds the loudest point of the left or the right side and scales both by the same amount, so the balance between them stays. **DC REM** and the **FILTER** treat each side on its own. All of it is one undo step, and `F8` brings back both sides.

The **COMPRESSOR** and the Amiga conversion work on one signal only. On a stereo sample they refuse and the strip says **STEREO: MAKE MONO FIRST**: set the **STEREO** row of the instrument to **MONO**, then run them (the result is a mono sample, and `F8` brings the stereo one back). <!-- QA-SED-025 --> A stereo edit needs room for both sides. When the sample memory has none, the strip says **NO ROOM FOR THE EDIT** and nothing changes; with the row on **MONO** the same edit needs half the room. <!-- QA-SED-026 -->

## Keys on this screen

<!-- sync: src=app/src/save_actions.cpp,app/src/save_service.cpp qa=QA-SED-002,QA-SED-004,QA-SED-001,QA-SED-003 -->

<!-- manual-tables: keys screen=sample_edit -->
The key row, and the row drawn while `Shift` is held. `-` means the key does nothing.

| Key | Sample edit | FX page | PLUGINS page | With `Shift` |
|---|---|---|---|---|
| `F1` | **CROP** | **FILTER** | **APPLY** | **AMG 8K** |
| `F2` | **NORM** | **COMPRESS** | **RESCAN** | **AMG 16K** |
| `F3` | **REVERSE** | - | **DEFAULTS** | **Q8** |
| `F4` | **FADE IN** | - | **NEW INS** | **DC REM** |
| `F5` | **FADE OUT** | - | - | **REDO** |
| `F6` | **AMP** | - | - | **SAVE WAV** |
| `F7` | **PREVIEW** | **PREVIEW** | **PREVIEW** | **INST -** |
| `F8` | **UNDO** | **UNDO** | **UNDO** | **INST +** |

<!-- /manual-tables -->

![Sample edit, Shift row: AMG 8K, AMG 16K, Q8, DC REM, REDO, SAVE WAV, INST -, INST +.](img/sample_edit_qa_sed_001.png)

| Key | What it does | Ref |
|---|---|---|
| `F1` (**CROP**) | Keep only the selection. | none yet |
| `F2` (**NORM**) | Normalise the selection, or the whole sample if there is none. | QA-SED-002 |
| `F3` (**REVERSE**), `F4` (**FADE IN**), `F5` (**FADE OUT**) | Reverse or fade the selection, or the whole sample. | none yet |
| `F6` (**AMP**) | Change the volume by the **AMP** percentage. `Shift` + `Up` and `Down` set it. | none yet |
| `F7` (**PREVIEW**) | Play the sample while held. | none yet |
| `Left`, `Right`, the encoder, `Delete` | Pick an edge, move it, clear the selection. | none yet |
| `F8` (**UNDO**, **CANCEL** while a process runs) | Take back the last process; while a process is running, stop it and leave the sample as it was. | QA-SED-004, QA-SED-023 |
| PLUGINS page: `F1` (**APPLY**), `F2` (**RESCAN**), `F3` (**DEFAULTS**), `F4` (**NEW INS**) | Run the picked plugin on the selection, or on all of the sample; read the `/Effects` folder again; bring the plugin's values back; run a generator into the first empty instrument. | QA-SED-033, QA-SED-040, QA-SED-042, QA-SED-046 |
| FX page: `F1` (**FILTER**), `F2` (**COMPRESS**) | Filter or compress the selection, or the whole sample. `Up`, `Down`, `Left`, `Right` pick a row, the encoder changes it. | QA-SED-019, QA-SED-020, QA-SED-021 |
| `Shift` + `F1` (**AMG 8K**) | Convert to the Amiga rate of 8,287 Hz. | QA-SED-001 |
| `Shift` + `F2` (**AMG 16K**) | Convert to the Amiga rate of 16,574 Hz. | QA-SED-001 |
| `Shift` + `F3` (**Q8**) | The 8-bit option of the Amiga conversion. | QA-SED-001 |
| `Shift` + `F4` (**DC REM**) | Remove the DC offset of the selection, or of the whole sample. | QA-SED-001, QA-SED-003 |
| `Shift` + `F5` (**REDO**) | Do the process again after an undo. It was on `Shift` + `F8`. | QA-SED-001, QA-SED-004 |
| `Shift` + `F6` (**SAVE WAV**) | Save the sample, as it is now, as a mono WAV file in the `Samples` folder of the card, named `SMP_001.wav`, `SMP_002.wav` and so on, at the instrument's rate. | QA-SED-001 |
| `Shift` + `F7` (**INST -**) | Edit the previous instrument, 1 round to 64 (a slot that holds no sample says **NO SAMPLE IN THIS INSTRUMENT** to an effect). It replaces **NEXT INS**, as on Sample load. A pad picks one of 1 to 48 directly. | QA-SED-001, QA-SED-017 |
| `Shift` + `F8` (**INST +**) | Edit the next instrument, 64 round to 1. | QA-SED-001, QA-SED-017 |
| `Shift` + `Play` | Preview from the edge of the selection (it was **PRV EDGE** on `Shift` + `F7`; the row is full, so the key has no label). | QA-SED-015 |

## Good to know
<!-- sync: src=app/src/sample_edit_actions.cpp qa=QA-SED-002,QA-SED-003,QA-SED-004,QA-SED-014,QA-SLD-010 -->

- Each process is one undo step, up to three. <!-- QA-SED-004 -->
- `Left` and `Right` pick the start or the end of the selection. The encoder moves the picked edge one column of the view a click (one frame only at full zoom), and `Shift` + encoder moves it 16 columns at a time. `Delete` clears the selection. `Up` and `Down` zoom the view. <!-- QA-SED-016 -->
- `F7` (**PREVIEW**) plays the instrument while you hold it. `Shift` + `Play` plays from the picked edge while you hold it. <!-- QA-SED-010, QA-SED-015 -->
- The Amiga conversion refuses a wavetable: **A WAVETABLE CANNOT BE CONVERTED**. A sample converted with **AMG 8K** reloads at 8,287 Hz on the Amiga engine. <!-- QA-SLD-010 -->
- **SAVE WAV** with no card write layer says **NO CARD WRITE LAYER**, and with no sample **NO SAMPLE IN THIS INSTRUMENT**. It writes nothing then. <!-- QA-SED-014 -->
- Not checked against the original firmware: the keys on this screen. <!-- og: open -->

## See also

- [Sample load](sample_load.md): bring the sample into an instrument.
- [Wave and Chop](wave.md): the play mode and the slices.
