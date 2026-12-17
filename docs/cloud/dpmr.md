# cloud/dpmr: dPMR receive

Built by a cloud session on 2026-12-17 with no radio. PC-tested only, on
signals from a test-only encoder. Not merged into master; Bruce's local
session reviews and merges. **Receive only.**

## What was built

- `crates/dpmr` (no_std, no allocation, `libm` only), from ETSI TS 102 658
  V2.3.1 (frames, syncs, channel codes, FEC) and TS 102 490 V1.8.1 (4FSK):
  - `coding`: CRC7 (x^7+x^3+1), CRC8 (x^8+x^2+x+1), the shortened (12,8)
    Hamming code with single-error correction, the x^9+x^5+1 scrambler,
    the 12x6 and 12x10 interleavers, and the CCH (41 bits), MI/HI (72) and
    END (17) codings.
  - `fields`: Header (Message_Type; for types 0-2 called/calling IDs,
    mode, version, format, emergency, MI_TYPE, MI_DET), CCH (frame number,
    12 ID bits, mode, version, format, emergency, 18 bits slow data), END
    (end type, ARQ, Tx_Wait, status).
  - `rx::Receiver`: FM discriminator at 24 kHz (5 units a Hz) through a
    root raised cosine (alpha 0.2) into a ring; hunts FS1, FS4 (packet
    header), FS2 and FS3 by Pearson correlation, so carrier offset and
    discriminator gain do not matter; the sync's least-squares fit gives
    the symbol levels; frames are read every 10 samples. Inside a call the
    channel code of frames 2 and 4 and the next FS2/FS3 are looked for at
    the predicted place (+-3 samples) and re-time the symbol clock.
    Events: Header (with channel code 0-63), Frame (frame 0-3, CCH, CRC
    result, channel code, and the four 72-bit TCH blocks **as received**:
    raw AMBE+2 voice frames with their own FEC, for a vocoder; none here),
    Ids (called/calling from a superframe whose four CCHs passed: late
    entry), End, Lost. Noise is kept quiet: headers that fail both CRCs
    are not reported, late entry needs a CCH that passes with no
    uncorrectable block and a fitting frame number, and an END outside a
    call must pass its CRC. `Receiver` is 6632 bytes and `const`, so it
    can live in a static.
  - `channel_code_for(freq, raster_6k25)`: clause 6.1.5.1.
- `crates/shackbox-ffi`: `src/dpmr_if.rs`, `include/shackbox_dpmr.h`
  (`sbx_dpmr_init/set_invert/push/read/counts/cc_for_freq`; one
  132-byte event struct), `c/test_dpmr.c`, `tests/dpmr_e2e.rs`. Integers
  and pointers only; `abi_guard` covers both files. No `dv_mode`.

## Tests that ran (all pass)

- `cargo test --workspace --release`: 107 test binaries, 594 tests, 0
  failed (20 in `crates/dpmr/tests/dpmr.rs`, 1 in
  `crates/shackbox-ffi/tests/dpmr_e2e.rs`).
- `cargo clippy --workspace --all-targets`: no warnings.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`: ok.
- `make -C crates/shackbox-ffi/c test` (with a clone of Open705 for
  `modes.h`): all C tests pass, `test_dpmr` included (struct layout and
  offsets, channel codes, 10 s of noise gives no events).

`crates/dpmr/tests/dpmr.rs`:
- Syncs and all 64 channel codes use only the +-3 symbols, codes
  distinct (minimum distance 3 bits), FS4 is FS1 negated; symbol map;
  preamble.
- Hamming parity equals every row of table 7.2 and is linear; every
  single error in every byte's block corrected.
- Interleavers match the clause 7.4 text ([1,13,25,...] out; the receive
  example for 12x10 is printed as "1, 11, 22, 33" in the standard, the
  matrix gives 1, 11, 21, 31: the test follows the matrix).
- Scrambler: period 511, 256 ones (maximal length), self-inverse.
- 500 random CCH/MI/END: round trip; a 6-bit burst in a CCH and a 10-bit
  burst in an MI corrected; END decoded from its second copy when the
  first is wrecked.
- Channel code from frequency (6.25 and 12.5 kHz rasters, off raster,
  64 consecutive channels give 0..63).
- Receiver, whole calls (header, 1-6 superframes, END): exact header,
  every CCH, every TCH bit, IDs and END, channel codes 0, 17, 63; one
  sample at a time and in blocks; carrier offset -600 and +450 Hz;
  discriminator gain 0.6 and 1.4; transmitter clock +-200 ppm; all three
  together; inverted discriminator (and the invert setting); END fields;
  late entry 1.5 superframes in (4 whole superframes and their IDs);
  packet header by FS4; Connection_Request header + END; a call cut off
  mid-superframe gives exactly one Lost.
- Noise alone (60 s each at 100, 400, 1500 and 4000 Hz RMS): no events.
- Noise sweep (white noise on the discriminator, RMS Hz per 24 kHz
  sample; symbols are +-350/+-1050 Hz), 6 calls of 5 superframes each:

  | noise RMS | headers | CCH ok | ENDs | raw TCH BER |
  |---|---|---|---|---|
  | 200 Hz | 6/6 | 120/120 | 6/6 | 0 % |
  | 400 Hz | 6/6 | 119/120 | 6/6 | 0.39 % |
  | 600 Hz | 4/6 | 85/120 | 6/6 | 2.9 % |
  | 800 Hz | 0/6 | 23/120 | 4/6 | 6.6 % |
  | 1000 Hz | 0/6 | 5/120 | 0/6 | |

## Not done / not tested

- **Never run on a real dPMR signal, recording or radio.** No recording
  was available. The receiver and the test encoder share this session's
  reading of the standard, so a misreading would not show up here.
  Points the standard leaves open, chosen here (check first on a real
  signal): CRC start value 0, first bit first, no final inversion; the
  scrambler's output stage (s9 XOR s5, Fibonacci), restarted for each
  field; the END frame scrambled once over 72 bits or per 36-bit copy
  (both are decoded); MI field positions for Message_Types 0-2; voice
  TCH not scrambled (TS 102 490 scrambles only the CCH for voice, but
  CCH and TCH together for type 2 data: data TCH is handed out still
  scrambled).
- Real FM noise (clicks, fading) is not white Gaussian noise; the sweep
  above is only a comparison point.
- Channel code 28 is 1 bit from FS3 and code 3 is 2 bits from FS2, so in
  a call on those codes a hunting receiver can mistake a CC frame for a
  sync; the CRC checks stop that from reaching the events, but late entry
  may take a superframe longer.
- Not decoded: other Message_Types' parameters (raw bits given), slow
  data contents, data payloads (types 1-3), appended data, Mode 3 beacon
  channel and SYScast, the x/sin x receive filter, the vocoder (AMBE+2 is
  not in this crate or library).
- No firmware wiring (the discriminator feed and a screen); no ARM timing
  measured (about 81 multiply-adds a sample for the filter plus three
  correlations a sample while hunting).
