# cloud/dsc — marine Digital Selective Calling receive (ITU-R M.493)

Branch `cloud/dsc`, from `b3-int`. Library, FFI, C test and docs only; no
`firmware/`, `site/` or `CLAUDE.md` changes. Receive only: nothing keys a
radio or connects to anything.

## Source

Written from ITU-R M.493-8 (02/97), "Digital selective-calling system for
use in the maritime mobile service", Annex 1, read from the ITU's free PDF
(`R-REC-M.493-8-199702-S!!PDF-E`) on 2026-12-24. Symbol numbers and rules
are typed as facts in our own words; no code copied. No GPL decoder source
(fldigi, multimon-ng, YADD or any other) was read. Recorded in
`docs/PROVENANCE.md`.

## Built (`crates/dsc`, `no_std`, no allocation)

- `code.rs`: the 10-unit character. 7 information bits sent lowest first,
  then 3 check bits highest first carrying the count of B (binary-0)
  elements; `encode`/`decode` with the check. Every value round-trips and
  every single flipped bit (information or check) is detected (tested).
- `demod.rs`: the FSK demodulator for both channels — MF/HF (100 Bd,
  170 Hz shift) and VHF channel 70 (1200 Bd, 1300/2100 Hz, an 800 Hz
  shift), B the higher tone. Two matched-filter tone sums, a zero-crossing
  then Gardner-style clock loop, and an AFC (±60 Hz). Rates 8000/12000/
  16000 Hz. The timing/AFC loops are our own.
- `frame.rs`: elements to a call. Finds the phasing grid (two consecutive
  RX count-down characters with a DX 125 between), reads a character every
  ten elements, combines the DX and RX (four-character) copies preferring
  the DX copy when its check passes, detects the end-of-sequence character,
  and verifies the error-check character (even vertical parity). Only a
  call whose error check passes is emitted.
- `message.rs`: the call's fields — format specifier, category, called and
  sender MMSI (ten digits, five characters), geographic area (raw),
  distress nature/position/time, first and second telecommands, raw
  message (frequency/channel or distress subsequent-communication),
  end-of-sequence; the named tables. MMSI/position/time decoders with the
  all-nines "no position" and 8888 "no time" conventions.
- `rx.rs`: audio in, decoded calls out.

## FFI (`crates/shackbox-ffi`)

- `src/dsc_if.rs` + `include/shackbox_dsc.h`: `sbx_dsc_*`. Caller-lent work
  area (like NAVTEX), `sbx_dsc_rx_init(channel, rate, center)`,
  `sbx_dsc_rx_push`, `sbx_dsc_rx_poll` into a `struct sbx_dsc_call`, plus
  state/afc/syncs/calls. Integers and pointers only; `abi_guard` passes (no
  float across the C interface).
- `c/test_dsc.c`: builds a call's FSK audio in C (from the standard, not the
  library) for MF/HF and VHF and a distress call, pushes it through the C
  interface and checks the decoded fields, plus the work-area lifecycle and
  `rx_init` validation. In the `c/Makefile` `test` target; passes.

## Tested (PC only; nothing on a radio, nothing on real DSC audio)

- `cargo test -p dsc`: 18 unit + 9 integration checks pass.
- Round trips on synthetic audio from a test-only transmitter: individual
  routine and distress calls, MF/HF and VHF, at 8000/12000/16000 Hz; a
  DX-copy mutilated and repaired from the RX copy; mistuning ±40 Hz (AFC);
  a clock ±0.3 %.
- **Noise alone decodes nothing**: 80 trials of pure Gaussian noise (both
  channels) produced zero false calls; and across the whole SNR sweep the
  error check never passed a wrong call.
- SNR sweep (decode rate, 40 trials each), measured:
  - MF/HF (100 Bd, SNR in 510 Hz): 100 % down to 6 dB, 97 % at 4 dB,
    65 % at 2 dB, 0 % at 0 dB.
  - VHF (1200 Bd, SNR in 2400 Hz): 100 % down to 10 dB, 95 % at 8 dB,
    30 % at 6 dB, 0 % at 4 dB. (The short 1200 Bd element needs a stronger
    SNR, as expected.)

## Size (ARM Cortex-A9, armv7a-none-eabihf, opt-level "s", LTO off)

- Code: `.text` 7496 B + `.rodata` 492 B ≈ 7.8 KiB (LTO in the firmware
  build shrinks this further).
- RAM: no static `.bss`; the receiver state (~3.0 KiB: demodulator 2712 B,
  framer 272 B) lives in the caller-lent work area while the DSC page is
  open.

## Not done

- No firmware page, menu, SSB/FM audio tap or on-radio test — library,
  FFI and PC tests only (this is a cloud branch).
- Not tested on any real DSC recording or on the air; figures are from
  synthetic audio only. No real recording was available in this session.
- Parsed fully: format, category, MMSI addresses/self-id, distress nature/
  position/time, first/second telecommand, end-of-sequence, error check.
  The frequency/channel elements (§ 8.2.2, Table 13) and the distress
  subsequent-communication field are kept as raw characters, not decoded
  into frequencies/channels.
- Reversed polarity (tones swapped) is not handled (DSC tones are fixed by
  the standard, so this is not expected on a correctly tuned receiver).
- Expanded-position and other M.1080 tenth-digit uses are not interpreted.
