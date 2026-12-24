# cloud/allstar-iax2: IAX2 AllStar node library

Branch `cloud/allstar-iax2`, from `bench-1223`. PC-testable library only: a
new crate `crates/iax2`, its C interface in `crates/shackbox-ffi`, a C host
test, and two docs. No `firmware/`, `site/` or `CLAUDE.md` changes. Nothing
keys a radio and nothing connects to any network.

This is the library-first half of the "AllStar Link node" idea
(CLAUDE.md): "On RF AllStar is plain analog FM; the link is IAX2 (IETF RFC
5456) carrying G.711 mu-law at 8 kHz over UDP. ... Library first (IAX2
frames and call states, mu-law, jitter buffer; PC tests)."

## Built

`crates/iax2` (`no_std`, allocation-free, `forbid(unsafe_code)`, no float
across the C interface):

- `frames.rs` — full, mini and meta frames (RFC 5456 8.1-8.3); frame types
  and the IAX / control subclass numbers (8.4); parse (borrowing) and build
  (into a caller buffer); `classify()` tells the four kinds apart. Meta
  trunk/video frames are recognised, not decoded.
- `ie.rs` — information elements (8.6): a borrowing iterator (`Elements`,
  `find`), a bounds-checked appender (`Writer`), the IE type numbers and
  the `u16`/`u32` helpers for VERSION/AUTHMETHODS/REFRESH and
  CAPABILITY/FORMAT.
- `md5.rs` — MD5 (RFC 1321) and the IAX2 challenge response
  `MD5(challenge || password)` as 32 lower-case hex bytes.
- `g711.rs` — G.711 mu-law encode/decode, sample and block helpers.
- `jitter.rs` — a fixed-size jitter buffer for 20 ms frames: in-order
  release after a target delay, reordering, duplicate and late drops,
  gap signalling, wrap-safe timestamps.
- `call.rs` — the call state machine: NEW/ACCEPT/ANSWER/HANGUP, REJECT,
  the optional AUTHREQ/AUTHREP MD5 challenge on call set-up, PING/PONG,
  LAGRQ/LAGRP (round-trip measurement), voice mini frames, and a reliable
  transmit layer (outbound/inbound sequence numbers, cumulative ACK, VNAK
  on a gap, retransmit-until-acked with a retry cap). One call; the firmware
  drives it with a millisecond clock, `recv()` for each datagram and
  `drain()` for what to send.
- `reg.rs` — the registration exchange: `Registrant` and `Registrar` with
  REGREQ/REGAUTH/REGACK/REGREJ/REGREL and the MD5 challenge, each on its own
  compact reliable sender.
- `lib.rs` — the error type, the datagram-size and call-number limits, and
  the media-format and AUTHMETHODS bitmasks.

C interface `crates/shackbox-ffi/src/iax2_if.rs` +
`include/shackbox_iax2.h` (`sbx_iax2_*`): one global call, one global
registrant, one global registrar (an AllStar node is half duplex, one call
at a time, like the other modes). Call set-up/drive/recv; registration
drive/recv for both sides; and stateless `sbx_iax2_ulaw_encode/decode` and
`sbx_iax2_md5_challenge`. Integers and pointers only; the `abi_guard` test
passes.

## Tested (PC only)

`cargo test -p iax2` — 34 tests, 0 failed (debug and release):

- `frames` (11): full/mini round-trips, the subclass-power bit, `classify`,
  short/wrong-kind and bad-call-number rejection, IE round-trip, `find`,
  truncated-IE error (not a panic), writer overflow without a partial
  write.
- `md5` (5): the RFC 1321 test suite, streaming vs one-shot, the challenge
  response equals `MD5(challenge || password)`.
- `g711` (5): the reference endpoints, every byte decode→encode round trip
  (the two zero codes aside), monotonic magnitude, block helpers.
- `jitter` (6): in-order release, reordering, a lost frame → gap → later
  frames still play, late/duplicate refusal, full-buffer eviction and
  oversize refusal, idle.
- `call` (4): **two of our endpoints calling each other over an in-memory
  link that drops ~30 % of datagrams** — NEW/ACCEPT/ANSWER, voice both
  ways, LAGRQ/LAGRP, HANGUP, with ACK and retransmission recovering every
  drop and nothing left unacknowledged; the MD5 call-auth exchange sets the
  call up; a wrong password fails the MD5 check; REJECT reaches the caller.
- `reg` (3): a clean registration, a lossy (50 %) registration that still
  completes, and a wrong-password rejection.

C host test `crates/shackbox-ffi/c/test_iax2.c` (`make test_iax2`): G.711
reference points, the MD5 helper, the call driven as caller against
hand-built answerer frames up to voice and hang-up, and a full
registrant↔registrar handshake through the C API. Prints `test_iax2: ok`.

`cargo clippy --workspace --all-targets -- -D warnings` and
`cargo fmt --all --check` pass; the crate builds for
`armv7a-none-eabihf` (`no_std`).

## Not tested / not built (needs the radio, Wi-Fi, or Bruce)

- 2026-12-24 (cloud-rest): `tests/loopback.rs` adds a PC loopback between
  two of our endpoints through the whole mu-law audio path (PCM, encode,
  voice frame, datagram, decode; > 30 dB both ways), and `docs/ALLSTAR.md`
  lists what the radio side needs, step by step. Still nothing on a radio
  or a network.

- Nothing on a radio and nothing on a network. No real IAX2 capture was
  available; the receivers and the state machines are verified only against
  our own endpoints in memory. Interop against a real Asterisk/AllStar node
  is unverified.
- The lossy-link model drops with a seeded PRNG; a perfectly periodic
  "every Nth" drop can phase-lock with the retransmit timer (a model
  artifact), so the tests use pseudo-random loss, as a real link behaves.
- The firmware side is out of scope here: the UDP socket on the Wi-Fi chip,
  the audio path from mic/speaker to the call (the "network node" way),
  wiring to `tx_guard` for any later RF link node, the SET page for the
  node number and password (masked, never logged), and the on-radio menus.
- Meta trunk frames are recognised but not decoded (trunking is not needed
  for a single node).
- Mini voice frames rely on a recent full-frame timestamp for the high
  bits; a 16-bit mini timestamp covers ~65 s, which is fine for a stream,
  but a full-frame timestamp resync for very long overs is not built.
- G.711 A-law is not built (AllStar uses mu-law); only the ULAW format is
  exercised.
- **Before anything connects to a real AllStarLink server**, read their
  current terms and confirm third-party node software is allowed
  (`docs/ALLSTAR_TERMS.md`); use only the operator's own node number and
  password. Bruce decides.

## Provenance

RFC 5456 (IAX2), RFC 1321 (MD5), ITU-T G.711, and AllStarLink's public
pages, all cited in `docs/PROVENANCE.md` and `docs/ALLSTAR_TERMS.md`. No
GPL source (Asterisk, chan_iax2, app_rpt, libiax, the ASL software) was
read or copied.
