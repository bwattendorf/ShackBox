# RC1 job 19 — Trunking and P25 Phase 2 voice

Branch `cloud/rc1-19-trunking` (from `cloud/b4-rc-next`). Receive only, clear
calls only. Nothing here keys or transmits; `drivers/tx_guard.*` and the other
transmit/safety code are untouched. All work is in `shackbox-modes` crates and
the C interface, host-tested; the cloud cannot do the ARM build or a radio
test.

## What the job asked

> **19 Trunking and P25 Phase 2 voice.** DMR and NXDN trunking to listen, and
> Phase 2 voice as far as published documents allow. Receive only, clear calls
> only. No settings bytes: the scanner's own file.

## What was already there (so it was not rebuilt)

- **P25 Phase 1 trunk following** — `crates/p25trunk` + `sbx_p25t_*`
  (`include/shackbox_p25t.h`), with the firmware driver `src/app/p25_trunk.c`
  reading `TRUNK.CSV`. Done before this job.
- **P25 Phase 2 (TDMA) voice framing** — `crates/p25p2` + `sbx_p25p2_*`
  (`include/shackbox_p25p2.h`). The crate recovers the two-slot superframe,
  the MAC signalling (talkgroup, source, encryption flags) and the 72-bit
  voice frames; it stops at the frames and never runs the half-rate AMBE+2
  vocoder (patent/licence), and encrypted calls are reported and muted. This
  is "Phase 2 voice as far as published documents allow"; see
  `docs/cloud/p25-phase2.md` for its modelled edges. **No change was needed.**
- The firmware's DMR layer-2 (`src/modes/dmr_l2.*`: SYNC, Slot Type,
  BPTC(196,96)) and NXDN receive already turn a control-channel burst into the
  decoded signalling block. So the missing part was the **trunking layer**
  (control-channel messages + a follower), not the physical/FEC layer.

## What is built (this job)

Four new crates and two C interfaces, all host-tested.

### `crates/trunkfollow` — the shared receive-only follower

Protocol-independent following logic, modelled on `crates/p25trunk`'s
follower so P25, DMR and NXDN all behave the same (and an IC-7110 port
inherits it):

- control-channel list, hunt and lock, lost-and-hunt;
- wanted-talkgroup allow/deny list with priority, and an "unlisted" switch;
- grant → tune to the voice channel → stay for the call → hang → return;
- a channel-plan resolver (`Plan`): `base + (channel - offset) * spacing`
  plus an exact table, all checked arithmetic (out of range → "no plan",
  never a panic or a wrong frequency);
- blocked ranges (US cellular 824-849 / 869-894 MHz always, 47 CFR 15.121)
  and the radio's receive ranges; every tune is gated;
- timers (hang, no-voice timeout, control-lost, hunt dwell, recent-call),
  each refused if out of range, never clamped;
- a "recent call" guard so a call just left is not re-followed at once.

The protocol layer drives it with `cc_activity`, `grant`, `voice`,
`voice_end`, `voice_encrypted`, `poll`, and reads `take_tune` / `next_event`
/ `counts` / `state`.

### `crates/dmrtrunk` — DMR Tier III control channel

- `crc.rs`: the CSBK CRC (CRC-CCITT 0x1021, init 0, over the 80 info bits,
  XOR a data-type mask).
- `csbk.rs`: the CSBK opcodes (C_ALOHA, C_BCAST, PV/TV/BTV/PD/TD_GRANT,
  P_CLEAR, Preamble, …) and the common grant layout (LPCN, timeslot, target,
  source). Anything else is returned raw.
- `trunk.rs` (`DmrTrunk`): CSBK in → aloha/broadcast as control activity,
  voice grants resolved through the plan and followed (with the timeslot),
  data grants observed not followed. A DMR grant has no privacy bit, so
  encryption is found on the payload channel's embedded Link Control
  (`dmr_lc_privacy`); `voice_encrypted` leaves the call.

### `crates/nxdntrunk` — NXDN Type-C control channel

- `crc.rs`: the RCCH message CRC (CRC-CCITT 0x1021, init 0xFFFF, over the 72
  info bits).
- `rcch.rs`: the RCCH opcodes (VCALL/VCALL_ASSGN/DCALL/DCALL_ASSGN/
  SITE_INFO/SRV_INFO/…) and the voice/data grant and site messages. NXDN is
  single-slot FDMA, so no timeslot.
- `trunk.rs` (`NxdnTrunk`): site/service as control activity, voice grants
  resolved through the plan and followed, data grants observed; the grant
  cipher bit and a traffic-channel encryption indicator both skip the call.

### The C interface (`crates/shackbox-ffi`)

- `sbx_dmrt_*` (`include/shackbox_dmrt.h`) and `sbx_nxdnt_*`
  (`include/shackbox_nxdnt.h`): init/config (control channels, talkgroups,
  band plan, ranges, timers), feed a decoded CSBK/RCCH, mark
  voice/terminator/encrypted on the payload channel, `poll`, and take the
  tune / events / status. Integer and pointer only; both added to the
  `abi_guard` no-float-by-value check. One task.

## Test results (host, `cargo test`; the cloud cannot build for ARM)

| crate / test | checks | result |
|---|---|---|
| `trunkfollow` unit (the `Plan` resolver) | 6 | 0 failed |
| `trunkfollow` `tests/follow.rs` (the follower) | 18 | 0 failed |
| `dmrtrunk` unit (`crc` 3, `csbk` 5) | 8 | 0 failed |
| `dmrtrunk` `tests/e2e.rs` (grant→voice→return, lockout, encrypted, bad CRC, no-plan, alt mask, 20k-message fuzz) | 8 | 0 failed |
| `nxdntrunk` unit (`crc` 2, `rcch` 3) | 5 | 0 failed |
| `nxdntrunk` `tests/e2e.rs` (same shape + 20k-message fuzz) | 7 | 0 failed |
| `shackbox-ffi` `tests/trunk_ffi_e2e.rs` (a whole call through `sbx_dmrt_*` / `sbx_nxdnt_*`, struct sizes, null-pointer safety) | 2 | 0 failed |
| `shackbox-ffi` lib incl. `abi_guard` (whole crate) | 238 | 0 failed |

New host checks for this job: **54** (plus the whole `shackbox-ffi` lib still
238/0, the `abi_guard` now covering the two new interfaces). `cargo clippy`
and `cargo fmt --check` clean on `trunkfollow`, `dmrtrunk`, `nxdntrunk` and
`shackbox-ffi`. Each test fails before its code: the crates did not exist.
The two fuzz tests feed 20,000 random blocks each and assert no panic and no
tune of a blocked frequency.

No test contacts any network. No real call sign, radio ID or recording is
used; all talkgroups, units, channels and frequencies in the tests are made
up. No GPL/LGPL/AGPL or decoder source was read (see provenance below).

## Sources and clean-room (added to `docs/PROVENANCE.md`)

- DMR Tier III CSBK opcode values and the grant layout: the public
  documentation pages `gophertrunk.org/reference/dmr-csbk-payloads/` and
  `gophertrunk.org/blog/deep-dives/dmr-end-to-end-08-tier3-trunking/` (read
  2026-12-26), which cite ETSI TS 102 361-4 §7; the CSBK header and CRC from
  ETSI TS 102 361-1 §B.3.11.
- NXDN Type-C RCCH opcodes, the 8/64/16 message structure and the CRC
  convention: `gophertrunk.org/reference/nxdn-cac/` (read 2026-12-26), citing
  the NXDN Technical Specification Part 1.
- Only those documentation **web pages** were read, as with `crates/p25trunk`
  / `crates/p25p2`. No trunking/decoder source (OP25, SDRTrunk, DSD,
  trunk-recorder, GopherTrunk's own Go) was read. The follower, the plan and
  all FEC/CRC computations are ShackBox's own, rebuilt from the stated rules.

### Modelled (flagged in the source), to confirm on the radio

Following the precedent set by `crates/p25p2`, fields the public pages do not
pin down use self-consistent stand-ins so the chain is testable end to end,
with the logic around them being the real protocol:

- **DMR CSBK CRC mask** — public write-ups disagree (0xA5A5 vs the 0x5A5A one
  says it validated on real bursts). The default is 0xA5A5;
  `sbx_dmrt_set_crc_alt(1)` switches to 0x5A5A. A radio capture settles it.
- **NXDN RCCH CRC convention** — init 0xFFFF per the page, not re-checked on a
  real control channel; `sbx_nxdnt_set_crc_init` can change it.
- **NXDN grant/site field positions** — the page gives no bit widths, so the
  VCALL_ASSGN layout (options 8 with group+cipher bits, source 16, dest 16,
  channel 16) and the SITE_INFO site field are modelled. DMR's grant layout
  is documented; its C_ALOHA / C_BCAST system-identity octet is modelled
  (the follower does not depend on it).
- The **channel-to-frequency** relationship is not reliably published for
  either family, so the band plan is the operator's file, not learned over
  the air.

## The scanner's own file (no settings bytes)

As the job requires, there are no new settings bytes. The DMR/NXDN systems
reuse the P25 trunk follower's card file `TRUNK.CSV`, extended with a
`SYS,DMR` / `SYS,NXDN` kind line and a band plan (`PLAN,base,spacing,offset`
and `CHAN,channel,freq`). The proposed lines are written up in
`firmware/docs/SCANNER.md`. The file **reader** is firmware (C) and is the
laptop's part (see below), the same split as P25.

## What is NOT done (left for the laptop / radio)

1. **Firmware modules** that read the extended `TRUNK.CSV` and drive
   `sbx_dmrt_*` / `sbx_nxdnt_*`, like `src/app/p25_trunk.c` does for P25:
   feeding the decoded CSBK (from `dmr_l2`'s BPTC on a CSBK data burst) and
   the decoded RCCH (from the NXDN receive), calling `radio_can_tune` for each
   tune, marking voice/terminator/encrypted on the payload channel, and the
   `sd_paths` entry.
2. **The SCAN page's DMR/NXDN trunk mode and screen**, a console command, and
   the settings glue — none exist yet.
3. **P25 Phase 2 listening path**: `crates/p25p2` is built, but routing a
   Phase-2 (TDMA) grant from the P25 follower to the Phase-2 decoder on the
   voice channel is firmware wiring (today the P25 follower shows a Phase-2
   grant and does not follow it). No change to `crates/p25trunk` was made.
4. **The ARM build** (RAM/stack): the crates are small (fixed arrays, no heap,
   `#![no_std]`), but not built for ARM here.

## Radio checks required before this is called done

- Confirm the **DMR CSBK CRC mask** and the **NXDN CRC convention** against a
  real control channel (set them with the ffi switches above).
- Confirm the **NXDN grant field positions** against a real VCALL_ASSGN, and
  the DMR grant layout against a real grant.
- Confirm the **band plan** maps a granted channel to the right RF frequency
  on a known local system, and that the follower tunes and returns, that
  lockout and priority work, and that encrypted calls are skipped.
- Confirm no tune ever lands in a cellular or out-of-range frequency on the
  real radio (the `radio_can_tune` gate in the firmware driver, once written).

## What the merge needs

- Add the three crates to the workspace (already done in `Cargo.toml`) and the
  two ffi modules to `shackbox-ffi` (done, with `abi_guard` updated).
- No transmit path, lock, band plan or `tools/test_tx_paths.py` meaning is
  changed; this is receive-only.
- The firmware wiring in "What is NOT done" is a laptop task for a later
  build; nothing in this branch runs on a radio yet.
