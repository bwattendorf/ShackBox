# Hotspot reflector networks: provenance and licence audit

Cloud session `cloud/hs-provenance`, 2026-12-22. **Docs only.** This audits
the public, non-GPL provenance of the reflector-network packet formats that
`crates/hsnet` frames (built on `cloud/hotspot-nets`, 33+4 passing tests,
not merged yet). No code was read into, changed in or copied out of
`crates/hsnet`; nothing here transmits.

`crates/hsnet` is **framing only**: it opens no socket, reads no clock and
keys nothing; RF stays behind the firmware's transmit switch, power cap, SWR
trip and watchdog. The question this audit answers is narrower: for each
network it frames, **is there a public, non-GPL description of the packet
format, so the crate could have been built without reading reflector/gateway
source?**

Off-limits sources (never read, never cited through a copy of their code):
ircDDBGateway, MMDVMHost, DMRGateway, YSFGateway, P25Gateway, openSPOT
firmware, Pi-Star, WPSD (and, by the repo's standing rule, OP25, DSD,
P25Reflector/NXDNReflector/YSFReflector source, xlxd, urfd).

## What was checked this session, and how

Verified **directly** by fetching the pages (2026-12-22):

- `https://vexdv.io/` — Vexillum is a self-hosted, multi-mode amateur
  reflector by Steve Miller, **KC1AWV**, written in Go, v0.2.0 beta; one
  service can run D-STAR (DExtra), DMR, M17, NXDN, P25, YSF and an analog
  mode (VAFM). Site-wide footer: **"© 2026 KC1AWV, Vexillum Developers, et
  al. All rights reserved."**
- `https://vexdv.io/reference/vafm/` — read in full; a detailed byte-level
  wire-protocol page (header table, packet-type and flag tables, transport
  framing, pseudocode). Its sidebar "Mode Protocol Reference" lists
  **`/reference/p25/`, `/reference/nxdn/`, `/reference/ysf/`**, plus DMR,
  DExtra, M17 and VAFM — confirming those per-mode reference pages exist.
- `https://vexdv.io/users/supported-modes/` — ports stated per mode (P25
  41000, NXDN 41400, YSF 42000, DExtra 30001, DMR 62031, M17 17000, VAFM
  43000/43443); same sidebar reference links.
- `https://vexdv.io/developers/reflector-availability/` — confirms P25,
  NXDN and YSF "each run their own login/poll sequence over the same kind of
  unauthenticated-first-packet UDP protocol" (i.e. **no password/token**),
  and points to the per-mode reference for each byte layout. It carries
  byte layouts for D-STAR (DEXP/DEXO) and DMR (RPTL/RPTACK) directly.
- `https://www.n6jet.com/dv-ports-guide.html` — read in full; gives the
  ports used below. **No licence/copyright statement on the page.**
- `https://www.n6jet.com/vexillum-reflector.html` — an independent
  description of Vexillum by the same operator (N6JET runs the VEX-JET
  server). States plainly: **YSF follows the MMDVM YSFReflector convention**
  (hotspots log in with the usual YSFReflector poll); **P25 and NXDN are
  "simplified" and "Vexillum-specific", explicitly not implementations of
  the official specification** (P25 does no talkgroup parsing and just
  relays frames; NXDN is one talkgroup per instance). Its own interop test
  (3-4 Nov 2026) had a standard MMDVM_Bridge, G4KLX's P25Gateway and
  USRP2M17 connect to VEXJET, and YSF/NXDN answer a hotspot login; **voice
  through stock hotspot software was not tested**, and it does **not** claim
  these work against the standard P25Reflector/NXDNReflector networks.

**Not** verifiable this session: the exact byte tables on
`/reference/p25/`, `/reference/nxdn/`, `/reference/ysf/` and
`/reference/dextra/`. Those pages are not indexed by the available search
engine, and the fetch tool requires a search-surfaced URL (no interactive
approver was present in this scheduled run). Their **existence, ports,
no-password model and documentation style** are confirmed; their **byte
fields** rest on the `cloud/hotspot-nets` author's reading of them and still
want a byte-for-byte re-read and a bench check against a live reflector.

## Per-network provenance

| Network (port) | Public non-GPL source | Licence of the source | Buildable without GPL source? | Notes / flags |
|---|---|---|---|---|
| **P25 reflector** (UDP 41000) | Vexillum `https://vexdv.io/reference/p25/` (page exists; ports + no-password model confirmed, byte table not re-read this session); ports cross-checked at N6JET `dv-ports-guide.html` | Vexillum docs: "© 2026 KC1AWV, Vexillum Developers, et al. All rights reserved" (published docs, not open-licensed). N6JET: no licence stated | **Yes** — a public description of *this* (Vexillum) P25 reflector protocol exists | **FLAG:** Vexillum's P25 is a *simplified, Vexillum-specific* relay (no talkgroup parsing), not the mainstream G4KLX P25Reflector protocol most hotspots/MMDVM use. May not interoperate with the standard P25 reflector network — bench-check required. |
| **NXDN reflector** (UDP 41400) | Vexillum `https://vexdv.io/reference/nxdn/` (as above); ports at N6JET | Same as P25 | **Yes** — public description of the Vexillum NXDN protocol exists | **FLAG:** likewise *simplified and Vexillum-specific* (one talkgroup per instance), explicitly not the official spec; interop with the standard NXDNReflector network unverified. |
| **YSF reflector** (UDP 42000) | Vexillum `https://vexdv.io/reference/ysf/` (as above); N6JET states Vexillum's YSF **follows the MMDVM YSFReflector convention** | Same as P25 | **Yes** — and this one tracks the mainstream hobby protocol | Closest to interoperable: N6JET reports a hotspot logs in with the usual YSFReflector poll. `YSFP`/`YSFU`/`YSFD`/`YSFS` tags and ports are widely published. Byte offsets (42-byte `YSFS` status, `frame[34] & 0x01` end bit) still want a byte-level re-read + bench check. |
| **FCS rooms** (UDP 42001) | **Room naming only** — N6JET `https://www.n6jet.com/ysf-ycs-fcs-reflectors.html` (`FCS00nnn`, `FCSxxx-yy`) and the port at `dv-ports-guide.html` | N6JET: no licence stated (public facts) | Naming: **yes.** Native FCS connect/ping handshake: **no clean source found** | `crates/hsnet` builds **only** FCS room-name validation, not the native FCS link. Correctly left out; needs a citable byte-level source or an operator packet capture. Many clients reach FCS via a YSF→FCS gateway using the YSF framing. |
| **D-STAR DExtra** (XRF, UDP 30001) | Vexillum `https://vexdv.io/reference/dextra/` (page exists, sidebar-confirmed) and `https://vexdv.io/developers/reflector-availability/` (shows D-STAR `DEXP`/`DEXO` byte layout) | Vexillum docs: "all rights reserved" (published docs) | **Yes** — a public byte-level description exists | DExtra linking lives in the firmware (`dextra.c`), built from this reference; `crates/hsnet::dstar` adds only XRF *addressing*. Clean. |
| **D-STAR XLX** (reached on UDP 30001) | F4FXL "REF, XRF, DCS, XLX: what's the difference?" `https://f4fxl.org/ref-xrf-dcs-xlx-whats-the-difference` (read 2026-12-26): an XLX reflector *runs the REF, XRF and DCS protocols* plus its own interlink, and a client reaches an XLX module with the DExtra protocol ("to reach XLX208 module C you use XRF208C ... not XLX208C") | Published article (facts) | **Yes — through DExtra.** XLX needs no new link code: it speaks DExtra, which is already built | **Built (RC1 job 14).** The hotspot links XLX via DExtra: `dextra_dstar_ref` accepts `XLX`+3 characters, `configure_link` reaches it by host (no xreflector.net DNS for XLX), and DV GW SETUP's LIST makes XLX pickable under D-STAR. `crates/hsnet::dstar::Family::Xlx::link_with()` returns `Xrf`. XLX is also reachable on DMR and Fusion with transcoding; those use the existing DMR / YSF networks pointed at the XLX's DMR / YSF module (configuration, no new protocol). |
| **D-STAR DPlus** (REF, UDP 20001) | **Addressing only** (name/module/port = public Icom/community convention). **No** citable non-GPL byte-level description of the DPlus *link handshake* found (re-searched 2026-12-26) | Public convention (facts) for the naming | Addressing: **yes.** Link handshake: **no clean source**, and see the registration note | `crates/hsnet` builds only `REF` name/module/port parsing; the DPlus connect/poll/voice packets are **not** built. **Two blockers, not one:** (a) no citable non-GPL byte-level handshake (off-limits gateway source only); (b) DPlus reflectors accept a link only from a callsign **registered in the D-STAR "US Trust" gateway system** (F4FXL, same page: "DPlus requires US-Trust registration") — a closed registration ShackBox cannot satisfy on its own, so even a correct protocol would be refused for an unregistered call. The LIST greys REF with "REF: needs D-STAR registration". Correctly left out. |
| **D-STAR DCS** (UDP 30051) | **Addressing only** (as DPlus). Re-searched 2026-12-26: the Vexillum reference has **no** DCS page; the qsl.net/KB9MWR DCS pages and `DSTARUncovered.pdf` describe the over-the-air stream, not the reflector link | Public convention (facts) | Addressing: **yes.** Link handshake: **no clean source** | Same as DPlus's blocker (a): `DCS` name/module/port only; the native DCS handshake is not built (byte-level form lives only in GPL gateway source). The LIST greys DCS with "DCS: no open link protocol". |

## RC1 job 14 (2026-12-26): XLX linked, DCS/REF/FCS re-researched

Job 14 of `docs/cloud/RC1_JOBS.md` asked for DCS, XLX and FCS "from published
descriptions", REF "as far as it can be done without a closed registration",
and to "say what is not possible". The research was repeated:

- **XLX — now linkable, through DExtra.** An XLX reflector runs the DExtra
  protocol (F4FXL, above), which ShackBox already has (`dextra.c`). So XLX
  needed no new link code: the hotspot now recognises `XLX`+3-character names
  and links them with the existing DExtra link, by host (XLX has no
  `xreflector.net` DNS). DV GW SETUP's LIST makes XLX pickable under the
  D-STAR network. Still to see on the radio: an actual link to a live XLX
  module and audio.
- **DCS, native FCS, DPlus link handshakes — still no citable source.** The
  Vexillum reference has pages only for DExtra, DMR, M17, NXDN, P25, VAFM and
  YSF (confirmed again 2026-12-26: no DCS/DPlus/FCS pages, no XLX page). The
  qsl.net/KB9MWR D-STAR documents (`DSTARUncovered.pdf`, the DCS-reflectors
  overview, the ON1ARF "formats of files and UDP-streams" PDF) describe the
  over-the-air / gateway stream, not the reflector link handshakes. The
  byte-level form of the DCS/DPlus/FCS link handshakes is published only in
  GPL gateway/reflector source (ircDDBGateway, xlxd, YSFClients, …), which is
  off-limits. They remain addressing-only, correctly not built.
- **REF (DPlus) additionally needs a closed registration.** Even with a
  correct protocol, a DPlus reflector links only a callsign registered in the
  D-STAR "US Trust" gateway system — a registration ShackBox cannot grant
  itself. This is the "what is not possible" the job asked to state.

No settings byte was used for job 14 (XLX rides the existing D-STAR network,
host and module); `pad_j14` stays reserved at 0.

### Clean-room verdict

No off-limits GPL/closed source needed to be read to build `crates/hsnet` or
the XLX linking as scoped. Every format that *is* built has a public, non-GPL
description (Vexillum's published reference pages, the N6JET guides, the F4FXL
article); the places where no clean public byte-level source exists (native
FCS, and the DPlus/DCS link handshakes) are exactly the places that **declined
to build** and were left as addressing-only. That is the correct clean-room
outcome.

Two provenance qualifications for the record:

1. **The primary source is published documentation under "all rights
   reserved", not an open/copyleft licence.** The repo's clean-room rule
   explicitly allows reading a copyleft *specification document* to write
   compatible code in our own words; an "all rights reserved" doc is more
   restrictive on its face, but the crate relied only on **interoperability
   facts** (port numbers, tag strings, field order, byte offsets), which are
   not themselves copyrightable, and re-expressed them in its own Rust with
   its own doc comments — no wording, tables or code copied. That is the
   standard clean-room posture and does not infringe. It should still be
   recorded that the backing is *facts-not-expression* from an all-rights-
   reserved doc, not an openly-licensed spec.
2. **Vexillum's own software licence is unconfirmed** (its repository at
   `repo.kc1awv.net` was down when N6JET researched it). This does not affect
   the crate — no Vexillum *source* was read, only its published docs — but
   it is noted so no one later assumes the Vexillum server is open-source.

## Voice in P25 and NXDN reflector packets (2026-12-25)

What may be used, what it says, and what is still missing. Sources with
dates are in docs/PROVENANCE.md.

| | P25 | NXDN |
| --- | --- | --- |
| Voice in the packet | **published, twice**: 18 records `62`..`73`, one IMBE frame (11 bytes, error correction removed) in each | **not published** |
| Packets | one a record, 50 a second; 18 a superframe (360 ms) | 43 bytes; the frames in each and the pace are not published |
| Who is talking | record `66`, bytes 1..3 | bytes 5..6 of each packet, talk group 7..8 |
| Encrypted | record `70`, byte 1: `80` is clear | not published |
| End | a packet beginning with `80`, or the stop record | flag `08` in byte 9 |
| Late entry | the call begins with any voice record; the ID comes with the next `66` | any packet |
| ShackBox: network -> speaker | **works** (not yet checked on a live reflector) | off: `LAYOUT` is `None` |
| ShackBox: network -> handheld | works on the PC; needs RF TX on | off |
| ShackBox: handheld -> network | built, closed: `SEND_PROVEN` is false | not built |

**What a recording would settle.** NXDN: everything missing. P25: that a
live reflector sends the published records (if not, ShackBox plays nothing
and still shows the ID), and what the unexplained bytes hold.

**How to make one** (a PC with Python 3; it listens only, but your call sign
shows on the reflector as any hotspot's does):

```
python -I tools/dv_capture.py capture nxdn HOST --tg TALKGROUP --call YOURCALL
python -I tools/dv_capture.py capture p25  HOST --call YOURCALL
python -I tools/dv_capture.py analyse FILE
```

Choose a public reflector that is busy now, from the published list (DV GW >
SETUP > LIST), not one that asks for registration. It stops after 10
minutes, needs about one minute of talking at the least, and is better with
several talkers. Unlink the radio from that reflector first.

**What to do with the answer.** NXDN: `analyse` prints a line
`pub const LAYOUT ...`; it replaces the one in `crates/hsnet/src/nxdn.rs`.
Nothing else changes: the parser, the player and the tests take it from
there, and the reflector's sound is on. P25: "CONFIRMED" closes the open
point above; `SEND_PROVEN` may become true only when the unexplained bytes
in the recording equal what `build()` sends and an echo test was good.

## Open question: does P25 have a usable *standardized* network description?

**Short answer: not a free, usable one. The hobby "P25 reflector" UDP format
is the only publicly documented P25 network side, and it is unrelated to the
TIA standard.**

The standardized P25 network-side interfaces are the **ISSI** (Inter-RF
Subsystem Interface, between two RF subsystems), the **CSSI** (Console
Subsystem Interface) and the **FSI/CFSI** (Fixed Station Interface). These
are:

- **SIP/RTP/IP infrastructure protocols**, not a simple UDP relay. The ISSI
  carries group and SU-to-SU voice, mobility management, call control and
  transmission control between manufacturers' subsystems (Wikipedia "P25
  ISSI", read 2026-12-22; NIST "Project 25 Inter-RF Subsystem Interface
  Protocols", read earlier). This is system-interconnect, worlds away from a
  hotspot linking to a reflector.
- **Defined in the sold TIA-102 series.** The ISSI messaging is in
  **TIA-102.BACA** (per NIST, "TIA-102.BACA-A", Jan 2009); the Fixed Station
  Interface is **TIA-102.BAHA** ("Project 25 Fixed Station Interface Messages
  and Procedures", confirmed via the standards listing, marked *inactive*,
  sold via IHS). These TIA documents are **paywalled** — bought from TIA
  (through IHS/Techstreet/GlobalSpec), not freely published.
- **No free complete byte-level spec.** NIST hosts some *supporting* material
  for the ISSI (functional-combination tables, call- and registration-flow
  diagrams, conformance-test information), which is free, but not a complete
  wire specification. So building a TIA-standard ISSI/CSSI from free sources
  is not feasible, and in any case it is the wrong tool for a hotspot.

Therefore, for a ShackBox hotspot, the only publicly documented P25 network
side is the **hobby "P25 reflector" UDP format** — a short unauthenticated
UDP relay (`0xF0` poll + callsign, `0xF1` unlink, frames relayed verbatim).
That format exists in two public forms: the mainstream **P25Reflector**
convention (its server is GPL — not read) and **Vexillum's simplified
variant** (publicly documented at vexdv.io — the source `crates/hsnet`
used). `crates/hsnet` is built to the Vexillum description, which is why its
P25 (and NXDN) framing must be interop-checked against whatever P25 reflector
the operator actually links to before it is relied on.

## Flags for Bruce (nothing changed in code)

1. **P25 and NXDN framing follows Vexillum's *simplified* protocol, not the
   mainstream P25Reflector/NXDNReflector protocol.** It is cleanly sourced,
   but may not interoperate with the common networks. Bench-check against a
   running reflector (no transmit needed) before trusting it; if interop is
   required, the mainstream byte format needs a citable non-GPL source or an
   operator packet capture.
2. **YSF framing follows the MMDVM YSFReflector convention** (the mainstream
   one) — the best-placed of the three. Still wants a byte-level re-read of
   the Vexillum YSF reference and a bench check.
3. **Primary source is "all rights reserved" published docs**, relied on for
   facts only. Acceptable clean-room, but it is not an openly-licensed spec;
   recorded here and in `docs/PROVENANCE.md`.
4. **Native FCS and the DPlus/DCS link handshakes have no clean public byte
   source** and are deliberately not built (addressing only). Finishing them
   later needs a citable description or a packet capture from a reflector the
   operator runs. **DPlus (REF) also needs US-Trust registration**, so it
   cannot be offered even with the protocol. **XLX is now linked via DExtra**
   (RC1 job 14, see the dated section above): XLX needs none of this because
   it speaks the DExtra protocol the firmware already has. A capture to
   finish FCS/DCS/DPlus must come from a reflector the operator runs
   themselves, never from off-limits gateway source.
5. The byte-level content of the Vexillum P25/NXDN/YSF/DExtra reference pages
   was **not re-fetched this session** (pages exist, but were not search-
   indexed and the scheduled run had no approver for a direct fetch). A later
   interactive session should open those four pages and check the crate's
   field layouts against them line by line.

## Sources

- F4FXL, "REF, XRF, DCS, XLX: what's the difference?" (published article, no
  licence stated), read 2026-12-26,
  `https://f4fxl.org/ref-xrf-dcs-xlx-whats-the-difference`: XLX runs the
  REF/XRF/DCS protocols plus its own interlink and is reached via DExtra
  ("XRF208C ... not XLX208C"); DPlus (REF) requires US-Trust registration.
  (RC1 job 14.)
- Vexillum reflector docs (© 2026 KC1AWV, Vexillum Developers, et al. All
  rights reserved), read 2026-12-22 (re-checked 2026-12-26: still no
  DCS/DPlus/FCS/XLX reference page):
  - `https://vexdv.io/`
  - `https://vexdv.io/reference/vafm/` (read in full; confirms the P25/NXDN/
    YSF/DExtra reference pages exist via its sidebar)
  - `https://vexdv.io/users/supported-modes/`
  - `https://vexdv.io/developers/reflector-availability/`
  - `https://vexdv.io/reference/p25/`, `/reference/nxdn/`, `/reference/ysf/`,
    `/reference/dextra/` (existence confirmed; byte tables not re-read this
    session)
- N6JET amateur digital-voice reference (no licence statement), read
  2026-12-22:
  - `https://www.n6jet.com/dv-ports-guide.html` (all ports)
  - `https://www.n6jet.com/vexillum-reflector.html` (independent description;
    YSF = MMDVM convention, P25/NXDN simplified/Vexillum-specific)
  - `https://www.n6jet.com/ysf-ycs-fcs-reflectors.html` (FCS room naming;
    cited by the prior session, not re-fetched here)
- P25 standardized interfaces:
  - `https://en.wikipedia.org/wiki/P25_ISSI` (ISSI uses SIP/RTP; subsystem
    interconnect), read 2026-12-22
  - NIST "Project 25 Inter-RF Subsystem Interface Protocols"
    `https://www.nist.gov/communications-technology-laboratory/project-25-inter-rf-subsystem-interface-protocols` (ISSI per TIA-102.BACA-A), read 2026-12-22
  - TIA-102.BAHA "Project 25 Fixed Station Interface Messages and
    Procedures" (standards listing; sold via IHS, marked inactive), read
    2026-12-22
