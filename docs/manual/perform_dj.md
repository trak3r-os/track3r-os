<!-- manual-sync: 67c2869a -->
# Perform: the DJ page
<!-- sync: src=app/src/dj_actions.cpp,app/include/o3os/app/dj.h,app/src/screens/perform_screen.cpp spec=docs/specs/OS-DJ.md qa=QA-PRF-100,QA-PRF-101,QA-PRF-104 -->

Status: draft

The DJ page turns the pattern that plays into something you mix by hand. You put some tracks in group A and some in group B, and a crossfader fades between the two groups, with a filter, band kills, stutters, a scratch and transitions to the next pattern. The page is new in track3r-os, and everything on it is live: nothing is written into the song or the project. <!-- og: new -->

## What it is for

Use the DJ page to play a set from one pattern after another: drums on A and a melody on B, a filter sweep into the next pattern, a stutter at the end of a bar. Press `Perform` to open [Perform](perform.md); it opens on the page you left it on, so the strip may already show the **DJ** chip. If it shows the slots, press `Perform` again. The next press after the DJ page goes back to the slots.

## How it works
<!-- sync: src=app/src/dj_actions.cpp,app/include/o3os/app/dj.h,audio/src/graph.cpp spec=docs/specs/OS-DJ.md qa=QA-PRF-100,QA-PRF-104,QA-PRF-106,QA-PRF-114,QA-PRF-117,QA-PRF-127,QA-PRF-132,QA-PRF-138,QA-PRF-112,QA-PRF-126,QA-PRF-129,QA-PRF-133,QA-PRF-134,QA-PRF-135,QA-PRF-136,QA-PRF-142,QA-PRF-144,QA-PRF-150 -->

Everything on this page is **live** and ends when you leave it. Only the groups stay, until you switch the unit off. Nothing of the DJ page is saved in the project, and an export never carries it. New in track3r-os. <!-- QA-PRF-106 --> <!-- QA-PRF-108 --> <!-- og: new -->

### Groups: who gets faded

A group is a set of tracks that the crossfader moves together. `Shift` + a pad of the top row sets the group of that pad's track: **THRU**, **A**, **B**, then **THRU** again. A track that is **THRU** is never touched. The screen names the groups, and the pad lights are off, dim and bright for THRU, A and B. Tracks 1 to 12 can be grouped. <!-- QA-PRF-104 -->

Example: drums (tracks 1 and 2) in A, the lead (track 5) in B. A bass on THRU plays through every fade.

### The crossfader and the curve

The crossfader is the bar at the bottom, green towards **A** and orange towards **B**. The encoder moves it, and one turn is the whole way from **A** to **B**. With `Shift` held the steps are one position. The centre is magnetic: a step that would reach or cross the middle lands exactly on it, and the next step from the middle moves away again. The bottom row of pads jumps it, shown as arrows: pad 37 is all A, pads 38 to 41 are 10 to 40 %, pads 42 and 43 are both the centre, pads 44 to 47 are 60 to 90 %, and pad 48 is all B. The jump takes 20 milliseconds, which the encoder cannot do. The fader only cuts: it never makes a track louder, and it cuts the track's delay and reverb with it. <!-- QA-PRF-101 --> <!-- QA-PRF-102 --> <!-- QA-PRF-107 -->

`F3` (**CURVE**) picks how it cuts, walking **FULL**, **SMOOTH**, **CUT** and back to **FULL**. **FULL** (the default) keeps a group at full level over its own half of the travel and fades it over the other half. **SMOOTH** fades with equal power, so both groups are 3 dB down at the centre. **CUT** keeps a group at full level until the last step, like a scratch fader. <!-- QA-PRF-103 -->

### Filter and kills: the whole mix

Hold `F4` (**FILTER**) and turn the encoder. The bar under the pad rows goes from **LP** to **HP**: left closes a low-pass filter over the whole mix, right closes a high-pass filter, and the middle is off (the cursor is white there, orange while active). When you let go the filter springs back. A tap on `F4` alone moves nothing and the strip says **FILTER: HOLD, TURN THE ENCODER**. <!-- QA-PRF-109 --> <!-- QA-PRF-110 --> <!-- QA-PRF-142 -->

The pads **KILL LOW**, **MID** and **HI** (pads 25 to 27) cut one band while you hold them: below about 180 Hz, between 180 Hz and 2.8 kHz, above 2.8 kHz. The rest of the mix stays. <!-- QA-PRF-115 -->

The pads **ISOLATE LOW**, **MID** and **HI** (pads 34 to 36) do the opposite: they keep their band and cut the other two. While an **ISOLATE** pad is held it wins over the **KILL** pads; when you let go, the kills are back as they were. Several held at once: the last pressed wins, and letting it go recovers the one still held. <!-- QA-PRF-113 -->

**LATCH** (`F6`) changes the rule for all the holds: a filter stays where you left it, and a kill, **ECHO** or **CUT** pad stays on after a tap until you tap it again. A **REP** pad stays on until you tap another **REP** pad of its group. `F8` (**RESET**) ends them and the filter but keeps **LATCH**. <!-- QA-PRF-111 --> <!-- QA-PRF-112 --> <!-- QA-PRF-116 --> <!-- QA-PRF-126 --> <!-- QA-PRF-140 -->

### Pad effects: REP, ECHO and CUT

Row 2 acts on one group at a time. The six pads on the left are group **A** and the six on the right are group **B**, mirrored, so each hand has the same order from the outside in: **REP 1/4**, **REP 1/8**, **REP 1/16**, **REP 1/32**, **ECHO**, **CUT**. Hold a pad to use it. **REP** repeats the last note of each track of the group, as a stutter. It repeats notes, not audio. With two **REP** pads down in one group, the later one decides. **ECHO** opens the group's delay send, and one beat later cuts the group, so only the echoes ring out. **CUT** silences the group. ECHO needs the master delay level up, or the strip says **DELAY LEVEL IS 0**. <!-- QA-PRF-123 --> <!-- QA-PRF-124 --> <!-- QA-PRF-125 -->

### Pattern row, tempo and transitions

The top row of pads is the pattern row: the twelve patterns of a bank, with **NOW** and **NEXT** on the screen. A tap queues a pattern for the end of the one that plays, so no step is cut. `Left` or `Right` held nudges the tempo 4 % slower or faster and gives it back exactly at the release. <!-- QA-PRF-118 --> <!-- QA-PRF-119 --> <!-- QA-PRF-121 -->

A transition is an effect that ends on the switch to the next pattern. **TRANS HP** and **TRANS LP** (pads 28 and 29) close a filter slowly over the time left to the queued pattern, and the filter snaps open when it starts. **TRANS ECHO** (pad 30) sends the whole mix into the delay in the last beat. A sweep always lasts at least one bar. <!-- QA-PRF-129 --> <!-- QA-PRF-130 --> <!-- QA-PRF-131 -->

### Scratch and tape stop

`F5` (**SCR**) puts your hand on the record. The encoder becomes the platter, the mix goes quiet like a held record, and a full turn is 1.8 seconds of sound, and the encoder no longer moves the crossfader. The song keeps playing underneath, so when you tap `F5` again the mix is live at the place it has reached. Backwards it stops at the oldest sound kept, up to 4 seconds. The **TAPE STOP** pads (31, 32 and 33) slow the whole mix to a stop at once, over **1/2**, **1** or **2** beats as labelled; with **SCR** on the strip says **SCRATCH IS ON**. While one is held, turn the encoder to make the stop shorter or longer, from 1/8 beat up to 4 beats (the **TAPE STOP** header shows the length, and the stop carries on from the speed it has; the next hold starts again with the length of the pad you press). Let go of the last held pad and the mix is live again. <!-- QA-PRF-133 --> <!-- QA-PRF-134 --> <!-- QA-PRF-136 --> <!-- QA-PRF-144 -->

### What leaving the page ends

Pressing `Perform`, or any other screen button, ends every effect of this page at once with no click: the fader goes to the centre, **CURVE** to **FULL**, **LATCH** off, and the filter, kills, pad effects, nudge, transition and scratch end. A queued pattern stays queued. <!-- QA-PRF-106 --> <!-- QA-PRF-114 --> <!-- QA-PRF-117 --> <!-- QA-PRF-127 --> <!-- QA-PRF-132 --> <!-- QA-PRF-138 -->

## Try it
<!-- sync: src=app/src/dj_actions.cpp,app/src/screens/perform_screen.cpp qa=QA-PRF-100,QA-PRF-102,QA-PRF-104,QA-PRF-105,QA-PRF-109,QA-PRF-110,QA-PRF-123 -->

1. Press `Perform`. If the strip does not show the **DJ** chip, press `Perform` again. The strip shows **DJ**, the pattern row shows the twelve pattern numbers of the bank (**NOW** on the pattern that plays), both group zones read **NONE** with **100%** each, and the fader is in the middle. <!-- QA-PRF-100 -->
2. Hold `Shift` and tap pads 1 and 2 once, and pads 5 and 6 twice. Release `Shift`. Tracks 1 and 2 are group **A**, tracks 5 and 6 are group **B**. <!-- QA-PRF-104 -->
3. Tap pad 48, the last pad of the bottom row. The fader jumps to the end of B, and the big percentages of the two zones read **0%** in A and **100%** in B: group A is silent. <!-- QA-PRF-102 -->

   ![Perform, DJ page: the fader is at the B end, so zone A reads 0% and zone B reads 100%.](img/perform_dj_walk_3.png)

4. Press `F8` (**RESET**). The fader goes back to the middle, and the groups stay. <!-- QA-PRF-105 -->
5. Hold `F4` (**FILTER**) and turn the encoder right three clicks. The filter row reads **FILTER HP 30**.

   ![Perform, DJ page: the filter row reads FILTER HP 30 with the knob right of the middle, and F4 is marked.](img/perform_dj_walk_5.png)

6. Let go of `F4`. The filter springs back and the row reads **FILTER OFF**. <!-- QA-PRF-110 -->
7. Hold pad 15 and pad 24. The cell **1/16** in the A half of the row-2 pads and the cell **1/4** in the B half light up, in the colour of their group. Let go and both end. <!-- QA-PRF-123 -->

   ![Perform, DJ page: while two REP pads are held, the cells 1/16 of A and 1/4 of B are lit.](img/perform_dj_walk_7.png)

With the pattern playing, you hear the filter close and open, and the stutters on tracks 1 and 2 and on tracks 5 and 6.

## The screen at a glance
<!-- sync: src=app/src/screens/perform_screen.cpp qa=QA-PRF-100 -->

![Perform, DJ page at rest: pattern row, group zones with gains, row-2 pad cells, kill and filter rows, crossfader.](img/perform_dj_walk_1.png)

| Area | What it shows |
|---|---|
| Status line | **PERFORM**, the transport, the **DJ** page chip, the tempo (**BPM**), **NUDGE** while an arrow is held, **LATCH** while on, and the encoder's function (**ENC CROSSFADE**, FINE XFADE, FILTER, SCRATCH, TAPE STOP). |
| Pattern row | The twelve patterns of the bank, one cell for each pad of the first row, with **NOW** and **NEXT** marked. Only while `Shift` is held the same cells show **T1** to **T12** with their group **THRU**, **A** or **B**. |
| Header | The contextual band: **NOW** and **NEXT** (with the **TRANS** sweep and its progress while one runs), and **BANK**. |
| Group zones | **A** and **B**, each with its tracks, the gain percentage and the gain bar; an empty group reads **NONE**. Below, the twelve row-2 pads (**REP**, **ECHO**, **CUT** of each group, lit in the group's colour while in force). |
| Global effects | Four groups of three pads: **KILL** **LOW**/**MID**/**HI**, **TRANSITION** **HP**/**LP**/**ECHO**, **TAPE STOP** **1/2**/**1**/**2** (the header names the length while held), **ISOLATE** **LOW**/**MID**/**HI** — lit while in force. |
| Filter bar | **FILTER OFF**, or **FILTER LP**/**HP** with the value (and **LATCH**), centred above the bar from **LP** to **HP**; the cursor is white at OFF and orange while active. |
| Crossfader | **A** and **B** at the ends, **CENTER** or **POS** with the percentage in the middle, and the bicolour bar: green to the cursor, orange from it, both visible at once. |
| Bottom pad row | The fader's twelve steps as arrows: **A**, **<<<<** ... **CTR** **CTR** ... **>>>>**, **B**; the step nearest the fader is lit, green on the A side, orange on the B side, both **CTR** at the centre. |
| Key row | **BANK -**, **BANK +**, **CURVE**, **FILTER**, **SCR**, **LATCH**, blank, **RESET**. The Shift row is blank. <!-- QA-PRF-141 --> |

## More tasks

### Fade between two groups with a hard edge

Start on the DJ page, with tracks in A and B.

1. Press `F3` (**CURVE**) twice: the strip says **CURVE: CUT**. <!-- QA-PRF-103 -->
2. Turn the encoder from A to B. A group stays at full level until the last step of the fader.

Press `F3` once more for **FULL**, the default, or again for **SMOOTH**.

### Cut a band and keep it

Start on the DJ page.

1. Press `F6` (**LATCH**). The strip says **LATCH ON: FILTER AND PAD EFFECTS STAY**. <!-- QA-PRF-140 -->
2. Tap pad 26 (**KILL MID**). The **MID** box stays lit and the **KILL** label reads **LATCHED**. <!-- QA-PRF-116 -->
3. Tap pad 26 again to bring the band back.

Both hands are free for the fader and the filter. `F8` (**RESET**) ends every kill and filter and keeps **LATCH**.

### Queue a pattern from another bank

Start on the DJ page with the song playing.

1. Press `F2` (**BANK +**). The pattern row moves up one bank. If the pattern that plays is in bank 1, the screen reads **BANK 2** and shows patterns 13 to 24. <!-- QA-PRF-120 -->
2. Tap a pad of the top row. The pad blinks and **NEXT** names the pattern. <!-- QA-PRF-119 -->
3. Tap the blinking pad again to cancel.

Stopped, a tap picks the pattern to edit, as the pads on Pattern do.

### Nudge the tempo

Start on the DJ page with the pattern playing.

1. Hold `Right`. The strip shows **NUDGE +4%** and the new tempo. Stopped, it says **NUDGE NEEDS PLAY**. <!-- QA-PRF-121 -->
2. Let go. The tempo is exactly what it was.

`Shift` + `Left` or `Right` changes the song's tempo by 0.1 BPM and keeps it in the project, between 40 and 800 BPM. <!-- QA-PRF-122 --> With the clock set to MIDI slave, both leave the tempo alone and the strip says **MIDI SLAVE: THE CLOCK SETS THE TEMPO**.

### Leave with a transition

Start on the DJ page, playing.

1. Tap a pad of the top row to queue the next pattern, or leave it. With nothing queued, the song's next slot is queued for you, so you need a song that holds the pattern that plays. Without one the strip says **SONG IS EMPTY** or **PATTERN IS NOT IN THE SONG**, and nothing starts.
2. Tap pad 29 (**TRANS HP**) or pad 30 (**TRANS LP**). A chip in the header reads `TRANS HP 8%` and counts up, with a small bar beside it. Stopped or in the count-in, the strip says **TRANS NEEDS PLAY** or **TRANS NEEDS THE COUNT-IN OVER**. <!-- QA-PRF-129 -->
3. Wait. When the pattern ends the new one starts and the filter opens at once.

Tap the same pad again to cancel. The queued pattern stays queued. If less than a bar is left, the pattern plays once more first. <!-- QA-PRF-130 -->

### Scratch and spin back

Start on the DJ page, playing, with no loop recording.

1. Tap `F5` (**SCR**). The strip says **SCR ON: THE ENCODER IS THE PLATTER**. <!-- QA-PRF-133 -->
2. Turn the encoder. The mix moves with it, and a turn back plays the mix backwards. The platter has a little weight, about a fifteenth of a second: a very slow turn is a smooth glide that does not stop between two clicks, and a stop or a start is a short curve, never a click or a step. A quick forth-and-back scratch returns to the same place, within about two clicks, and a turn back after a hard flick follows the new direction at once. A fast turn is gently dulled by a low-pass filter, which tames the harshest aliasing of the high pitch. <!-- QA-PRF-150 -->
3. To backspin, flick the platter fast backwards and tap `F5` while it still spins. The record brakes in about half a second and the mix is live. A slow turn, or a hand held still, lets go at once. <!-- QA-PRF-135 --> <!-- QA-PRF-150 -->

If the looper is recording, the strip says **NO ROOM: LOOPER IS RECORDING**; without free sample memory it says **NO ROOM FOR THE SCRATCH**. <!-- QA-PRF-137 --> <!-- QA-PRF-133 --> Until the scratch ends, opening a project says **END THE SCRATCH FIRST**. <!-- QA-PRF-139 -->

## Keys on this screen
<!-- sync: src=app/src/dj_actions.cpp,app/src/bindings.cpp qa=QA-PRF-100,QA-PRF-103,QA-PRF-109,QA-PRF-133 -->

| Key | What it does | Ref |
|---|---|---|
| `F1` (**BANK -**), `F2` (**BANK +**) | the pattern row moves one bank of twelve | QA-PRF-120 |
| `F3` (**CURVE**) | **FULL**, **SMOOTH**, **CUT**, in that order | QA-PRF-103 |
| hold `F4` (**FILTER**) + the encoder | the filter; it springs back at the release | QA-PRF-109 |
| `F5` (**SCR**) | the encoder becomes the platter | QA-PRF-133 |
| hold a **TAPE STOP** pad (31 to 33) + the encoder | the stop of 1/2, 1 or 2 beats at once; the encoder sets its length, 1/8 to 4 beats | QA-PRF-144 |
| `F6` (**LATCH**) | filter, kills and pad effects stay | QA-PRF-111 |
| `F8` (**RESET**) | fader to the centre, filter, kills, pad effects and transition off | QA-PRF-105 |
| the encoder; `Shift` + the encoder | the crossfader; small steps | QA-PRF-101 |
| `Shift` + a top-row pad | sets the group of that track | QA-PRF-104 |
| row 1 pad | queues that pattern | QA-PRF-119 |
| row 2 pads | **REP**, **ECHO**, **CUT** of group A and B | QA-PRF-123 |
| row 3 pads 25 to 36 | **KILL** LOW/MID/HI, **TRANS** HP/LP/ECHO, **TAPE STOP** 1/2, 1, 2, **ISOLATE** LOW/MID/HI | QA-PRF-115 |
| row 4 pad | jumps the fader, pad 37 all A, 42 and 43 the centre, pad 48 all B | QA-PRF-102 |
| hold `Left` or `Right`; `Shift` + `Left` or `Right` | nudge the tempo; change it by 0.1 BPM | QA-PRF-121 |

## Good to know
<!-- sync: src=app/src/dj_actions.cpp qa=QA-PRF-107,QA-PRF-115,QA-PRF-128,QA-PRF-141 -->

- A kill takes the middle of its band down by 40 dB or more and falls away at 24 dB an octave. At the very edge it is only 6 dB down, so the band does not end like a wall. <!-- QA-PRF-115 -->
- The effects of row 2 are the Perform effects **STUTTER**, **DELAY** and **VOLUME**, put above the slots while the page is in view. A slot's own effect comes back when the pad ends. <!-- QA-PRF-127 -->
- `Shift` + `F1` to `F8` do nothing here and show no label. <!-- QA-PRF-141 -->
- A held pad that you let go of after the page changed does no harm.
- New in track3r-os. Not checked against the original firmware.

## See also

- [Perform](perform.md): the slots, the scenes and the Shift layer of the pads.
- [Record](record.md): the looper, which the scratch cannot run beside.
- [Mixer](mixer.md): the delay and reverb levels that ECHO uses.
