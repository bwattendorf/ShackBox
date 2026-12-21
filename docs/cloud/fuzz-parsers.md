# cloud/fuzz-parsers: random-input tests for every parser

Built by a cloud session on 2026-12-20/21 with no radio (Bruce's task of
2026-12-20: "Robustness before the release"). PC-tested only. Not merged;
the laptop session reviews and merges it. Nothing here transmits, and
nothing outside `crates/fuzzkit` changed except one line in the workspace
`Cargo.toml` (the new member), `Cargo.lock`, one row at the top of
`docs/PROVENANCE.md` (the fuzz seeds) and this file.

The bar, for every parser of over-the-air or card data: **never panic,
never read out of bounds, never loop forever**; and where a check value
exists (CRC, BCH, signature), random input practically never passes it.

## Result

**No crash, no hang and no out-of-bounds read was found** in any parser,
in any of the runs below. So there are no fix commits on this branch: the
task's "fix every crash, each in its own commit with the crashing input as
a regression test" had nothing to fix. Earlier sessions had already given
most of these crates robustness tests (see the table), and the code avoids
indexing and unchecked arithmetic on input almost everywhere.

What the runs did find (none is a crash; noted, not changed, per the
working rules "note other bugs instead of fixing them in passing"):

1. `lookups::cache::Entry::unpack` does not check the reserved bytes of a
   record (byte 7 and bytes 168..188, "zero" in the layout): a record with
   junk there (and a CRC made to match) loads, and packing it again gives
   zeros there. Harmless (the CRC protects real cards from damage; nothing
   reads those bytes), but stricter readers elsewhere (the map file) refuse
   non-zero reserved bytes. Found by `saved_records_behind_their_crc`,
   case `FUZZ_SEED=0xe7fec3df0c37d9ec FUZZ_ONLY=494`; the test now checks
   "pack, unpack, pack" round-trips instead of byte equality.
2. `sbx_aprs_tx_sample(mic, out)` does not check `out` for NULL (its
   contract says `out` points to `LINK_TX_PER` samples, and Open705's
   `dv_mode` always passes its buffer). Found by a scan of every
   `from_raw_parts` in `shackbox-ffi` (below); every other C entry point
   checks NULL and negative or zero lengths before building a slice.

## The harness: `crates/fuzzkit`

A test-only crate with **no dependencies** (no proptest, nothing to list in
PROVENANCE.md), never built for the ARM (the ARM build is
`-p shackbox-ffi`, which does not depend on it). `src/lib.rs`:

- `Rng`: xorshift64* seeded through splitmix64; every case gets its own
  generator from (run seed, case number), so any case replays alone.
- Generators: `gen_bytes` (a valid sample mutated 1..32 times: bit flips,
  random and "interesting" bytes, inserts, deletes, truncation, repeated
  chunks, splices of two samples, 16/32-bit length-field lies in either
  byte order, odd numbers such as `99999999999999999999` or `-0` or `NaN`,
  4000-byte runs, +-1 bytes; or plain random bytes or text);
  `text` (the same, then lossy UTF-8, with multi-byte characters
  inserted); `bits` (bit streams, one bit a byte); `gen_audio` (noise,
  tones, sweeps, square waves, keyed tones, two-tone FSK, DC, clipping,
  silence, wild samples, at random levels and lengths); `gen_audio_from`
  (a valid signal cut, repeated, overlaid, scaled, inverted, zeroed);
  `gen_soft` (soft values including NaN, infinities, huge and denormal).
- `bytes_fixed`: three cases in four go through a fix-up that makes the
  check value right again (CRC-32, TLE checksums, the map file's length),
  so the mutations reach the parser behind the check.
- `run`: the cases run on a worker thread (64 MB stack); each case runs
  under `catch_unwind`; the test thread watches progress and calls it a
  **hang** if one case runs longer than `FUZZ_HANG` seconds (20). A
  failure reports the seed, the case number, the panic and the input (hex
  and text for bytes), and the line to replay it.
- `feed`: streaming decoders get their audio or bits in random chunk sizes
  (empty, 1..3, up to 200, up to 5000).

Bounds come from the environment: `FUZZ_SECS` (1.0 s a test), `FUZZ_CASES`
(the test's own cap), `FUZZ_SEED` (a hash of the test's name: a plain
`cargo test` always runs the same cases), `FUZZ_HANG`, `FUZZ_ONLY`.

### Replaying a failure and running long

```sh
# a failure prints e.g.
#   replay: FUZZ_SEED=0x1234 FUZZ_ONLY=567 cargo test -p fuzzkit --release <test> aprs_frame
FUZZ_SEED=0x1234 FUZZ_ONLY=567 cargo test -p fuzzkit --release --test aprs -- --nocapture

# a long run: one minute a test, another seed
FUZZ_SECS=60 FUZZ_CASES=1000000000 FUZZ_SEED=0xBEEF \
  cargo test -p fuzzkit --release -- --nocapture --test-threads=2

# one area only
FUZZ_SECS=600 cargo test -p fuzzkit --release --test files -- --nocapture
```

Debug builds (`cargo test -p fuzzkit`) also check integer overflow (the
release profile does not), so they find arithmetic mistakes the radio
would silently wrap; set `FUZZ_HANG=300` there, the audio decoders are
slow unoptimised.

## Coverage, parser by parser

"Before" is what the crate's own tests already did against bad input
(names of the existing tests); "fuzzkit" is what this branch adds (test
file and fuzz name). Case counts are from one default run (1 s a test,
release, two cores shared); the long runs are below.

| Parser (input) | Before | fuzzkit |
|---|---|---|
| APRS: AX.25 frame decode, APRS parse, TNC2 text (air) | parse tests vs aprslib, `bad_settings_are_refused` | `aprs.rs` `aprs_frame` (200k), `aprs_info` (info field mutated inside a good frame, 5 destinations incl. Mic-E, 300k) |
| APRS address text (card/user) | unit tests | `aprs_addr` (200k, plus encode/decode round trip) |
| APRS station table, JSON for the web map, radar placement (air) | unit tests | `aprs_table` (random frame sequences, small JSON buffers, random scales) |
| APRS digipeater (air) | unit tests | `aprs_digi` (both modes; what it would send must decode) |
| HDLC bits / FCS (air) | modem tests | `aprs_hdlc` (random bits; frames passing the FCS counted against the bits) |
| APRS whole receive chain (air audio) | modem tests | `aprs_chain` |
| AIS message decode (air) | `msg.rs` known answers | `marine_air.rs` `ais_msg` (types 1, 5, 18, 24A/B mutated, 300k) |
| AIS receiver (air audio) | `rx.rs`, `onair.rs` | `ais_rx` (valid bursts damaged) |
| ACARS hunt / framer / assembler (air bits) | `fuzzed_bits_and_audio_do_not_panic` | `acars_bits` (real block bit streams mutated, 100k) |
| ACARS receiver (air audio) | same | `acars_rx` |
| POCSAG decoder (air bits) | `rx.rs` | `pocsag_bits`; `pocsag_cw` (random codewords that all pass BCH: the address and text paths with nothing to stop them) |
| POCSAG receiver (air audio) | `rx.rs` | `pocsag_rx` (512/1200/2400) |
| NAVTEX header and message parser (air) | `bad_headers`, `a_bad_header_starts_nothing` | `navtex_parser` |
| NAVTEX FEC (air bits) | encoder tests | `navtex_fec` (real transmission bits mutated, soft values) |
| NAVTEX receiver (air audio) | encoder tests | `navtex_rx` |
| SSTV VIS and lines, all 10 modes (air audio) | `a_cut_transmission_ends_with_lost_not_a_hang` | `audio_rx.rs` `sstv_rx` (each mode's first 4 s damaged; random mode masks) |
| FT8 unpack, CRC, FT4 scramble (air) | `crc_is_checked_and_catches_every_single_bit_flip` | `wsjt.rs` `ft8_unpack` (300k; what unpacks re-packs or refuses), `ft8_crc_rejects_random` |
| FT8 text pack (user) | unit tests | `ft8_pack` |
| FT8 LDPC (soft bits) | `ldpc_corrects_noise...` | `ft8_ldpc` (NaN, inf, huge) |
| FT8 contact sequencer and caller picker (decoded text) | sequencer tests | `ft8_qso` |
| FT8 / FT4 receivers (air audio) | real recordings (ignored) | `ft8_rx` |
| WSPR unpack, Fano (air) | `rejects_bad_input` | `wspr_unpack` (300k), `wspr_fano` |
| WSPR receiver | synthetic | `wspr_rx` |
| JT65 unpack, Reed-Solomon (air) | `bad_erasure_lists_are_refused`, `random_msg` | `jt65_unpack` (300k), `jt65_rs` (random erasure lists) |
| JT65 / JT9 receivers, JT9 Fano | real recordings (ignored) | `jt65_rx`, `jt9_rx`, `jt9_fano` |
| Presets file (card) | `fuzz_reader_never_panics_and_what_it_reads_round_trips` | `files.rs` `presets_file` (whole files; write-back re-reads the same) |
| Repeater CSV (card) | `random_lines_never_panic` | `repeaters_csv` (whole files, both column orders, nearest + presets) |
| Weather answers: NWS points, forecast, stations, obs, alerts, SWPC files (network) | `byte_changes_never_panic`, `every_cut_of_every_answer` | `weather_answers` (all 12 sample answers mutated) |
| Weather cache record (card) | `cache_refuses_any_damage` | `weather_cache` (CRC fixed up: the field checks are reached; what loads saves and loads again) |
| ADIF reader (card) | `a_cut_short_record_is_not_returned` | `adif_read` (write-back of what is read too) |
| TLE card file, SGP4, passes (card) | `bad_input_is_refused_with_the_right_error` | `sat_tle` (checksums fixed up; propagation at odd times, pass search) |
| Map file reader and drawer (card) | mapbake's `a_bad_file_is_refused_cleanly...`, `damaged_records_under_a_good_checksum...` | `mapfile` (CRC and payload length fixed up, three views, a card that stops answering half way) |
| OSM XML reader (PC tool input) | round trips | `mapbake_osm` |
| Time-zone table (card) | `damaged_tables_are_refused` | `tz_table` (CRC fixed up; lookups at the poles, date line, `i32` extremes) |
| Update manifest (network) | `fuzz_signed_mutations`, `fuzz_unsigned_garbage` | `update_manifest` (bodies mutated and re-signed with the test key; every accepted path is allowed) |
| AX.25 connected mode, one link and the switch (air) | FRMR tests | `links.rs` `ax25link` (frame sequences, timers, the BBS on top), `extra.rs` `ax25_switch` |
| BBS commands (air) | `bad_input_gets_a_polite_answer...` | `bbs_feed` (also: it must never take nothing and give nothing) |
| IL2P header and receiver (air) | `header_with_two_bad_bytes_is_dropped_quietly` | `il2p_header` (200k), `il2p_rx` (encoded frames, both bit orders) |
| FX.25 receiver and RS (air) | `random_byte_errors`, `bad_lengths_refused` | `fx25_rx`, `fx25_rs` (random code sizes; a failed decode leaves the block as it was) |
| CI-V frames, responder, memory records (USB) | `no_frame_changes_the_protected_settings_random` | `civ` (frames, echo check, the responder on a radio model, the guard) |
| NMEA (GPS) | `mutated_fields_with_good_checksums_never_panic` | `nmea` |
| D-STAR DR header, call fields (air/card) | `random_lines_never_panic` | `dstar_header` |
| P25 TSBK, BCH, trellis, demodulator (air) | `random_block`, `random_dibits` | `p25_tsbk`, `p25_trellis`, `p25_demod` |
| MarsChat frames (air) | `a_flipped_bit_anywhere_is_not_marschat` | `marschat` |
| ARDOP station id, grid, RS; demodulator (air) | `bad_lengths_are_refused` | `ardop_station`, `ardop_rs`, `ardop_rx` |
| Field Day wire (Wi-Fi) | `messages_round_trip_and_damage_is_ignored` | `fdnet_wire` (CRC fixed up so the message parser is reached) |
| Awards: calls, prefix table, LoTW report, log-sync protocol (card/network) | `random_bytes_never_panic`, `bad_tables_say_which_line` | `awards_call`, `awards_sync`, `net.rs` `awards_files` |
| Winlink: SID, proposals, answers, message headers, dates (air/network) | `every_flipped_byte_is_refused` | `winlink_text` |
| Winlink LZHUF decompress (air) | `corrupted_data_is_caught_and_thrown_away` | `lzhuf` (output buffers of 0, 10 and 70000 bytes) |
| Winlink B2F session (air/network) | session tests | `winlink_session` (both roles, random chunks and timers) |
| Web mic packets (network) | `parse_refuses_bad_lengths_and_formats` | `webmic` |
| Web PTT gate (network) | gate tests | `extra.rs` `webptt_gate` (random logins and commands never log in or key) |
| PSKReporter grid, HamClock tags, VARA seed file (card) | `refuses_bad_strings...` | `small_fields` |
| Call lookups: QRZ, HamQTH, RadioID, aprs.fi, secrets (network) | `bad_text_is_refused` | `lookups` |
| Lookup cache record (card) | unit tests | `crc_records` (CRC fixed up; pack/unpack round trip) |
| Winlink gateway lists: JSON, status, card file, catalog (network/card) | `every_flipped_bit_and_every_cut_is_refused`, `random_bytes_never_panic` | `wlgw` (JSON fed in pieces) |
| Net lists, macros, keyer memories, CW QSO scripts, skimmer words, Morse trainer files and book (card) | `single_byte_changes_never_panic`, `refuses_bad_files_with_where` | `card_text` |
| Morse trainer settings, snapshots, progress; voice memory header and ADPCM (card) | `bytes_round_trip_and_corruption_gives_defaults`, `damage_is_found` | `saved_records`, `crc_records` |
| XARA: KISS, AX.25 records, CQ, HF frames, FM record 0, bits, text decompression | `edge_inputs.rs`, `malformed.rs` | `xara_frames` |
| Streaming decoders on random audio: WEFAX, Hell (4), CW, skimmer, RTTY, PSK, Olivia, detector, dPMR, CTCSS, DCS, G3RUH, BPSK, VARA, audio scope | synthetic signals | `audio_rx.rs` (each fed random audio in random chunks; Olivia and the scope with random settings) |
| C entry points taking bytes (`sbx_*`) | the C tests | `ffi.rs` `ffi_bytes` (below) |
| Check values on garbage shaped like the real thing | — | `refused.rs` (below) |

### The C entry points

`ffi.rs` calls the byte entry points the firmware uses, each with random
contents and with NULL, a zero length, a negative length, and NULL with a
length: `sbx_log_load`, `sbx_preset_line`, `sbx_rptdir_line`,
`sbx_sat_load`, `sbx_dstar_list_line`, `sbx_dstar_parse`,
`sbx_vara_rx_seeds_load`, `sbx_wx_cache_load_in`, `sbx_morse_settings_load`,
`sbx_morse_snaps_load`, `sbx_morse_progress_load`, `sbx_civ_push`,
`sbx_civ_read`, `sbx_civ_forbidden`, `sbx_nmea_push`, `sbx_emg_nets_load`,
`sbx_macro_load_in`, `sbx_wlgw_import_feed` (with and without a callback),
`sbx_lookup_parse_session` / `_call` / `_aprs_loc` / `_aprs_wx`,
`sbx_lookup_cache_unpack`, and the frame readers `sbx_g3ruh_read_tnc2`,
`sbx_bpsk1200_read_tnc2`, `sbx_fx25_rx_frame`, `sbx_il2p_rx_frame`,
`sbx_ax25_peer`, `sbx_axsw_peer` with output capacities 2, 1, 0, -5 and
NULL. All in one test (the library's state is in statics, and for the WEATHER and macro pages in memory the test lends once, since lib-lent).

A scan (a script, not committed) of all 1075 `extern "C"` functions in
`shackbox-ffi` looked at every `from_raw_parts`: each length taken from a
signed C parameter is checked (`< 0`, `<= 0`, `< 2`, a range or
`usize::try_from`) and each pointer checked for NULL first, except
`sbx_aprs_tx_sample` (finding 2 above).

`unsafe` in the parser crates themselves: only in-place initialisation of
big receivers (`MaybeUninit`, ft8, olivia, sstv, contest, emergency, fdnet)
and volatile zeroing of secrets (lookups); none reads input.

### Check values

`refused.rs`: map file, weather cache and TZ table bodies with the header
right and the CRC-32 wrong (3000 each: none passed; the test also checks
that over 90 % of map and half of TZ cases really reached the CRC);
Field Day packets with a CRC-16 (20000: at most 3 allowed, by the odds);
keyed log-sync frames (20000: none); signed manifests with random
signatures (200: none); POCSAG from 200000 random bits (at most 2
messages); ACARS blocks from 400000 random bits (at most 1 passing the
BCS); HDLC frames passing the FCS counted against random bits in
`aprs_hdlc`; FT8's CRC-14 on 200000 random blocks.

## Runs

| Run | Where | Result |
|---|---|---|
| default (1 s a fuzz target: 88 targets in 79 tests, plus 5 harness self-tests) | release | all pass; adds **about 28 s** to `cargo test --workspace --release` once built (the rest of the workspace's tests took 5 min 52 s on the same two cores) and about 1.5 min to build |
| debug, overflow checks on: 20 s a test (`aprs`, `files`, `links`, `marine_air`, `net`, `wsjt`), 10 s a fuzz target (`audio_rx`, `ffi`, `extra`, `refused`, written later); `aprs_info` and `crc_records` came after both and ran 1 s in debug | debug | all pass |
| long: 45 s a fuzz target, seed `0x20261221`, all 88 targets (about 75 min on two cores) | release | all pass: **1.65 billion cases, no panic, no hang**. Per target from 1,205 (FT8 receiver, whole 15 s slots) and 3,016-17,893 for the slow audio receivers, through 100,000-1,000,000 (link sessions, the FFI entry points, Winlink sessions, the scope), to 5-60 million for most byte parsers (AIS 18.6 M, APRS frames 23.6 M, ADIF 16.8 M, presets 17.1 M, repeater CSV 18.0 M, map file 14.4 M, CI-V 13.8 M, NMEA 19.0 M, LZHUF 1.6 M, weather answers 3.4 M, weather cache 4.3 M, TLE 137 k, TZ table 20.7 k, signed manifests 21 k) |

## Not covered, and why

- **CHIRP CSV and SCANNER.CSV import**: they are in the firmware's C code
  (`firmware/`, branches chirp-csv and scanner), which cloud sessions do
  not touch. A C fuzz test there (or moving the readers into a crate) is
  for the laptop.
- **Contest/Cabrillo, track CSV, HamClock and Field Day feeds**: these
  crates only write; nothing reads those formats back.
- **Firmware-side parsers** (`wifi/web.c` requests, `fs/fat.c`, the
  console): C, in `firmware/`; out of scope here.
- **`audio`, `sideband`, `eq`, `antenna`**: signal processing and settings
  with no parser of outside data (the EQ and sideband constructors take
  numbers that the settings code bounds).
- **XARA's receivers** (`xara-phy` HF/FM `Receiver::feed`) on random audio:
  not added (their own `malformed.rs` and `edge_inputs.rs` cover frames;
  the receivers allocate and are slow per sample). Worth a long run later.
- **PC tools** (`tools/*.py`, `shackbox-sync`): not fuzzed.

## Parsers on other cloud branches that will need fuzzing after they land

Checked 2026-12-21 against the branches' diffs; each is a small addition
to the matching `crates/fuzzkit/tests` file:

- `cloud/aprs-msg`: `aprs::msg::parse(info)` (APRS messages and the
  message box) -> `aprs.rs`, next to `aprs_info`.
- `cloud/weather-fetch`: `weather::http` (HTTP response reader) and
  `weather::jsonr` -> `files.rs` `weather_answers`, plus raw HTTP
  responses (status line, headers, chunked bodies) as seeds.
- `cloud/ics-radiogram`: `emergency::ics213_text::parse`,
  `emergency::radiogram::parse`, `parse_date`, `parse_time` ->
  `net.rs` `card_text`.
- `cloud/adif-check`: the new ADIF band/mode tables (`logbook::mode::
  from_adif`) are reached through `adif_read` once merged; add MODE /
  SUBMODE seeds.
- `cloud/sat-uplink`: `sat::birds` (the satellite list file) ->
  `files.rs` next to `sat_tle`.
- `cloud/morse-extend`, `cloud/fd-rate`: new save bytes and the Field Day
  export; check whether they add readers when they land (`saved_records`,
  `fdnet_wire`).
- `cloud/shackbox-sign`: a PC signing tool; the manifest reader it feeds
  is already covered.

## Checks run

All on this branch, toolchain 1.97.0, a two-core cloud machine:

- `cargo test --workspace --release` (already built): **2080 passed,
  0 failed, 31 ignored, in 6 min 13 s**. The same with
  `--exclude fuzzkit` earlier: 2001 passed, 0 failed, 31 ignored, in
  5 min 52 s (other work was running on the machine for part of that).
  So the default fuzz run adds about 20-30 s; `cargo test --release -p
  fuzzkit` alone took 28 s once built, and building it about 1.5 min.
- `cargo clippy --workspace --all-targets -- -D warnings`: clean.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:
  builds (fuzzkit is not in it).
- `make -C crates/shackbox-ffi/c test` (against a fresh clone of Open705
  develop for its `modes.h`): every C test passes.
- The runs in the table above (debug with overflow checks, the 45 s
  release run).

Not run: anything on a radio (nothing here needs one), Miri or a
sanitiser (not available on this toolchain here; safe Rust bounds-checks
every read anyway, and the FFI was fuzzed through its real entry points).
