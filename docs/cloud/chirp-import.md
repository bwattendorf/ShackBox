# cloud/chirp-import: CHIRP CSV to MEMORY.CSV, with tones, DCS, duplex and offsets

Branch `cloud/chirp-import` (Bruce, 2026-12-21). Library and C interface
only: PC-tested, **not built into the firmware, not on a radio, never
tried with a file exported by a real CHIRP**. Nothing here transmits, and
nothing changes Transmit, Max TX Power, PTT or band limits.

## What was built

- `crates/chirp` (`no_std`, no allocation, no static state, never panics):
  - `Reader`: a streaming reader of CHIRP's generic CSV, fed any number of
    bytes at a time, one row out each time a row ends (imported, imported
    receive-only, or skipped, with its file line and reason).
  - `convert`: a whole file in memory to MEMORY.CSV and MEMEXT.CSV text,
    channels and per-row reports into the caller's buffers.
  - `write_memory_line`, `write_ext_line`, `parse_ext_line`: one line of
    each file, both ways for MEMEXT.CSV.
  - `bands`: the transmit check (copies of the firmware's tx_guard US and
    Japan tables, a test keeps them equal to `tx_guard.c`; plus a stock
    plan from `crates/civ` when known) and the stock receive coverage.
- `crates/shackbox-ffi/src/chirp_if.rs` + `include/shackbox_chirp.h`
  (`sbx_chirp_*`): the same through a caller-lent work area.
- Tests: `crates/chirp/tests/import.rs` (25 tests on the fixtures in
  `crates/chirp/tests/data/` and generated files, plus a fuzz),
  `chirp_if.rs` unit tests (header constants and struct sizes against the
  Rust side, channels through the C struct and back),
  `crates/shackbox-ffi/c/test_chirp.c` (host C test). The `abi_guard` test
  covers the new source and header (no float or double).

## The format handled

From CHIRP's public wiki only (docs/PROVENANCE.md); its GPL source was not
read. The firmware's existing reader (`firmware/src/app/chirp_csv.c`,
`firmware/docs/CHIRP.md`) follows the same rules for the columns it reads;
this library adds what that one drops.

- Header row first (blank lines before it are skipped): **Location must be
  its first column** and a Frequency column must be there, else the whole
  file is refused ("not CHIRP"). Other columns by name, any order, case and
  surrounding blanks ignored; unknown columns ignored; a column named twice
  counts once (the first); more than 48 columns: the rest ignored. Every
  column but Location and Frequency may be missing.
- Fields in double quotes may hold commas, quotes (`""`) and line ends;
  CRLF, LF or CR; a UTF-8 BOM is skipped; a last row without a line end is
  read. Line numbers count the file's lines (a quoted line end counts).
  A field keeps its first 40 bytes: longer, a Name or Comment is cut (and
  said), any other column is a bad value.

| Column | Becomes |
|---|---|
| Location | channel 1..100; else skipped (`location`); a Location already imported: skipped (`location again`, the first one counts) |
| Frequency | receive frequency, MHz up to 6 decimals (more only if zeros); else skipped (`frequency`); outside what the receiver covers: skipped (`not receivable`) |
| Mode | FM, AM, USB, LSB, CW, RTTY, WFM, DV as the radio's; NFM as FM + narrow; DN as YSF; the radio's own names (DMR, P25, M17, NXDN-N, NXDN, YSF); empty or missing: FM. Anything else (Auto, DIG, PKT, CW-R, RTTY-R, NAM...): skipped (`mode`) |
| Duplex, Offset | blank: TX = RX; `+` / `-`: TX = RX +/- Offset (MHz); `split`: Offset is the TX frequency; `off`: no TX (receive-only). Other Duplex: skipped (`duplex`); Offset missing or bad for `+`, `-`, `split`, `split` 0, or TX below 0 / past 4294 MHz: skipped (`offset`) |
| Tone | blank: none; `Tone`: TX tone rToneFreq; `TSQL`: TX and RX tone cToneFreq (rToneFreq if empty); `DTCS`: TX and RX code DtcsCode; `Cross`: by CrossMode. Else skipped (`tone mode`) |
| CrossMode | `Tone->Tone` (rTone / cTone), `Tone->DTCS` (rTone / RxDtcsCode), `DTCS->Tone` (DtcsCode / cTone), `->Tone` (none / cTone), `->DTCS` (none / RxDtcsCode), `DTCS->` (DtcsCode / none), `DTCS->DTCS` (DtcsCode / RxDtcsCode). An empty cToneFreq or RxDtcsCode falls back to rToneFreq or DtcsCode. Missing or other (`Tone->`, `->`): skipped (`cross mode`) |
| rToneFreq, cToneFreq | read only when the tone mode uses them: one of the 50 CTCSS tones (`88.5`, `100`, `100.0`); else skipped (`tone`). 150.0 Hz is not among them |
| DtcsCode, RxDtcsCode | read only when used: one of the 104 DCS codes (`023`, `23`); else skipped (`DCS code`) |
| DtcsPolarity | read only when a DCS code is used: `NN`, `NR`, `RN`, `RR` (TX letter first, R = inverted), empty = NN; else skipped (`DCS polarity`) |
| Skip | blank, `S` (skip), `P` (priority); else skipped (`skip`) |
| Name | printable ASCII, a comma as a space, trimmed, 16 bytes; any change flagged (DROP_NAME) |
| Comment | the same, 32 bytes (DROP_COMMENT) |
| URCALL, RPT1CALL, RPT2CALL, DVCODE | not kept; flagged (DROP_DSTAR) when set (DVCODE other than 0) |
| Power | never imported; flagged (DROP_POWER) when set |
| TStep | ignored |

Values in the columns a row's tone mode does not use are not judged
(CHIRP fills every tone column with defaults).

## Receive-only (the "refuse for transmit" rule)

Checked in this order, the first that applies is the channel's reason
(`rx_only`, reported as outcome RX_ONLY with the row's line):

1. Duplex `off` (`duplex off`).
2. WFM (`mode receive-only`).
3. The receive frequency outside the amateur bands (`RX outside amateur
   bands`): e.g. NOAA weather, airband, broadcast.
4. The transmit frequency after duplex and offset outside them (`TX outside
   amateur bands`): e.g. 147.900 + 0.6 MHz in the US, an odd split.

"The amateur bands" is the firmware's tx_guard table for the radio's
region (US or Japan), narrowed by the radio's stock plan (0..4, from
`crates/civ`) when the caller gives it. Only the carrier frequency is
checked here; tx_guard still checks the whole emission at every key-up,
and refuses whatever this marking says. Tested at every band edge +-1 Hz
in both tables, for receive (simplex) and for transmit (split), and through
`+`/`-` offsets.

The receiver's coverage is the caller's (a callback; NULL = the stock
IC-705's 30 kHz-199.999999 MHz and 400-470 MHz). A row the receiver cannot
tune at all is skipped (`not receivable`), not imported.

## MEMORY.CSV and the side table MEMEXT.CSV

**Choice: a side table, MEMORY.CSV unchanged.** MEMORY.CSV keeps exactly
`CH,FREQUENCY,MODE,NAME` because the firmware's `memory.c` reader refuses
a line with a fifth field ("a comma in the name"): extending MEMORY.CSV
would make any build before the change skip those channels, and its next
save would then delete them from the card. With a side table, an older
build simply does not read MEMEXT.CSV and keeps frequency, mode and name.
MEMEXT.CSV is 8.3 (the FAT code has no long names).

MEMORY.CSV as written (CRLF; comment lines start with `#`):

    # ShackBox memory channels, imported from CHIRP: CH,FREQUENCY (MHz),MODE,NAME
    CH,FREQUENCY,MODE,NAME
    1,146.520000,FM,Simplex Two

MEMEXT.CSV (one line only for a channel with something besides frequency,
mode and name):

    # ShackBox memory channel extras: a line counts only if CH and FREQUENCY match MEMORY.CSV
    CH,FREQUENCY,DUPLEX,OFFSET,TXSQ,RXSQ,SKIP,NARROW,TX,COMMENT
    2,442.100000,+,5.000000,D031R,D612N,P,,,Club
    3,146.940000,-,0.600000,T123.0,T123.0,S,N,,
    4,162.550000,,,,,,,RXONLY:rx-band,

| Column | Values |
|---|---|
| CH, FREQUENCY | the key: the line counts only if MEMORY.CSV's channel CH has this receive frequency (a stale line after an edit on an older build is ignored) |
| DUPLEX | empty, `+`, `-`, `split`, `off` |
| OFFSET | MHz, 6 decimals: the shift for `+`/`-`, the TX frequency for `split`; empty otherwise |
| TXSQ, RXSQ | empty; `T` + tone (`T88.5`); `D` + 3 octal digits + `N`/`R` (`D023N`) |
| SKIP | empty, `S`, `P` |
| NARROW | empty or `N` |
| TX | empty, or the receive-only mark `RXONLY:off`, `RXONLY:mode`, `RXONLY:rx-band`, `RXONLY:tx-band` |
| COMMENT | up to 32 printable characters, no commas |

`parse_ext_line` / `sbx_chirp_ext_parse` read a line back (round trip
tested, also in the fuzz); a bad line is refused, never half-read.

## Buffer sizes (C interface)

| What | Bytes |
|---|---|
| work area, `sbx_chirp_work_size()` | 1075 on the ARM (read from the armv7a-none-eabihf build); about 1.1 kB on x86-64 |
| `sbx_chirp_chan` | 84 each (100 for every channel: 8.4 kB) |
| `sbx_chirp_report` | 8 each (one per data row; more are counted in `reports_lost`) |
| MEMORY.CSV text | `SBX_CHIRP_MEM_TEXT_MAX` 4903 for 100 channels |
| MEMEXT.CSV text | `SBX_CHIRP_EXT_TEXT_MAX` 11352 for 100 channels |
| one line | `SBX_CHIRP_MEM_LINE_MAX` 48, `SBX_CHIRP_EXT_LINE_MAX` 112 (+1 for the NUL from `sbx_chirp_*_line`) |

The whole-file convert needs the file in memory; the streaming
`sbx_chirp_feed_in` / `sbx_chirp_end_in` needs only the work area and one
`sbx_chirp_chan` + report at a time. Rows past `max_chans` are reported as
skipped `no room` (with their lines), never dropped silently. Locations are
unique (1..100), so 100 channel records always suffice.

## What the firmware must change (for the laptop)

1. `firmware/src/app/memory.h` / `memory.c`: keep the extras per channel
   (duplex, offset, TX/RX squelch, skip, narrow, rx_only, comment), a
   `struct` beside `mem_ch` or inside it; `memory_load` also reads
   `\SHACKBOX\CONFIG\MEMEXT.CSV` line by line with `sbx_chirp_ext_parse`
   and applies a line only when `ch` and `rx_hz` match the loaded channel;
   `memory_flush` writes MEMEXT.CSV (header + `sbx_chirp_ext_line` for each
   channel with extras) after MEMORY.CSV. A channel edited on the radio
   (frequency changed) drops its extras.
2. `firmware/src/fs/sd_paths.c/.h`: an `SDF_MEMEXT` entry
   (`MEMEXT.CSV`, CONFIG), in the backup/never-touch lists the release and
   setup tools keep for MEMORY.CSV (`tools/release.py`,
   `tools/shackbox_setup.py` and their tests).
3. `firmware/src/app/chirp_file.c`: IMPORT reads the card in sectors into
   `sbx_chirp_feed_in` (work area from the heap while the panel is open,
   `sbx_chirp_init_in` with the radio's region from `tx_guard_region()` and
   the stock plan once `radio_region.c` reads it, `radio_can_tune` as
   `can_tune`); the staged list holds `sbx_chirp_chan` instead of
   `mem_ch`. The confirm panel shows imported / receive-only / skipped
   counts and the first skipped and receive-only lines with
   `sbx_chirp_why_text`. Keep "only the channels the file names are
   written". `chirp_csv.c`'s reader can then go, or stay for EXPORT (which
   should also write Duplex/Offset/Tone/... from the extras).
4. Using the extras: tone encode/decode, repeater offset and split are not
   in the firmware yet (Open705 has no CTCSS; `crates/tonesq` is the
   receive side, library only). Until then MEMORY's recall sets frequency
   and mode as now; a receive-only channel should refuse PTT with its
   reason on screen (tx_guard refuses out-of-band anyway).
5. Host tests in `firmware/src/tests`: MEMEXT load/save on the FAT image,
   a stale line ignored, an old card without MEMEXT.CSV, and the import
   panel with the fixtures here; the nightly UI test walks IMPORT.
6. RAM: the work area and the channel list only while MEMORY > CHIRP is
   open (heap), nothing static.

## Not done

- No file exported by a real CHIRP has been read (fixtures are written by
  hand from the documentation). CHIRP's documentation does not list every
  Mode value CHIRP writes; unknown ones are skipped with `mode`.
- `TSQL-R` and `DTCS-R` (in CHIRP's developer notes) are not among the CSV
  Tone values documented for users: skipped as `tone mode`.
- 150.0 Hz and other non-standard tones, and DCS codes outside the 104,
  are refused, not imported.
- Location 0 (some radios' first channel in CHIRP) is refused like the
  firmware's reader does: the radio's channels are 1..100.
- Japan's stock plan is not known (none invented); region JP uses
  tx_guard's Japan table only.
- Export (the radio's channels to CHIRP CSV with the extras): not in this
  branch; the firmware's existing EXPORT writes defaults.
- The firmware changes above, the ARM-side timing, and anything on a radio.

## Checks run (2026-12-21, this branch)

- `cargo test --workspace --release`: 2038 passed, 0 failed, 31 ignored
  (the crate's own suite then had 25 tests; after the last change, its 26
  and the ffi library's 148, abi_guard included, were run again: all pass).
- `cargo clippy --workspace --all-targets -- -D warnings`: clean (and
  again for `chirp` + `shackbox-ffi` after the last change).
- ARM: `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`
  builds. RAM: **no static RAM** (no .data/.bss symbol from the import);
  work area 1075 bytes, lent by the caller; about 19.5 kB of code in the
  symbols naming `chirp` before the firmware's link (core's sort, at about
  20 kB for the two record types, was replaced by a small insertion sort).
- C: `make test` in `crates/shackbox-ffi/c` (with Open705 develop cloned
  next to the repo for the tests that need `modes.h`): every test passes,
  `test_chirp: ok (0 failed)` among them.
- Quick mutation check of the crate's tests (by hand, four mutants: the TX
  band check, the MHz parser, the repeat-location check, the RxDtcsCode
  column; a fifth, the DCS polarity letter, did not apply as written):
  every one made tests fail.

Not run: anything in the firmware (none changed), the simulator, a radio,
a file exported by CHIRP itself.
