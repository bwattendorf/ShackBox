# cloud/emergency: Emergency mode logic

Cloud session, 2026-12-17. No radio; everything below ran on a PC.
Not merged: Bruce's local session reviews and merges after the freeze.
Format and rules for users: `docs/EMERGENCY.md`.

## What was built

- `crates/emergency` (new, `no_std`, no allocation, no floating point;
  depends only on `crates/logbook`):
  - `activate`: the quick-press detector (4 or 5 presses, a window, a
    longest press, a longest gap, a bounce time) and the confirm screen's
    state machine (Normal, Asking, Active). A hold never counts and clears
    the run; the run is judged at each release, so taps followed by a hold
    (power-off) do nothing. The confirm screen cancels itself after a
    timeout and ignores a confirm in its first second. Entering returns
    `Effects` (dim screen, power save, load net list, open log, show
    battery): **no transmit item exists**.
  - `netlist`: the operator's CSV net list (name, freq_hz, mode, tone,
    offset_hz, schedule), strict checks, the first error with its line and
    field, nothing kept after an error, nothing preset. 14 modes.
  - `checkin`: the net log (check-in, check-out, routine, welfare,
    priority, emergency, note) with UTC date/time and its source (GPS or
    the radio's clock); fixed capacity, a full log refuses and never
    overwrites. ADIF through `logbook::adif::write_record` plus SUBMODE
    (USB/LSB) and COMMENT; one plain text line an entry.
  - `battery`: least-squares fit of level samples over a 2 h window (up to
    32 samples), Unknown / Charging / AtLeast(min) / Minutes(min); the
    operator's own voltage-to-level table; a power profile from
    caller-supplied current draws and `scale_minutes`. No hardware figures
    built in.
  - `ics213`: the FEMA ICS 213 General Message blocks 1-10, checks
    (blocks 2-7 required; reply and replied-by together), plain-text
    rendering with every line at most 40..120 characters, CR LF or LF.
  - `text`: fixed-capacity printable text that refuses rather than cuts,
    and a buffer writer.
- C interface `sbx_emg_*` (`crates/shackbox-ffi/src/emergency_if.rs`,
  `include/shackbox_emergency.h`): 23 functions; 32 nets, 64 log entries;
  integers and pointers only (added to the `abi_guard` lists).
- Host C test `crates/shackbox-ffi/c/test_emergency.c` (Makefile target,
  `.gitignore`).
- `docs/EMERGENCY.md` (net list format, behaviour), `docs/PROVENANCE.md`
  rows (ICS 213 form, ADIF modes, precedences, test data).

## Tests that ran (all pass)

- `cargo test --workspace --release`: 622 passed, 0 failed, 21 ignored
  (the ignored ones are the existing real-audio surveys).
- `cargo clippy --workspace --all-targets`: no warnings (no `allow`
  attributes added).
- `make -C crates/shackbox-ffi/c test OPEN705=/home/claude/Open705`: all
  13 C host tests pass, including the new `test_emergency` (layouts; three
  taps and a hold do nothing; four taps open the screen, which times out
  after exactly 10000 ms; too-soon then good confirm with the effects; net
  list error at line 4 field 5; log add codes, ADIF and text, the 65th
  entry refused; battery unknown for 15 min then 470-490 min on a 10 h
  discharge, charging after a rise; ICS-213 render at width 40 and its
  error codes).
- `cargo build -p shackbox-ffi --release --target armv7a-none-eabihf`:
  builds.

`crates/emergency`: 47 unit tests.

- Activation (14): fires once, on the Nth release, for 4 and 5; one too
  few does nothing; a gap over the limit restarts the run; a run longer
  than the window does not fire and the window slides; a hold (401 ms to
  60 s) alone or after taps never fires, 20 rounds of 4 taps plus a 3 s
  hold never fire; chattering presses (bounce on press and release) count
  once each; clock wrap-around; bad settings refused; defaults valid;
  unanswered screen times out at exactly the timeout (not 1 ms before); a
  late confirm is a cancel; a confirm too soon is ignored, then works;
  bursts while asking or active do nothing; cancel and leave.
- No transmit (1 + 1 in the ffi): `Effects`' debug text and every public
  item name in `activate` contain no tx/transmit/ptt/key-up/power-limit
  (checked to fail when a `pub fn set_tx` is added); every
  `extern "C" fn sbx_emg_*` name and every non-comment header line
  likewise, and each function is in the header.
- Net list (6): a good file with BOM, CR LF, comments, blanks and spaces;
  22 broken lines each reported at line 5 with the right field and kind;
  header problems (empty file, comments only, wrong header, header
  missing); capacity and line length; every mode name round-trips; every
  byte of a good file changed to 7 values: never a panic, never a partial
  list.
- Log (9): bad date/time/call refused without taking a slot; a full log
  (3) refuses and keeps the first three; ADIF of four entries read back by
  `logbook::adif::Reader` with the same call, date, time, frequency, band
  and mode; COMMENT length exact with `<`, `>` and `:` in the text; every
  buffer size below the record's gives `None`; text lines byte for byte;
  every mode's name fits the log's 8-character mode field (this found that
  "DIGITALVOICE" would have been cut to "DIGITALV").
- Battery (8): synthetic 10 h discharge read in whole percent with +-1 %
  noise, a sample every 30 s: Unknown for the first 15 min; then within
  20 % from 1 h (15 % at 1 h, 10 % at 70 min) and within 8 % once the
  2 h window is full (0-6 %, mean 2 % over 1-5 h); 3x the drain gives
  less than half the time; flat level gives only a lower bound (>= 40 h
  at 80 %); a rise means Charging and starts over; time going backwards
  starts over; at most 32 samples kept; voltage curve interpolation,
  monotonic, and bad tables refused; profile draws and scaling.
- ICS-213 (6): each required block reported in form order; reply and
  replied-by together or not at all; rendering at widths 40, 41, 50, 64,
  80 and 120 has every block, in order, no line over the width, the
  message's words all present in order; optional blocks left out, LF
  ends; a 150-character word split across lines, not lost; width and
  buffer errors.
- Text (3).

## Not done / not verified

- **Nothing ran on a radio.** No screens (confirm, net list, log,
  battery, ICS-213 entry), no firmware glue (card reading and writing,
  settings, applying and restoring dimming and the power profile).
- The key driver, and whether POWER presses reach ShackBox at all while
  it runs (the sub-CPU handles power and keys); whether quick presses can
  clash with power-off or hold-POWER-for-stock on the real radio.
- Real battery figures: the radio's battery reading, a voltage curve, and
  the current draws (base, backlight, GPS, Wi-Fi, Bluetooth) are all
  unmeasured; the backlight-proportional-to-brightness assumption is
  unchecked.
- The ICS 213 block list is from knowledge of the public FEMA form; the
  PDF was not opened in this session. ADIF details (SUBMODE, the
  DIGITALVOICE filing) are from knowledge of the spec, not checked.
- CTCSS tones are range-checked (60.0-260.0), not checked against the
  standard tone list.
- No APRS position beaconing and no sending of ICS-213 over packet (both
  transmit, so both must go through the transmit switch, power cap and
  watchdog when built).
- A log that survives a power cut (appending each record to the card) is
  the firmware's job and is not built.
