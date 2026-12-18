# cloud/p25-trunk: P25 Phase 1 control channel and trunk follower

Cloud session, 2026-12-18. No radio; everything below ran on a PC. Not
merged: the local session reviews and merges. Library only, **receive
only**: nothing in this crate or its C interface transmits. Part of the
ideas "Scanner mode" (phase 3, trunk tracking) and "800 MHz receive test
build and P25 trunk tracking" (step 2 and 3); it does not touch the
800 MHz front-end question (step 1, the bench sweep), which needs the
radio.

## What was built

- `crates/p25trunk` (no_std, no allocation, `libm` only):
  - `demod::Receiver`: FM discriminator in (24 kHz, 5 units a Hz). A
    one-symbol integrate filter (the receive half of C4FM's shaping); a
    frame-sync search on **every sample** (fit of the 24 sync symbols:
    at most 2 sign errors, squared error under 0.25 of the level, outer
    level over about 300 Hz; best of a run of matching samples), so a
    sync is found without waiting for the symbol clock; the sync's own
    fit gives the centre (frequency offset), the levels, the polarity
    (automatic or fixed) and the timing to a quarter sample; then a
    Gardner clock on symmetric transitions only (+3/-3, +1/-1; the
    others only add pattern noise at roll-off 0.2) through the frame.
    Status symbols dropped. NID through BCH(63,16) (11 bits corrected).
    TSDUs: up to three TSBKs, each deinterleaved, soft Viterbi, CRC; the
    last-block bit ends the frame. Voice frames reported by their NID only
    (the firmware's P25 voice decoder does voice).
  - `tsbk`: grant (0x00), grant update (0x02), explicit grant update
    (0x03), identifier updates (0x3D, 0x34, 0x33 as TDMA), network (0x3B),
    RFSS (0x3A) and adjacent site (0x3C) status. Anything else, any other
    manufacturer ID and protected blocks: `Tsbk::Raw`, never guessed.
  - `trunk::Trunk`: control channel list (8), talkgroups (64, priority,
    lockout, optional "follow unlisted"), NAC filter, identifier table
    (16). Grant for a wanted group -> "tune to f for group t"; call start
    on the first voice NID; terminator -> hang time (2 s) -> back to the
    control channel; no voice for 1.5 s -> back; control channel lost
    (3 s without a good TSBK) -> hunting the list (1.5 s each). Higher
    priority wins when two calls are granted in one TSBK. A call just left
    is not re-entered on grant updates for 3 s (a new grant is followed).
    **Encrypted**: a grant with the protected bit, or a voice algorithm ID
    other than 0x80 passed in by the voice decoder, is reported and
    skipped (and its later grant updates too, which carry no service
    options); nothing decrypts. **Phase 2** (TDMA identifier): reported,
    not followed. **Blocked**: 824-849 and 869-894 MHz are never tuned
    (and refused as control channels); more ranges can be added, the
    cellular ones cannot be removed. Events for the screen (16 queued,
    oldest dropped; grants once per group and channel per 3 s; undecoded
    TSBKs once per kind per 10 s, raw).
- `crates/shackbox-ffi`: `src/p25t_if.rs`, `include/shackbox_p25t.h`
  (`sbx_p25t_*`: settings, `sbx_p25t_rx`, `sbx_p25t_poll` for tuning,
  `sbx_p25t_voice_algid`, events, status, identifier table),
  `c/test_p25t.c`. Integers and pointers only (abi_guard covers both
  files). Static RAM: 2872 bytes (ARM build, `nm`).

## Tests that ran (all on synthetic signals)

`cargo test -p p25trunk --release`: 33 tests, 0 failed, 1 ignored (the
noise sweep, run by hand below).

- BCH: the generator rebuilt from minimal polynomials equals the
  published octal 6331141367235453; 0..11 random bit errors always
  corrected (2400 words, made with the encoder's own octal generator); 12..19
  errors: 1598 of 1600 refused, 2 decoded to another NID (the trunk's NAC
  filter is the guard).
- TSBK trellis: every single dibit error in every position and value
  corrected (20 blocks x 98 x 3); k random dibit errors, blocks
  recovered of 1000: 1: 1000, 2: 956, 3: 895, 4: 797, 5: 665, 6: 533,
  8: 303, 10: 152, 12: 56; **no wrong block ever passed the CRC**
  (12000 trials).
- Cross-check (scratch harness outside the repo): Open705's own MIT
  P25 decoder in `firmware/src/modes` run as a black box on our
  encoder's output: 100/100 TSBKs and 50/50 NIDs agree.
- Receiver, raised-cosine-over-sinc C4FM: clean stream, every block
  (30 frames, 1-3 TSBKs each); frequency offset +-200, +-500, +-1000 Hz
  all blocks; symbol clock +-50, +-200, +-500 ppm all blocks; inverted
  discriminator (and refused when polarity is fixed normal); 5 s of
  noise: 0 sync events; 10 s of random 4-level symbols: no TSBK; 37 ms
  and 3 ms cut out of two frames: 35 of 39 blocks, the rest only from
  the damaged frames, nothing false.
- Noise sweep (FM with complex Gaussian noise, 150 Hz offset, 300
  blocks each; CNR in the 24 kHz sample bandwidth, then the same in
  12.5 kHz): 4 dB (6.8): 46%, 6 dB (8.8): 94%, 7 dB (9.8): 98.7%,
  8 dB (10.8) and above: 100%.
- Trunk state machine (15 scripted tests): hunting and lock, site
  events, control lost, a call followed and back with hang, hang resumed
  by the other side, timeout with no voice, unlisted / locked-out,
  priority, encrypted by grant and by voice ALGID (and staying away),
  channel before its identifier, TDMA, blocked frequencies, wrong NAC
  and bad CRC ignored, raw and rate-limited unknown TSBKs (and a vendor
  opcode 0 never taken for a grant), the millisecond clock wrapping,
  list limits.
- End to end (4 tests): receiver + follower + a simulated radio
  switching between control and voice channel audio (CNR 14-16 dB,
  offsets, 30 ppm): tuned to the voice channel about 50 ms after the
  grant frame began, call start, clean end 2 s after the terminators, back to the
  control channel; encrypted voice left within 0.5 s; encrypted grant
  never tuned; faded control channel -> hunting after 3 s.
- C interface: `c/test_p25t.c` (struct sizes, settings, cellular refusal,
  grant -> tune, voice -> hang -> back, encrypted grant inverted, ALGID,
  control lost, stop) passes; the whole `make test` (30 programs) passes
  with `OPEN705=firmware`.
- Workspace: `cargo test --workspace --release` 951 passed, 0 failed, 27
  ignored; `cargo clippy --workspace --release --all-targets` no
  warnings; `cargo build -p shackbox-ffi --target armv7a-none-eabihf`
  builds.

## Not tested / not done

- **No real P25 recording** and **no radio**: only our own encoder's
  signals (with Open705's decoder as the one independent check of the
  coding). Real transmitters' shaping, the 705's discriminator scaling,
  polarity, filtering and squelch on P25 are unmeasured.
- **No 800 MHz front end**: whether the 705 hears 851-869 MHz at all
  (the harmonic-LO idea) is the bench sweep in CLAUDE.md, untouched here.
  The crate only follows what the radio can tune.
- Field layouts of the grant, update and status TSBKs are from memory
  (the identifier updates and service options were confirmed against a
  published application note; see docs/PROVENANCE.md).
- Not decoded: HDU / LDU2 encryption fields (ALGID, KID come from the
  firmware's voice decoder through `sbx_p25t_voice_algid`), link control
  grant updates on the voice channel, unit-to-unit and data grants,
  secondary control channels (SCCB), vendor TSBKs, multi-block (MBT)
  messages, Phase 2.
- One receiver: while on a call, other grants (even higher priority) are
  not seen.
- ARM time not measured (estimate: the per-sample sync fit is about 100
  float operations, a few MFLOP/s at 24 kHz).
- Nothing wired into the firmware or the site.

## For users (docs when it ships)

Listening rules differ: some US states restrict scanners in vehicles
(often with an amateur licence exemption) and some countries forbid
listening. Encrypted traffic is never decoded. The US cellular bands are
never tuned (47 CFR 15.121).
