# cloud/sntp: SNTP v4 client packet builder and parser

Task (Bruce, 2026-12-22): on branch `cloud/sntp`, library only (no sockets,
no network code), an SNTP v4 client's packet **builder** and **parser**: the
request packet, the reply fields, kiss-of-death codes, the leap indicator,
round-trip delay and offset maths, a sanity check against GPS time when both
exist, and the 2036 era rollover. `sbx_sntp_*`. `no_std`, no allocation,
host tests.

Claimed with an empty `cloud/sntp` pushed from master. No existing branch or
crate did this (checked `git ls-remote --heads origin 'cloud/*'` and
`crates/`: `tz` is the time-zone table, `hamclock` matched only on "clock";
no NTP/SNTP anywhere).

## Sources (read and cited, no program's source read)

- **RFC 4330**, "Simple Network Time Protocol (SNTP) Version 4" (2006): the
  48-byte datagram (section 4), the client's on-wire protocol and the
  delay/offset formulae (section 5), the kiss-of-death codes (section 8),
  and the bit-0 era convention (section 3).
- **RFC 5905**, "Network Time Protocol Version 4" (2010): the header layout
  (section 7.3), the field meanings and the on-wire timestamp arithmetic
  (section 8), and the kiss-code registry (section 7.4).

All field tables, codes and constants are rebuilt from the rules those
documents describe, in our own words; nothing is copied verbatim. Both are
IETF RFCs; added to `docs/PROVENANCE.md`.

## Built

`crates/sntp` (`no_std`, `#![forbid(unsafe_code)]`, no allocation, no float):

- **Request builder.** `build_request(out, transmit) -> Option<usize>` and
  `request(transmit) -> [u8; 48]`: a client datagram (leap 0, version 4,
  mode 3) with the client's current time written into the transmit field so
  the server echoes it as the originate timestamp.
- **Reply parser.** `parse(&[u8]) -> Result<Reply, Error>`: every header
  field decoded (leap, version, mode, stratum, poll, precision, root delay
  and dispersion as 16.16 `Short`, reference id, and the four 64-bit
  timestamps). Only the length is checked here (`Error::Short` under 48
  bytes); trailing bytes (an authenticator) are ignored.
- **Timestamps and arithmetic.** `Timestamp` (NTP unsigned 32.32 fixed
  point), `Duration` (signed 32.32, with `as_seconds`/`as_millis`/
  `as_micros` via i128 so they can't overflow). `delay`, `offset` and
  `timing` from the four timestamps (RFC 4330 section 5):
  `d = (T4-T1) - (T3-T2)`, `o = ((T2-T1) + (T3-T4)) / 2`. Differences use
  wrapping subtraction, so an era boundary between two timestamps is handled
  and nothing panics.
- **Kiss of death.** `Kiss` classifies the stratum-0 reference id: `DENY`
  and `RSTR` (`must_stop()`), `RATE` (back off), and `Other([u8;4])` kept
  verbatim. `Reply::is_kod`/`kiss`.
- **Validity (`check`).** The RFC 4330 section 5 client checks, given the
  transmit timestamp the request carried: server mode, version 3/4, the
  originate field must echo our send (anti-spoof `Bogus`), transmit not
  zero, stratum (0 -> `KissOfDeath`, 16 -> `Unsynchronised`, 17..=255
  -> `ReservedStratum`), and leap not "unsynchronised".
- **Era / Unix.** `Timestamp::from_unix`, `to_unix_secs` (plain era 0) and
  `to_unix_secs_era` (the RFC 4330 section 3 bit-0 convention: top bit of
  the seconds field set -> 1968..2036, clear -> 2036..2104, so a roughly
  right clock reads correctly through the 2036-02-07 rollover). Constants
  `UNIX_TO_NTP` (2208988800) and `ERA1_UNIX_BASE` (2085978496).
- **GPS sanity.** `gps_skew_secs(reply, gps_unix)` and
  `plausible_against_gps(reply, gps_unix, max_skew_secs)` compare the
  server's transmit time (era-aware) with a known-good GPS time.

C interface `crates/shackbox-ffi/src/sntp_if.rs`, header
`include/shackbox_sntp.h` (`sbx_sntp_*`, integers only, no float by value):
`sbx_sntp_request`, `sbx_sntp_parse` (into `struct sbx_sntp_reply`),
`sbx_sntp_delay_us`/`sbx_sntp_offset_us`, `sbx_sntp_to_unix`/
`sbx_sntp_from_unix`, `sbx_sntp_check` (return codes `SBX_SNTP_*`),
`sbx_sntp_kiss` (kind + 4 code bytes), `sbx_sntp_gps_skew_s`.

## Tested (PC only)

- `crates/sntp/tests/sntp.rs`, 15 tests: request bytes and round-trip
  through `parse`; a hand-built reply parsed field by field; the delay/
  offset worked example (T1=100.00, T2=150.25, T3=150.50, T4=100.75 ->
  delay 0.50 s, offset +50.00 s, computed by hand with exact
  quarter-second fractions), the signed (client-ahead) mirror, and an
  era-boundary case; the leap and mode bit fields; the kiss-of-death codes
  and a stratum-0 reply; every `check` fault named (bad mode, bad version,
  bogus, zero transmit, DENY kiss, stratum 16, reserved stratum, leap
  unsync); short/empty/junk packets refused and all-zero 48 bytes parsed
  then rejected (never panic); the fraction helpers; the era-0 conversion
  round-trip and the 2036 era rollover (era-1 start = Unix 2085978496, the
  top-bit split, era-0 vs era-aware disagreeing for an era-1 timestamp);
  and the GPS skew / plausibility check.
- `crates/shackbox-ffi/c/test_sntp.c` (Makefile target `test_sntp`): the C
  interface as the firmware would call it — request/parse, delay 500 ms /
  offset 50 s, a good reply accepted and a bogus one refused, a `RATE`
  kiss-of-death, the 2036 era conversion, and the GPS skew.

## Checks that ran (all passed)

- `cargo test -p sntp --release`: 15 passed, 0 failed.
- `cargo test -p sntp -p shackbox-ffi --release`: sntp 15, shackbox-ffi 169
  lib unit tests (incl. `abi_guard`, which scans `sntp_if.rs` and
  `shackbox_sntp.h` for floats across the C boundary) plus all ffi
  integration tests, 0 failed.
- `cargo clippy -p sntp --all-targets -- -D warnings`: clean.
- `cargo clippy -p shackbox-ffi --lib -- -D warnings`: clean.
- `cargo clippy --workspace -- -D warnings`: clean.
- `cargo build -p sntp --release --target armv7a-none-eabihf`: builds.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`: the
  whole library links for the ARM target with the new crate.
- `make -C crates/shackbox-ffi/c test` (Open705 cloned beside the repo):
  the full C host suite passes, including `test_sntp`.

Not run to completion: `cargo test --workspace --release` as one command
(the whole-workspace release test build exceeds the session's time limit);
the crates this change touches (`sntp`, `shackbox-ffi`) were tested in
release as above, and the workspace clippy covers every crate's compile.

## Left (not in this library-only task)

No sockets or network code: the firmware owns the UDP socket on the Wi-Fi
chip, sends the request bytes, times the send/receive (T1/T4) and reads the
server's time. Not here: a server-address list, ret/poll scheduling and
back-off on `RATE`/`DENY`, choosing an NTP server, and wiring the computed
offset into the radio clock / `tz` and `hamclock`. The crate is the packet
and arithmetic layer those would sit on.
