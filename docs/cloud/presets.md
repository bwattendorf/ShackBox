# cloud/presets: one-tap activity presets and mic/receive EQ presets

Built by a cloud session on 2026-12-20 with no radio, from the Ideas
list's "One-tap activity presets" and "Transmit audio EQ presets, with a
tribute to Bob Heil, K9EID". PC-tested only. Not merged into master;
Bruce's local session reviews and merges. Nothing in `firmware/`, `site/`
or CLAUDE.md was touched.

## What was built

### `crates/presets` (no_std, no allocation, no panics)

- The preset file format, documented in **docs/PRESETS.md**:
  `name;frequency;mode;filter;page[;key=value]...`, one preset a line, at
  most 200 bytes, `#` comments. Modes use the firmware's `RADIO_*` codes
  (LSB .. NXDN96); pages are MAIN FT8 FT4 WSPR KEYER RTTY PSK APRS WINLINK
  POTA SSTV RPTDIR SAT SCANNER CLOCK DV. Settings: `ft8off`, `wpm`,
  `pitch`, `path` (APRS), `duplex`, `tone` (CTCSS), `dcs`, each with a
  hard range.
- Reader: a bad line is skipped and reported (13 reasons, the first 8
  kept with their line numbers, all counted); the rest of the file loads.
  Nothing is clamped or guessed. Writer: canonical form, reads back to the
  same preset.
- `List<N>`: add, replace, remove, find (names unique, any case),
  `load_defaults`.
- Shipped defaults: POTA 20m CW (14.062 CW, POTA page, 20 WPM), FT8 40m
  and 20m (7.074 / 14.074 USB), 2m APRS (144.390 FM, WIDE1-1,WIDE2-1),
  Winlink 2m packet (145.010 FM). The doc says plainly that APRS and FT8
  frequencies differ by region and that the Winlink one is a placeholder
  for the local gateway.
- `Preset::check(limits)`: inside the caller's band limits (and the
  repeater input with a duplex offset), refused otherwise, never clamped.
  `Preset::apply(limits, &mut impl Target)` checks first; nothing reaches
  the radio on a refusal.
- **No transmit**: `Preset` has no transmit, PTT, power or
  transmit-enable field; the `Target` trait has no method for them; keys
  such as `tx=`, `ptt=`, `power=`, `maxpower=`, `txenable=` are refused as
  unknown. Tests apply the defaults, 2 000 random presets and every fuzzed
  line that parses to a mock radio that also holds transmit-enable, power
  cap, PTT and RF power, and check those never change.
- `presets::rpt`: the N nearest repeaters from `repeaters::Nearest` as
  presets (`N0CALL 146.940`, duplex, tone, DCS when octal; FM opens MAIN,
  digital modes open DV; unknown mode or no call skipped; no duplicates).

### `crates/eq` (no_std, no allocation, no panics)

- Presets **Flat**, **K9EID** (in memory of Bob Heil, K9EID: 2nd-order
  high pass at 300 Hz, +6 dB peak at 2 kHz, 4th-order low pass at 2.9 kHz),
  **Ragchew** (100 Hz high pass, +4 dB shelf at 250 Hz, same low pass) and
  **User** (80 Hz high pass, peaks at 150, 400, 800, 1400, 2200 Hz with
  -12.0..+12.0 dB each in tenths, refused outside, same low pass), at 8,
  12, 24 and 48 kHz. Our own curves from textbook formulas
  (docs/PROVENANCE.md). The name "Heil" is never used.
- Q2.28 coefficients, a fixed-point cascade with 8 fraction bits inside,
  64-bit sums, internal clamp at 32 times full scale, 16-bit saturating
  output. Magnitude truncation in the recursion: with rounding, the low
  high-pass sections held a DC offset for ever after the input stopped
  (found by the impulse test).
- The 3 kHz rule: `design` measures the quantised curve every 10 Hz from
  3 kHz to half the rate; if it rises above 0 dB (only some user curves
  with the top bands boosted do), the whole curve is lowered just enough,
  and refused (`Widens`) if that still fails.
- Stability is checked on the integer coefficients (|a2| < 1,
  |a1| < 1 + a2); an unstable or overflowing section is refused.

### C interface (`crates/shackbox-ffi`)

- `include/shackbox_presets.h`, `src/preset_if.rs` (`sbx_preset_*`):
  clear, defaults, line, count, stats, report, get, set (the editor; the
  C struct is turned into a file line and read by the same rules), remove,
  write, header, check (limits as lo/hi pairs), add_nearest (from the last
  `sbx_rptdir_*` search; `rptdir_if` gained a `pub(crate) kept()`).
  `struct sbx_preset` (108 bytes) has no transmit field.
- `include/shackbox_eq.h`, `src/eq_if.rs` (`sbx_eq_*`): design into a
  caller-owned `struct sbx_eq` (coefficients plus state, 296 bytes),
  reset, run in place, response in thousandths of a dB.
- Both in the `abi_guard` test (no float or double by value); host C
  tests `c/test_presets.c` and `c/test_eq.c` in the Makefile and
  .gitignore.

## Tests that ran (all pass)

- `cargo test --workspace --release` (master b3469f4 plus this branch):
  269 test binaries, 1614 passed, 0 failed, 30 ignored.
- `cargo clippy --workspace --all-targets -- -D warnings`: no warnings.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:
  builds.
- `make -C crates/shackbox-ffi/c test` with a clone of Open705 develop:
  every C host test passes, `test_presets` and `test_eq` included.
- `crates/presets/tests/presets.rs` (15 tests): defaults load, pass a US
  band list and round-trip; every mode and page by name and code; MHz and
  Hz forms, spaces, CR LF, comments; each of the line errors; transmit keys
  refused; every setting written and read back; refusal at the band edge
  (+1 Hz) and for a repeater input outside the band, with the mock radio
  untouched; 20 000 random presets round-trip; a 200 000-line fuzz (random
  bytes and mutated good lines): no panic, everything read round-trips and
  never changes transmit state; list errors with line numbers, full list,
  edit/remove/replace; nearest-repeater presets.
- `crates/eq/tests/eq.rs` (12 tests): the K9EID and Ragchew shapes at
  every rate (e.g. K9EID below -15 dB at 100 Hz, -4..-2 dB at 300 Hz,
  +5..+7 dB at 2 kHz); Flat exactly unity; each user band lands within
  0.3 dB of its gain (0.6 dB plus any lowering for the 2.2 kHz band);
  out-of-range gains and rates refused; **no curve above 0 dB anywhere
  from 3 kHz to half the rate on a 1 Hz grid** for the presets, all 243
  user curves with bands at -12/0/+12 dB and 200 more, at all four rates;
  all of those stable and their impulse responses exactly 0 after one
  second; tone measurements through the fixed-point filter within 0.2 dB
  of the computed curve; silence stays silent; full-scale input saturates
  at the rails without wrapping.

Not run / not measured: anything on a radio; the EQ design time and the
filter's CPU load on the Cortex-A9 (design runs once per preset change,
about 2 000 response points at 48 kHz in f64); the EQ on real microphone
audio; any SDR check.

## Memory

- Preset list in the C interface: one static `List<32>`, 3 276 bytes
  (.data; ARM build). No heap.
- EQ: no static state; the caller's `struct sbx_eq` is 296 bytes per
  curve (one for the mic, one for receive).
- Code in the ARM library (object sizes before the firmware's final
  link): presets about 14 KB, eq about 5 KB.

## What the firmware still needs

- A preset page (a tile or a FUNCTION key): the list of presets as
  buttons, the line errors shown with their numbers, and an editor
  (name, frequency, mode, filter, page, the settings) that saves the file
  through `sbx_preset_write` to `\SHACKBOX\CONFIG\PRESETS.TXT` (add the
  path to sd_paths), writing the defaults the first time.
- Applying a preset: call `sbx_preset_check` with the region's amateur
  band table (tx_guard's or the receive range), then set mode, frequency,
  filter, the settings (FT8 offset, keyer speed and pitch, APRS path,
  duplex, tone, DCS) and open the page. It must not touch Transmit, Max TX
  Power, PTT or RF POWER (a firmware test like the Rust one).
- "Nearest repeaters as presets": after a repeater directory search,
  a key that calls `sbx_preset_add_nearest(n)`.
- The web page editor for the same file (load, edit, check with the same
  rules, save).
- Where the EQ runs: on the ARM with `sbx_eq_run` on the 8 kHz mic samples
  before the modulator / USB audio, or the coefficients (`struct sbx_eq`
  `coef`, Q2.28) sent to the SHARC if the DSP program gets a biquad
  cascade (check what may change in DSPPROG first). Receive EQ on the
  speaker audio the same way. Settings bytes for the chosen preset and the
  five user gains (renumbered at the int16 merge).
- Headroom: K9EID lifts 2 kHz by 6 dB, and a user curve up to 12 dB, so a
  loud mic can clip; lower the mic gain or add a fixed -6 dB before the
  EQ, and check with the compressor/ALC (VA3BPF #47).
- **Bench check before any on-air use** (Bruce, dummy load, 1 %, SDR
  watching through the attenuator): each preset on SSB with voice and a
  2-tone test, checking the signal does not widen or splatter and the
  low-pass edge sits where expected; until then the EQ only shapes the
  audio inside the existing transmit path (switch, cap, SWR trip,
  watchdog). Before release Bruce sends the courtesy note to Heil Sound
  about the K9EID name (CLAUDE.md).
