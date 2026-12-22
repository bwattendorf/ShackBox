# cloud/hotspot-nets: hotspot reflector-network framing (P25, NXDN, YSF/FCS, D-STAR addressing)

Cloud session, 2026-12-22. No radio; everything below ran on a PC. Not
merged: the local session reviews and merges. **Library only, framing only**:
`crates/hsnet` opens no socket, reads no clock and transmits nothing. The
firmware owns the UDP socket, feeds the tick in, sends the bytes a builder
returns and hands every datagram to a parser. RF keying stays behind the
firmware's transmit switch, power cap, SWR trip and watchdog.

This is the missing-networks part of the "Built-in hotspot" / "MMDVM and the
hotspot" / "Network Terminal mode" items. The firmware already does DMR
Homebrew, YSF (YSFReflector), M17 and DExtra (XRF) network receive; this adds
the framing for the networks it did not: P25, NXDN, the YSF status/FCS
family, and D-STAR DPlus/DCS addressing.

## What was built (`crates/hsnet`, `no_std`, allocation-free, no deps)

- `link`: a protocol-agnostic reflector link state machine with its timers.
  States Off / NoNet / Connecting / Up / Waiting / GaveUp; a login poll, the
  reflector's echo as the accept, a keep-alive (re-send the poll) every
  `keepalive_ms`, lost after `silent_ms` of silence, connect retried
  `tries` times `answer_ms` apart, backoff doubling to `backoff_max_ms`, and
  giving up after `give_up_cycles` failed cycles. Milliseconds in a
  free-running `u32`; every elapsed-time test is `wrapping_sub`, so it never
  panics and survives the counter wrapping.
- `p25`: P25 reflector framing (UDP 41000). Poll `0xF0` + 10-byte callsign,
  accept = our callsign echoed, unlink `0xF1`; data frames 1..=200 bytes
  with byte-0 inspection only (stream-end `0x80`, LDU1 `0x66` source unit id
  as a u24 at bytes 1..=3). `Session` ties the callsign to the link.
- `nxdn`: NXDN reflector framing (UDP 41400). `NXDNP`/`NXDNU`/`NXDND` tags,
  callsign (10) + talkgroup (u16 BE); data frame source/dest u16 + flags
  (group `0x01` required, end `0x08`), 43 bytes; accept = our callsign and
  talkgroup echoed. `Session` ties callsign + talkgroup to the link.
- `ysf`: YSF reflector framing (UDP 42000). `YSFP`/`YSFU`/`YSFD`/`YSFS`
  tags, callsign (10); accept = a `YSFP` carrying the reflector's room name;
  status reply parsed (designator 5, name 16, description 14, listeners);
  data stream-end at `frame[34] & 0x01`. Plus `ysf::fcs`: FCS room-name
  validation/parsing (`FCS00401`, `FCS222-41`) and the FCS port (42001).
- `dstar`: D-STAR reflector addressing for DPlus (REF, 20001), DExtra (XRF,
  30001) and DCS (30051): name parsing (`REF001C`, `XRF310`, `dcs002b`),
  module letters, ports, and a host/IP sanity check.
- Shared `call10`/`call8` field writers (upper-case, space-padded; a
  rejected field is left all spaces so no half-built field goes on the wire).

No FFI was added: the crate is pure Rust for the firmware/laptop to wire
up later (the firmware owns the socket, so the C surface can be designed
with it). If an FFI is added it must obey `abi_guard` (no float/double by
value) — none of this crate's data needs a float across the boundary.

## Passwords

**None of these networks use a password or token** (P25, NXDN, YSF, FCS and
the open D-STAR reflectors authenticate by callsign alone), so no function
in `crates/hsnet` takes, stores or emits a password. The test
`no_password_or_secret_ever_appears_in_a_packet` guards against one being
added to a builder later. The password-bearing networks (DMR BrandMeister
and the like) are not in this crate; the firmware already handles the DMR
Homebrew password.

## Tested (ran on this PC, 2026-12-22)

- `cargo test -p hsnet --release`: 33 unit + 4 integration tests, 0 failed.
  - Hand-written packets from the published descriptions; the reference
    examples (P25 `0x65 00 00 01 AB CD` and LDU1 `0x66`; NXDN W1AW/65000
    `NXDNP ... FD E8`; YSF `VEXGO` room echo) checked byte for byte.
  - The link driven through connect -> accept -> keep-alive -> silence
    timeout -> reconnect -> give up, and the P25 `Session` through the same
    full lifecycle in `tests/fuzz.rs`.
  - Bad/short/oversize packets refused; wrong-callsign and wrong-talkgroup
    echoes not taken as an accept.
  - Fuzz: 300,000 random datagrams of random length through every parser
    (`p25`, `nxdn`, `ysf`, `ysf::fcs`, `dstar`) — no panic, no hang.
  - Tick-wrap test (near `u32::MAX`) on the link.
- `cargo clippy -p hsnet --all-targets --release -- -D warnings`: clean.
- `cargo build -p hsnet --release --target armv7a-none-eabihf`: builds (so
  `no_std` and allocation-free hold on the real target).
- C tests: none (no FFI added).
- `cargo test --workspace --release` was **not** completed here (the full
  LTO workspace build is very slow and timed out); `cargo metadata`
  confirms the workspace resolves with `crates/hsnet` added as a member.
  The two pre-existing master test failures noted in CLAUDE.md (`ais`
  shift-overflow helper, `update --test memory` stack overflow) are
  unrelated to this branch.

## Sources (and in docs/PROVENANCE.md)

Only published protocol descriptions were read; **no** reflector/gateway
source (MMDVMHost, P25Reflector, NXDNReflector, YSFReflector/YSFClients,
DMRGateway, DMR2YSF, ircDDBGateway, Pi-Star, WPSD, OP25, DSD) was read.

- Vexillum DV reference, read 2026-12-22:
  P25 <https://vexdv.io/reference/p25/>,
  NXDN <https://vexdv.io/reference/nxdn/>,
  YSF <https://vexdv.io/reference/ysf/>. The reference states these are the
  Vexillum server's protocols, not the respective air interfaces; the frame
  internals past the bytes named above are opaque here and are the
  firmware's.
- N6JET Digital Voice Modes Ports Guide
  <https://www.n6jet.com/dv-ports-guide.html>, read 2026-12-22 (ports for
  all families), and <https://www.n6jet.com/ysf-ycs-fcs-reflectors.html>,
  read 2026-12-22 (the FCS `FCS00nnn` / `FCSxxx-yy` room naming).

## Not done / undocumented (left out on purpose)

- **DPlus (REF) and DCS link handshakes.** The connect, poll/keep-alive and
  voice-stream *packets* for DPlus (UDP 20001) and DCS (UDP 30051) are not
  built. No citable, non-GPL, byte-level description of either was available
  in this session: the one protocol wiki found (`ycs-wiki.xreflector.net`)
  serves a TLS certificate for the wrong host name, which this session will
  not bypass, and the only other byte-level sources are reflector/gateway
  source code (off limits). Building them from memory would risk framing
  that does not interoperate, so only the cleanly-documented DPlus/DCS
  *addressing* (names, modules, ports) is in `crates/hsnet::dstar`. To
  finish them later: obtain a citable description (or capture packets from a
  reflector run by the operator) and add `dstar::dplus` / `dstar::dcs`
  modules reusing `link::Link`.
- **Native FCS connect/ping.** FCS rooms (UDP 42001) use a different native
  handshake from YSFReflector; only the room naming is handled. The YSF
  framing here is the YSFReflector-style one from the Vexillum reference.
  Many clients also reach FCS rooms through a YSF-to-FCS gateway using the
  YSF framing; the native FCS packets need a citable source as above.
- **Frame internals.** The P25/NXDN/YSF data-frame payloads past the bytes
  named above (IMBE/AMBE+2/C4FM contents, full FICH) are opaque here; the
  firmware's existing voice codecs own them. These reflectors relay the
  payload verbatim, so no extra envelope is built.
- The Vexillum P25/NXDN/YSF protocols are a reimplementation; interop with
  the real P25Reflector/NXDNReflector/YSFReflector networks should be
  checked on the bench against a running reflector (no on-air transmit is
  needed to test the network side).
