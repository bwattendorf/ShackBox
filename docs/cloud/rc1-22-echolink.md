# RC1 job 22 — EchoLink client (`crates/echolink`)

> **Replaced on 2026-12-28.** The modules described here (rtp, rtcp, audio,
> jitter, session, config) were guesses from public prose and are gone. What is
> built now, and where its facts come from: `docs/ECHOLINK_RESEARCH.md`.

Branch `cloud/rc1-22-echolink` from `cloud/b4-rc-next`. Cloud session, PC
tests only; no radio, no firmware build, nothing connected to any network.
Research base: `docs/ECHOLINK_RESEARCH.md` (Bruce's go is job 22 itself).

## What EchoLink is here

The operator's own **microphone and speaker** talking to one EchoLink
station or conference over Wi-Fi (the Network-Terminal way). It is **off by
default** and refuses to connect until the operator turns it on and enters
their own validated EchoLink callsign and password. **No RF, no link to any
other voice network, no cross-mode** — EchoLink's access policy item 4
forbids interconnect. No settings bytes are used (job rule): the settings
live in a card file.

## What is built

A new `no_std`, allocation-free crate `crates/echolink`, no sockets and no
network code (the firmware owns the one UDP/TCP socket set, the clock, the
GSM codec and the mic/speaker). Modules:

- **`rtp`** — the RTP fixed header (RFC 3550) with the GSM static payload
  type 3 (RFC 3551, 8000 Hz). Build and parse; tolerant of any payload type
  and of a CSRC list; rejects a wrong version or a length that cannot hold
  the header.
- **`rtcp`** — RTCP (RFC 3550): the common header, an SDES packet with a
  CNAME item (build + find), and BYE (build). Walks a compound packet.
- **`audio`** — grouping 33-byte GSM 06.10 frames (from `crates/gsm610`)
  into and out of an RTP payload (several 20 ms frames per datagram; the
  common count, four, is the default and a caller choice).
- **`jitter`** — a fixed-size jitter buffer in RTP timestamp units (8000 Hz,
  160 per frame): in-order release after a target delay, late/duplicate
  drop, gaps for missing frames, eviction when full, reset between overs.
- **`session`** — the half-duplex session state machine (our own logic):
  Off → Idle (logged in) → Connecting → InCall → Closing; one talker at a
  time, so a local talk request is refused while the far end is talking; a
  talk timeout (120 s) ends a too-long transmission; a far-end idle timer
  frees the channel; disable from a call sends BYE and goes off; a connect
  timeout. Off by default; every action-bearing request is refused until
  `Enable`.
- **`config`** — the `\SHACKBOX\CONFIG\ECHOLINK.TXT` card file (`KEY=VALUE`
  lines). `ENABLE` defaults off; a missing, blank or damaged value leaves
  EchoLink off and nothing connects. The password is held for the firmware
  but `Config`'s `Debug` never prints it (the `WIFI.TXT` rule).
- **`dir`** — the directory/addressing server facts (TCP 5200, the regional
  server names), the documented `ONLINE` login status text, and the
  `Entry` shape for a directory listing.

Licensing / cleanroom: built from **open IETF standards** (RFC 3550, RFC
3551) and the **public ETSI GSM 06.10** codec (`crates/gsm610`, already in
the tree) and public EchoLink prose only. **No GPL source was read** —
SvxLink, Qtel, TheLinkBox, `microlink`, theBridge and their in-tree
reverse-engineering notes were not opened — and libgsm was not copied. New
PROVENANCE rows were added for every file; `docs/SERVICES.md` and
`site/services/` were updated (EchoLink: library built, never connects, OFF,
ask-first) and their mirror test passes.

## Test results

`cargo test -p echolink`: **56 passed, 0 failed** (audio 5, config 8, dir 6,
jitter 7, rtcp 8, rtp 9, session 13; lib unit 0). `cargo clippy -p echolink
--all-targets -- -D warnings`: clean (no panics, unwraps, expects or
unchecked indexing in the crate; the no-panic parser sweeps feed thousands
of pseudo-random buffers to the RTP and RTCP parsers). `cargo fmt` applied.
Debug and release both build; the crate is `no_std` for non-test builds.

Key behaviours asserted: RTP/RTCP round-trips and tolerant/rejecting parses;
a full audio path (tone → `gsm610` encode → pack → RTP build → parse →
unpack → `gsm610` decode) with no network; jitter ordering, late/duplicate,
gap and eviction; off-by-default and the refusals; the half-duplex PTT
refusal while receiving; the talk timeout; disable-sends-BYE; and that the
password never appears in `Config`'s `Debug`.

## What is NOT done (left out on purpose, per the job)

The EchoLink **directory-login wire framing** and the **directory-reply
field layout** are not published outside GPL programs, so they are **left
out, not invented**:

- the exact bytes around the login record (any leading record-type byte, how
  the password is carried or obfuscated on TCP 5200, the checksum and the
  terminator);
- the exact field delimiters of each station entry in the directory reply;
- whether EchoLink sets any RTP header bit differently from RFC 3550, and
  the exact frames-per-packet count (the parser is tolerant and the count is
  a caller choice, so a capture settles it without code changes).

`dir` codes only the public facts (ports, server names, the `ONLINE` status
text) and defines `Entry`; it does not guess the wire.

### What must be captured (the operator's own account, not the cloud)

With a validated EchoLink account, on the operator's own PC or radio, a
packet capture of **their own** session against the official program (never
by reading its source) would record:

1. the TCP 5200 login: the exact first bytes sent, how the password is
   encoded, any checksum, and the record terminator;
2. one directory-reply record: the field order and the delimiter between
   callsign / description / node / IP / busy;
3. one audio datagram on UDP 5198: the exact RTP header bytes and the number
   of 33-byte GSM frames in the payload;
4. one RTCP datagram on UDP 5199: the SDES CNAME text EchoLink expects.

Those four fill the gaps without reading any GPL program.

## What the merge / laptop / radio needs

- **Firmware wiring (laptop, not cloud):** the Wi-Fi sockets (one TCP to the
  directory on 5200, two UDP on 5198/5199), feeding bytes into these parsers
  and sending what they build; the GSM codec on the mic/speaker (`gsm610`);
  a SET/menu page for ENABLE, callsign, password (masked), name, location,
  server and proxy, saved to `\SHACKBOX\CONFIG\ECHOLINK.TXT`; and the
  mic/speaker path exactly like Network Terminal (no RF, no `tx_guard`).
- **Terms (Bruce):** before any live connection at scale, a courtesy note to
  the operator (SharkRF EchoLink support). Validation of the callsign is the
  operator's own one-time step on echolink.org; ShackBox only uses an
  already-validated account.
- **Radio:** confirm the four captured facts above, then a first live over
  to an EchoLink test/parrot with the operator's own account; check audio
  both ways, half-duplex turn-taking, the talk timeout, and that disable
  tears the session down.
- Add the crate to any firmware library build list when the page is wired
  (it is in the workspace members already).

## Noted, not touched (one concern per change)

`node tools/site_test/test_ideas.mjs` reports **2 pre-existing failures** on
`cloud/b4-rc-next` unrelated to this job
(`#stocks-transmit-protections-all-of-them-release-blocker` and
`#call-alert-somebody-is-calling-you-in-every-digital-voice-mode` missing
their CLAUDE.md lines). They fail with this job's changes stashed, so they
are not mine; left for the owner.
