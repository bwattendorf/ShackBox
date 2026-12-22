# cloud/p25-trunk-2: P25 Phase 1 trunk follower — receive-range guard + fuzz

Cloud session, 2026-12-22. No radio; everything below ran on a PC.
Receive only: nothing in `crates/p25trunk` or its C interface transmits,
and nothing here decrypts. Library/FFI only; not merged (the laptop
reviews and merges).

This branch builds on the P25 Phase 1 trunk follower that is **already on
master** (`crates/p25trunk`, `crates/shackbox-ffi/src/p25t_if.rs`,
`crates/shackbox-ffi/include/shackbox_p25t.h`, merged from the earlier
cloud/p25-trunk, commit 4cff20e8). The task that started this session
described cloud/p25-trunk as "stalled"; in fact its work was merged, so
this session did **not** rebuild the decoder. Instead it assessed the
merged crate against the task's requirements, found one requirement that
was genuinely missing, filled it with failing-first tests, and added the
parser fuzzing the task asked for. See `docs/cloud/p25-trunk.md` for the
original crate's full description and sources.

## What was already present on master (assessed, not rebuilt)

Checked each task requirement against the merged crate:

- TSBK extraction with its FEC and CRC: **present** (`demod.rs` C4FM sync,
  `bch.rs` NID BCH(63,16,23), `trellis.rs` rate-1/2 soft Viterbi +
  interleave, `crc.rs` CRC-16).
- Opcodes to follow calls: **present** (`tsbk.rs`): group voice grant
  (0x00), grant update (0x02), explicit grant update (0x03), identifier
  updates (0x3D IDEN_UP, 0x34 VU, 0x33 TDMA), network (0x3B), RFSS (0x3A)
  and adjacent-site (0x3C) status; anything else returned raw.
- Channel number -> frequency from the identifier updates, fixed 16-entry
  table: **present** (`Iden::freq`, `Trunk::channel_freq`).
- Tracker state machine (hunt/lock control channel, grant -> tune, hold,
  return, allow-list with priority, ignore other talkgroups): **present**
  (`trunk.rs`).
- Encryption reported and never tuned/decoded (protected bit, or voice
  ALGID != 0x80): **present**.
- Cellular frequency guard (824-849 and 869-894 MHz refused), with a
  ±1 Hz edge test: **present** (`is_blocked`, test
  `blocked_frequencies_never_tuned`: 849_000_000 blocked,
  849_000_001 not; 868_999_999 not, 869_000_000 blocked).
- C interface, header, C test, abi_guard: **present**.
- Fuzz of the receiver with random dibits / noise: **present** in
  `tests/demod.rs` and `tests/e2e.rs`.

## What this branch adds

One requirement was missing: the task asks to **"also refuse anything
outside the radio's receive ranges."** The merged crate had only the
cellular deny-list, no allow-list for the radio's tuner coverage. Added:

- `crates/p25trunk/src/trunk.rs`:
  - A receive-range **allow-list** (`MAX_RX = 6`): `add_rx_range(lo, hi)`,
    `clear_rx_ranges`, `in_rx_range(f)`, and `is_tunable(f)` =
    `!is_blocked && in_rx_range`.
  - Empty list = unrestricted (every frequency that is not blocked may be
    tuned). This keeps the library **radio-independent**: it cannot know a
    given radio's tuner limits, so the firmware installs them (see below).
    Once any range is set, only frequencies inside one are tuned.
  - Both tuning paths now use the guard: `add_control` refuses a control
    channel that is blocked **or** outside the receive ranges; `grants`
    refuses a voice channel that is out of range and emits a new
    `Event::OutOfRange { tg, freq_hz }` (parallel to `Event::Blocked`).
  - The cellular deny always wins: a frequency inside a receive range is
    still refused if it is in a blocked range.
- `crates/shackbox-ffi/src/p25t_if.rs` + `include/shackbox_p25t.h`:
  `sbx_p25t_rx_range_add(lo_hz, hi_hz)`, `sbx_p25t_rx_range_clear()`, and
  event kind `SBX_P25T_EV_OUT_OF_RANGE` (12). Integers only; no float
  crosses the C ABI (abi_guard passes).

### The guards (always on)

- **Cellular (deny, cannot be removed):** 824-849 and 869-894 MHz are
  never tuned or requested, from `Trunk::new`, whatever else is set
  (47 CFR 15.121).
- **Receive ranges (allow, firmware-set):** once the firmware calls
  `sbx_p25t_rx_range_add` with the radio's real coverage, any computed
  grant frequency or control channel outside it is refused. For the
  IC-705 that is 0.03-200 MHz and 400-470 MHz, so 700/800 MHz P25 (which
  the IC-705 cannot receive natively) is refused — not merely unreachable.
  Other radios reconfigure with `rx_range_clear` + `rx_range_add`.
- **Operator blocks:** `sbx_p25t_block_add` adds more deny ranges on top.

Note: the IC-705 cannot receive 700/800 MHz natively; this crate is for
VHF/UHF P25 (and any future receive range). The test fixtures use made-up
800 MHz frequencies only to exercise the decoder; on the real radio the
firmware's receive-range guard refuses them.

## Tests added (all pass; failing-first)

`crates/p25trunk/tests/trunk.rs`:
- `rx_range_edges_and_combines_with_blocked`: ±1 Hz edges of two ranges
  (143_999_999 out, 144_000_000 in, 148_000_000 in, 148_000_001 out,
  etc.); the list fills at `MAX_RX`; an empty range (`hi < lo`) refused; a
  frequency inside a receive range is still refused if it is cellular.
- `control_outside_rx_range_refused`: `add_control` refuses a 700/800 MHz
  control channel when a UHF receive range is set, accepts one inside,
  and `clear_rx_ranges` restores unrestricted (cellular still blocked).
- `grant_outside_rx_range_is_not_tuned`: control channel inside a UHF
  range; a grant whose voice channel lands outside it is not tuned and
  raises `OutOfRange`; a grant inside the range is followed.

`crates/p25trunk/tests/fuzz.rs` (new, the task's "fuzz every parser"):
- `tsbk_parse_never_panics_on_junk`: 300k random 12-byte blocks through
  `tsbk::parse` and the accessors.
- `follower_survives_junk_and_never_tunes_a_forbidden_frequency`: 400k
  random frames (NidFail / random Nid / random Tsbk bytes + ok flag) and
  random voice ALGIDs into a configured `Trunk`, polled throughout; the
  invariant checked on **every** tuning request is `t.is_tunable(freq)`,
  so no junk input can ever make it tune a blocked or out-of-range
  frequency.
- `receiver_survives_random_discriminator`: 600k random discriminator
  samples straight into `demod::Receiver`, routed on to the follower; the
  whole receive-and-parse chain survives and the tunable invariant holds.

`crates/shackbox-ffi/c/test_p25t.c`: a receive-range block
(`rx_range_add` inside/outside, `rx_range_clear`, cellular still refused).

These are failing-first: the rx-range tests reference API and an event
that did not exist before this branch, and the behavioural tests fail
without the `add_control`/`grants` guard wiring.

## Checks run on this PC (2026-12-22)

- `cargo test -p p25trunk --release`: 39 passed, 0 failed, 1 ignored (the
  demod SNR sweep, `--ignored` only).
- `cargo clippy -p p25trunk --all-targets --release -- -D warnings`
  (default): clean. `cargo clippy -p shackbox-ffi --release`: clean.
- `cargo test -p shackbox-ffi --release --lib`: 163 passed (incl.
  `abi_guard::no_float_arguments_or_returns`).
- `cargo build -p p25trunk --release --target armv7a-none-eabihf`: ok.
- `cargo build -p shackbox-ffi --release --target armv7a-none-eabihf`: ok.
- C test: built with `cc -std=c11 -Wall -Wextra -Werror` against
  `libshackbox_modes.a` and run: `p25t: ok (0 failures)`.
- **Not run this session:** the full `cargo test --workspace` (time); the
  two pre-existing master failures noted in CLAUDE.md (`ais`
  `other_types_give_type_and_mmsi`, `update --test memory`) are unrelated
  to this crate and untouched here.

## Memory (ARM)

Both the follower and the receiver are caller-held, not static:
`Trunk` 1424 B, `demod::Receiver` 1536 B (host sizes; ARM similar). The
rx-range addition is 56 B inside `Trunk` (6 × (u32,u32) + a length). The
crate's only static is the BCH GF(64) table (~190 B).

## Sources

No new external source for this branch: the receive-range allow-list is
our own policy, recorded in `docs/PROVENANCE.md`. The IC-705's receive
coverage (0.03-200 and 400-470 MHz) is from its published specification.
The decoder's TIA-102 sources are unchanged from the original crate
(`docs/cloud/p25-trunk.md` and `docs/PROVENANCE.md` rows for
`crates/p25trunk`): public write-ups of TIA-102.BAAA (C4FM, frame sync,
NID/BCH, trellis, interleave, CRC) and TIA-102.AABC (TSBK opcodes), plus
gophertrunk.org and a Viavi/Aeroflex application note, all cited there.
**No P25 decoder source code (OP25, SDRTrunk, DSD/DSD-FME,
trunk-recorder, Unitrunker) was read.**

## What the firmware scanner must do next (not in this branch)

- Call `sbx_p25t_rx_range_add` at start-up with the radio's receive
  ranges (IC-705: 0.03-200 and 400-470 MHz), so the guard is active; the
  cellular deny is already always on.
- Feed `sbx_p25t_rx` the FM discriminator of whatever the radio is tuned
  to (24 kHz, 5 units a Hz); act on `sbx_p25t_poll` tune requests
  (retune, then keep feeding); drain `sbx_p25t_event` to the screen,
  showing `OUT_OF_RANGE` and `BLOCKED` plainly.
- Feed `sbx_p25t_voice_algid` from the firmware's own P25 voice decoder so
  an encrypted header leaves the call. (This crate reports voice frames
  only by their NID; it decodes no voice and no encryption.)
- A talkgroup allow-list / lockout / priority UI, a NAC filter, the hunt
  and hang timings, and the control-channel list from a card file.

## Not done / not in scope here

- Nothing on a radio or a real P25 system: PC-tested on the crate's own
  test-only encoder and synthetic C4FM only.
- No Phase 2 (TDMA) voice: Phase 2 channels are reported (`Event::Phase2`)
  and not followed. No data (PDU) decode. No voice or encryption decode of
  any kind.
- The 800 MHz front-end question (the bench sweep, whether the IC-705 can
  hear a tower by harmonic mixing) is a radio task, untouched here; if a
  future build ever opens an 800 MHz receive range, the cellular deny and
  these guards still apply.

## Listening laws

Receive-only. Whether it is lawful to listen to, record or divulge public
safety or other radio traffic varies by state and by country (some US
states restrict mobile scanners, often with a licence exception; some
countries forbid listening or divulging). The firmware/docs should say so;
this crate decodes nothing encrypted.
