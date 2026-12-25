# cloud/p25-trunk-check

More tests for the receive-only P25 Phase 1 trunk library (`crates/p25trunk`).
Tests, test helpers and this doc only: no library (`src/`) code was changed,
so the crate's behaviour and firmware footprint are unchanged. Receive only,
no decryption; the US cellular bands (824-849 and 869-894 MHz) are never
tuned, and new tests check that on every path.

Made-up systems, NACs, talkgroups and frequencies throughout, built with the
crate's own test-only P25 encoder (`tests/common/mod.rs`). No real P25
recording was used, and no P25 decoder source (OP25, SDRTrunk, DSD,
trunk-recorder) was read. The crate's sources are already cited in
`docs/PROVENANCE.md` (the opcode layouts at the `crates/p25trunk/src/tsbk.rs`
row, the cellular block at the `trunk.rs` row, the test encoder at the
`tests/common/mod.rs` row); no new external data was introduced, so
PROVENANCE needs no change.

## Built (tests only)

- `tests/common/mod.rs`: a `grant_update_explicit(svc, tx, rx, tg)` builder
  for the explicit group-voice-channel grant update (opcode 0x03), which was
  parsed by the library but never exercised by a test before.
- `tests/tsbk.rs` (new): 16 direct tests of `tsbk::parse` and the helpers,
  one for every decoded TSBK layout and the raw fall-through:
  - group voice grant (0x00), grant update (0x02) and explicit grant update
    (0x03, separate transmit/receive channels);
  - identifier updates: VU (0x34), TDMA (0x33, sets the Phase 2 flag) and the
    general IDEN_UP (0x3D) with its +45 MHz offset, 25 kHz spacing and
    bandwidth field decoded;
  - network (0x3B), RFSS (0x3A) and adjacent-site (0x3C) status;
  - the raw path that never guesses: a protected (encrypted) block, a
    non-zero manufacturer ID, and an unknown opcode each return `Tsbk::Raw`;
  - the `last` / `protected` / `opcode` / `mfid` readers; the service-option
    bits; `Channel::iden`/`number` splitting; `Iden::freq` from a channel
    number; and `Iden::freq` returning `None` (saturating, not wrapping) when
    the frequency does not fit in `u32`.
- `tests/trunk.rs` (4 new tests):
  - `explicit_grant_update_follows_the_transmit_channel`: the follower tunes
    the transmit channel (the site downlink a receiver hears), not the
    receive channel, then ends the call and returns to the control channel.
  - `explicit_update_locked_out_group_not_followed`: an explicit update for a
    locked-out talkgroup is reported but never tuned.
  - `explicit_update_into_cellular_is_refused`: an explicit update pointing at
    869.5 MHz is reported `Blocked` and never tuned.
  - `cellular_edges_refused_on_every_path`: 824.000, 849.000, 869.000 and
    894.000 MHz are blocked, not tunable, and refused as control channels;
    the frequencies just outside each block are allowed; an operator-added
    block cannot remove the cellular deny.

## Tested

All host tests pass (`cargo test -p p25trunk`, 8 suites):

- unittests (bch) 5; demod 6 (+1 ignored noise sweep); e2e 4; fec 3; fuzz 3;
  trunk 22 (was 18); tsbk 16 (new).
- `cargo clippy -p p25trunk --tests`: no warnings. `cargo fmt -p p25trunk
  --check`: clean. ARM release build (`--target armv7a-none-eabihf`): builds.

The new follower tests were checked to bite: changing `on_tsbk` to tune the
explicit update's receive channel instead of the transmit channel makes
`explicit_grant_update_follows_the_transmit_channel` fail (reverted at once).

## Size report

No `src/` code changed, so the crate's code/data/bss footprint is unchanged
from `b3-int`. Static sizes measured on this host (release, x86-64; the ARM
figures differ a little but the shape is the same):

| Type | Size |
| --- | --- |
| `trunk::Trunk` (the whole follower state) | 1424 bytes |
| `trunk::Event` | 16 bytes |
| `tsbk::Tsbk` | 16 bytes |
| `tsbk::Iden` | 16 bytes |

`Trunk` holds no heap and no `alloc`; it is a single value the firmware can
place in static RAM or lend from the heap. The release rlib is ~516 KB
(mostly debug info; the linked `.text` is far smaller). CLAUDE.md's estimate
for wiring P25 trunk into APP.BIN (+18 KB) is unaffected by this
tests-only change.

## Not done

- Nothing on a radio (no hardware in this session); no real P25 capture.
- No new TSBK opcodes were added to the library (only tests for the ones it
  already decodes). Opcodes the library still returns raw (unit registration,
  affiliation, SNDCP, patch groups, Phase 2 grants, and manufacturer-specific
  blocks) are by design: receive-only trunk following needs only the grant,
  identifier and status messages.
