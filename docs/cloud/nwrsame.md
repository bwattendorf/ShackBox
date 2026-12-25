# cloud/nwr-same — NOAA Weather Radio SAME / EAS decoder

Receive-only decoder for the SAME (Specific Area Message Encoding) header
NOAA Weather Radio and the Emergency Alert System send before a warning:
who sent it, what it is, which counties it covers, and when it was issued
and expires. Library, FFI, header, host C test and docs only; nothing
transmits, nothing connects to a server.

Source: **47 CFR § 11.31** ("EAS protocol"), a U.S. federal regulation
(public domain), read as the format source; the 1050 Hz attention tone
from the NWS's public description of NOAA Weather Radio. No decoder's
source was read (multimon-ng, dsame and the like are off-limits). Recorded
in `docs/PROVENANCE.md`.

## Built

- `crates/nwrsame` (`no_std`, no allocation, `libm` only):
  - `demod`: AFSK audio to bits. 520.83 bit/s, mark 2083.3 Hz (binary one),
    space 1562.5 Hz (binary zero). Two mixing oscillators and a sliding
    matched filter give `s = (em - es)/(em + es)`; one bit is read per bit
    period at the bit boundary (the window then covers the bit just ended).
    A second-order (PI) clock-recovery loop keeps the read instants on the
    tone edges. Reading exactly one bit per period keeps the three
    transmitted copies aligned for voting. Rates 8/12/16/24 kHz.
  - `frame`: bits to bursts. Finds the preamble (sixteen `0xAB` bytes),
    locks the byte boundary (least-significant bit first), collects the
    message bytes, and ends a burst at the next preamble, on carrier loss,
    or at the buffer limit.
  - `message`: a burst's bytes to a `ZCZC` header
    (`ORG`, `EEE`, up to 31 `PSSCCC` locations, `+TTTT` purge, `JJJHHMM`
    issue, `LLLLLLLL` station) or `NNNN` End Of Message. Location
    fields (`P`/`SS`/`CCC`), expiry (issue + purge, wrapping within a year),
    and a "covers my county" test (state match, `000` = whole state).
  - `tone`: a 1050 Hz Goertzel attention-tone detector with hysteresis.
  - `rx`: the whole receiver, with the **2-of-3 vote** — a byte is trusted
    only when at least two of the three copies agree (SAME has no
    checksum); the voted prefix stops at the first byte without agreement,
    and a header is emitted only if that prefix parses. A county filter
    sets a `for_me` flag.
- `crates/shackbox-ffi/src/nwrsame_if.rs` + `include/shackbox_nwrsame.h`:
  `sbx_nwr_init`, `sbx_nwr_push`, `sbx_nwr_flush`, `sbx_nwr_take` (fields +
  raw header text), `sbx_nwr_set_counties`, `sbx_nwr_counts`,
  `sbx_nwr_tone`, `sbx_nwr_level`, and a stateless `sbx_nwr_expiry`.
  Integers and pointers only (no float across the interface; in the
  `abi_guard` check). One task; a small static queue of 4 messages.

## Tested (PC only; no real recording was available)

- `cargo test -p nwrsame --release`: 17 tests, 0 failed.
  - Clean header round trip at 8/12/16/24 kHz; `NNNN` EOM; header then the
    1050 Hz tone then EOM (the tone is detected while present).
  - 2-of-3 vote recovers the header when one of the three bursts is
    corrupted; a lone burst is not trusted; three disagreeing copies are
    discarded.
  - County filter (`for_me` true/false); 0.2 % clock offset; full 31
    locations and a missing final dash; malformed headers rejected.
  - Noise alone decodes nothing.
  - SNR sweep (white noise, SNR measured in a 1 kHz band): every trial
    decodes at 20 dB and ~all at 10 dB; ~17/20 at 8 dB; marginal below.
    The per-bit band is about half of 1 kHz, so 10 dB here is well below a
    real NWR signal.
- `crates/nwrsame/src/message.rs`: 7 unit tests (parsing, locations,
  cover, expiry, EOM, malformed, 31 locations).
- Host C test `crates/shackbox-ffi/c/test_nwrsame.c`
  (`make -C crates/shackbox-ffi/c test_nwrsame && ./test_nwrsame`):
  builds SAME audio from the standard, pushes it in 20 ms pieces, takes the
  voted WXR/TOR header for two counties, exercises the county filter, the
  `NNNN` EOM and the expiry helper; struct layout checked. PASS.
- `cargo clippy -p nwrsame --release --all-targets`: clean. Builds
  `no_std` for `armv7a-none-eabihf`. `abi_guard` (no float across the C
  interface): pass.

## Size (measured)

- `size_of::<nwrsame::rx::Receiver>()` = 2200 bytes. The FFI static state
  (`nwrsame_if`) is that plus a 4-message queue (each message 160 bytes +
  268 bytes of raw text) and a 16-entry county list: about 4.0 KB of
  static `.bss`/`.data`. Code: the crate's own ARM object (dev, no LTO) is
  708 bytes of `.text`; most of the work is generic and inlines into the
  firmware's library at link time, so the exact linked code size was not
  isolated under the whole-library release LTO, but it is small (a few KB).

## Not done

- No firmware page, no SHARC/audio tap wiring, nothing on a radio (this is
  a cloud session with no radio). A firmware WEATHER/alert page would push
  the FM receive audio to `sbx_nwr_push` and show takes, with the county
  filter from a setting.
- The EAS two-tone attention signal (853/960 Hz) is not detected (only the
  NWR 1050 Hz tone); the SAME header decode is the same for both.
- Least-significant-bit-first byte order and the exact tone/baud are from a
  plain reading of 47 CFR 11.31 and are not verified against a real
  recording (none was available). The whole chain is unverified on real
  off-air SAME audio.
