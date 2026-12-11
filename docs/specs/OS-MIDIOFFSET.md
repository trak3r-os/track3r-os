# OS-MIDIOFFSET — IN OFFSET and OUT OFFSET rows on the Config MIDI page

Level B, size S-M. Maintainer request 2026-12-11: CLOCK SYNC moves the followed clock by whole pulses (one pulse is about 21 ms at 120 BPM), which is too coarse; a quarter of a pulse was asked for. Maintainer go 2026-12-11 for this approach.

## Goal

Give the user a fine, tempo-independent shift of the MIDI sync, in milliseconds. The engine already has it: `MidiConfig::in_offset_dms` / `out_offset_dms` (`midi/include/o3os/midi/config.h:49-50`, signed, 0.1 ms units, ±100 ms, per port), applied live by the link (`seq/src/midi_link.cpp:278`, `:327`), stored in the project (`model::MidiState`, `.o3pj` MIDI chunk, `formats/src/native_state.cpp:180`). Nothing in the UI sets them (`platform/mk66/src/internal.h:266`). This item adds the rows only.

## Decisions

| # | Decision | Source |
|---|---|---|
| D1 | Milliseconds, not fractions of a pulse: latency is a time, the same at every tempo. -0.25 pulse at 120 BPM is about -5.2 ms | maintainer go 2026-12-11 |
| D2 | Stored per project, in the existing `MidiState` fields. No format change, no version bump | maintainer go 2026-12-11 |
| D3 | CLOCK SYNC stays as it is (whole pulses, device setting, PAR-119) | orchestrator |
| D4 | Two rows. IN OFFSET edits the entry of the followed clock port (`MidiConfig::in_port`); OUT OFFSET sets the same value on both ports' entries and shows the DIN entry | default, to confirm by the maintainer |
| D5 | Range -100.0 .. +100.0 ms, shown with one decimal ("-5.2 ms"); encoder step 0.1 ms, the screen's coarse step (Shift or its equivalent on this page) 1.0 ms; default 0.0 | orchestrator (the engine's range and unit) |
| D6 | Place: right after CLOCK SYNC on the MIDI page (CLOCK IN, CLOCK SYNC, IN OFFSET, OUT OFFSET, CLOCK MODE, ...) | orchestrator |

## Behaviour

- A change takes effect at once, also while playing under an external clock (the link already re-applies `set_follow` on a new config). New Community OS behaviour.
- A change marks the project modified (it is project data), so save and the session snapshot keep it; loading a project shows its values; a new project reads 0.0.
- `Delete` (or the screen's reset gesture) on the row puts 0.0 back.
- Positive IN OFFSET delays the sequencer against the master, negative advances it (an advance reaches back one clock period at most: engine limit, `config.h:49`). Positive OUT OFFSET delays what the unit sends.

## Out of scope

Per-port rows; moving the offsets to the device settings; fractional CLOCK SYNC; MIDI Learn of the rows (unless the page's generic rows get it for free).

## Done when

1. The two rows show on the Config MIDI page in the D6 order, with the D5 range, steps and format (host `config_screen_test`, goldens updated).
2. Editing them changes the live link config on the host app and on the MK66 path (the same code path the device MIDI rows use to reach the link), proven by a host test reading back the link's `in_offset_us()` / out `offset_cycles`.
3. Save and load of a project keeps the values (existing round trip covers the fields; a test that goes through the row).
4. QA catalogue rows in `docs/qa/catalogue/config.md` (ids QA-CFG-284..289), the ui-map lines, a short manual paragraph in `docs/manual/config.md` (what is new against the official firmware; mention CLOCK SYNC for whole pulses and IN OFFSET for fine moves).
5. Flash delta recorded; SRAM +0 expected; no per-block CPU added.

## Hardware check (unit)

With the host as master over USB (`platform/mk66/tools/hil/midi_clock_tool.py sync`): the measured phase offset moves by the IN OFFSET set (for example -5.0 ms) within the tool's spread.
