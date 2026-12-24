# WIRES-X vs YSF/FCS: research (issue #92)

Status: **research only, no code.** Written by a cloud session on branch
`cloud/wiresx-research` for Bruce's question of 2026-12-23 (issue #92):
build the WIRES-X "rooms and nodes" experience on ShackBox, research first.
This answers: what WIRES-X is, how it differs from the open YSF/FCS
reflector networks, what Yaesu's terms say, what is publicly documented and
what is not, and the open path ShackBox should take, with a recommendation
and a size estimate.

**Clean-room.** Public pages and Yaesu's own public manuals only, each
cited with the date it was read. No GPL gateway or reflector source was
read (YSFGateway, YSFClients, MMDVMHost, Pi-Star, WPSD, DMR2YSF, openSPOT
firmware). No Yaesu names, artwork or icons go in ShackBox's UI. Every line
is a fact with a source **[F]** or an estimate/opinion with its reasoning
**[E]**. Not legal advice.

## The short answer (recommendation)

1. **WIRES-X is Yaesu's closed, proprietary internet-linking network.** A
   node is a Yaesu radio plus a PC running Yaesu's WIRES-X software, joined
   to the internet through Yaesu's HRI-200 interface or a Yaesu "PDN"
   (portable digital node); the node and room IDs are issued by Yaesu after
   registration on Yaesu's own server, and the rooms live on Yaesu/Yaesu-node
   infrastructure. **[F]**
2. **Yaesu publishes no WIRES-X network protocol.** The air interface
   (C4FM) is documented, but the internet side is undocumented; the only
   public technical descriptions of the WIRES-X *network* protocol come
   from reverse-engineering (packet captures), which ShackBox will not do
   and will not copy. **[F]/[E]**
3. **So ShackBox does not build a WIRES-X node or client.** Doing it would
   need reverse-engineered, undocumented frames and would run against
   Yaesu's terms and this repo's clean-room rule. **[E]**
4. **The open path is the YSF and FCS reflector networks**, which carry the
   same C4FM audio over the internet but are run by the amateur community,
   not Yaesu, and are reachable from a hotspot. ShackBox already receives
   YSF reflectors in the hotspot (`crates/hsnet`) and already has a DV room
   directory (`crates/dvdir`, DVRef's CC BY 4.0 lists). The feature to build
   is a **YSF/FCS room picker with connect/disconnect on the radio's
   screen**, fed by that directory. **[F]/[E]**
5. **Estimate:** the YSF room picker (list from `crates/dvdir`, link/unlink
   on the existing YSF hotspot link, a LIST/connect page) is a **small,
   mostly-wiring job** on top of what exists. FCS linking is a **medium**
   add that is currently **blocked** on a citable non-GPL protocol source.
   A real WIRES-X client is **out of scope** (closed, needs reverse
   engineering). Numbers in the "Size estimate" section. **[E]**

## What WIRES-X is

WIRES-X (Wide-coverage Internet Repeater Enhancement System) is Yaesu's
system for linking amateur stations over the internet, carrying Yaesu's
C4FM digital voice (and analog FM) between distant stations. **[F]**
(Wikipedia, "Wide-coverage Internet Repeater Enhancement System", read
2026-09; Yaesu UK HRI-200 page, read 2026-12-24.)

- **A node is Yaesu hardware + Yaesu software.** A WIRES-X node is a
  compatible Yaesu transceiver plus a PC with internet access; the radio and
  PC are joined by Yaesu's **HRI-200** interface (or, in "PDN"/direct mode,
  by a supported radio's own USB connection), and the PC runs **Yaesu's
  WIRES-X software**. The HRI-200 is sold as the piece that connects the
  radio to the computer for WIRES-X. **[F]** (Yaesu UK HRI-200 page, read
  2026-12-24: "connects to Yaesu radios via the included cables and to a
  computer by USB"; "WIRES-X Software", setup disk; New England Digital
  Radio, "How Yaesu Wires-X Work", read 2026-12-24: a node is "a compatible
  Yaesu radio plus a PC", HRI-200 "typically" used.)
- **IDs are issued by Yaesu after registration.** Yaesu provides each node
  with a DTMF ID (a 5-digit number) and a user ID (an alphanumeric name, up
  to ~10 characters); "YAESU provides identification names with the WIRES-X
  nodes." Using the HRI-200 requires registration on Yaesu's WIRES-X server
  first, and "Terms and Conditions apply." **[F]** (Yaesu FT2DR WIRES-X user
  ID manual page, read 2026-12-24; Yaesu UK HRI-200 page, read 2026-12-24:
  "Registration on the WIRES-X Server is required before the HRI-200 can be
  used".)
- **Rooms vs nodes.** A *node* is one gateway station; a *room* is a shared
  meeting place many nodes and repeaters connect to at once. A user switches
  rooms or nodes from the radio by its WIRES-X menu or by DTMF, selecting a
  node/room by its 5-digit ID or by searching its name. Active nodes and
  rooms are listed on Yaesu's website (owners may hide their own). **[F]**
  (New England Digital Radio, read 2026-12-24; Yaesu FT2DR manual, read
  2026-12-24.) The specific over-the-air command forms Yaesu documents are
  analog DTMF (connect by `#` + the 5-digit ID, disconnect, status); this
  was recorded in the earlier #92 research note (2026-12-23) and is not
  re-verified here. **[F, prior note]**

## WIRES-X versus YSF / FCS reflectors

The key point for ShackBox: **C4FM is the over-the-air modulation; WIRES-X
is only one choice of what to do with it on the internet.** The amateur
community runs its own reflector networks over the same C4FM audio, and
those are open and reachable from hotspots.

- **YSF reflectors** (Yaesu System Fusion Reflector network) use the same
  C4FM modulation but are **not** part of WIRES-X and are **not** run by
  Yaesu: "YSF is not WIRES-X … run by a separate group", and a hotspot
  (Pi-Star / MMDVM and the like) connects to a YSF reflector by picking it
  from a reflector list. **[F]** (SkyHubLink, "YSF, WIRES-X & Pi-Star", read
  2026-12-24.)
- **WIRES-X is proprietary and does not bridge.** The same source calls
  WIRES-X "Yaesu's proprietary system for linking repeaters across the
  internet" and says that, being proprietary, it does not allow easy
  bridging to other modes, and that **"You cannot connect to Wires-X
  directly with a hotspot."** **[F]** (SkyHubLink, read 2026-12-24.)
- **FCS reflectors** are a second open C4FM reflector family (names
  `FCS00nnn` / `FCSxxx-yy`), also community-run and hotspot-reachable. Their
  room lists are public, but a citable non-GPL description of the native FCS
  connect/ping protocol has **not** been found (see "What is documented").
  **[F]** (ShackBox `docs/HS_NETWORKS.md` and `docs/PROVENANCE.md`, the
  hotspot-networks audit, 2026-12-22.)
- A conference talk on System Fusion internals frames the split the same
  way ShackBox should: C4FM is "the RF segment" and WIRES-X is "the
  Networking segment"; that talk reached its WIRES-X detail by **reverse
  engineering** (Wireshark captures), which confirms the network side is not
  published by Yaesu. **[F]** (TAPR DCC 2017, K9EQ, "Fusion from the
  Inside", read 2026-12-24 — cited for the RF/network split and the
  reverse-engineering fact only; its captured frame tables are **not** used.)

So on RF a ShackBox user on C4FM is already compatible with Fusion radios
and repeaters; the open internet side is YSF/FCS, not WIRES-X.

## What is publicly documented, and what is not

Documented (public, citable, usable):

- **The C4FM air interface** (modulation, DG-ID) — already in ShackBox's
  YSF receive/transmit (Open705's work) and the DG-ID setting. **[F]**
- **The YSF reflector internet protocol** — ShackBox's `crates/hsnet` YSF
  framing was built from public documentation (the WPSD host-file manual and
  a published reflector reference), not from gateway source; ports and the
  "unauthenticated first packet" model are public. **[F]**
  (`docs/HS_NETWORKS.md`, `docs/PROVENANCE.md`, 2026-12-22.)
- **Reflector host lists** — DVRef's reflector directory (YSF, and other DV
  networks) is public under **Creative Commons Attribution 4.0** and already
  wired into `crates/dvdir` / `tools/dvdir_fetch.py` with attribution.
  **[F]** (`docs/PROVENANCE.md` DVRef row; dvref.com/aup/, read 2026-12-23.)
- **WIRES-X radio-side operation** (menu, DTMF connect-by-ID, room/node
  concept) — documented in Yaesu's own public user manuals. Useful only for
  understanding, not for a client. **[F]**

Not documented (so off-limits to build from):

- **The WIRES-X internet/network protocol.** Yaesu publishes no
  specification for it. The only public technical descriptions come from
  packet-capture reverse engineering; ShackBox will not reverse-engineer it
  and will not copy such captures. **[F]/[E]**
- **The native FCS connect/ping protocol** — the room names and ports are
  public, but no citable non-GPL byte-level description was found, so FCS
  linking stays unbuilt until one is (the repo's hotspot audit reached the
  same conclusion). **[F]** (`docs/PROVENANCE.md`, 2026-12-22.)

## Yaesu's terms

- Using the HRI-200 / WIRES-X requires **registration on Yaesu's WIRES-X
  server**, and the HRI-200 product page states **"Terms and Conditions
  apply,"** linking to Yaesu's WIRES-X site; node and room IDs are issued by
  Yaesu. **[F]** (Yaesu UK HRI-200 page, read 2026-12-24; Yaesu FT2DR
  manual, read 2026-12-24.)
- The practical reading for ShackBox: WIRES-X is a **registered membership
  on Yaesu's own network with Yaesu-issued IDs on Yaesu-controlled
  infrastructure**, and its software is Yaesu's licensed software. A
  third-party WIRES-X node/client would need (a) an undocumented,
  reverse-engineered protocol (barred by this repo's clean-room rule) and
  (b) a relationship with Yaesu's server and ID system that ShackBox does
  not have and cannot assume. **[E]**
- The exact text of Yaesu's current WIRES-X terms of use was not fetched
  this session (it sits behind Yaesu's portal/registration). This doc does
  not quote those terms; it records only what Yaesu's public product page
  and manuals state (registration and T&Cs required). **[F]** Before any
  WIRES-X-touching work (which is not recommended), Bruce should read
  Yaesu's current WIRES-X terms directly. **[E]**

## The open path for ShackBox (recommended)

Give ShackBox the *experience* a Fusion operator wants — "see rooms, pick
one, connect, disconnect, from the radio" — on the **open YSF (and later
FCS) reflector networks**, not WIRES-X. This reuses what the repo already
has:

1. **Room list** from `crates/dvdir` (the DV directory, DVRef CC BY 4.0,
   credited; `DVDIR.BIN` on the card, offline-first). YSF reflectors already
   appear in that directory. **[F]**
2. **Link / unlink** on the hotspot's existing YSF reflector path
   (`crates/hsnet` YSF framing; receive is built, "unauthenticated first
   packet", no password). **[F]**
3. **On-radio page**: a LIST key in DV GW SETUP for the current network
   (the repo already describes this for the DV directory), with search,
   that fills the YSF host/port from the picked room and a CONNECT /
   DISCONNECT control, and shows the linked room and listener count. The
   plumbing (`ysf_core.c` can emit the YSF gateway's DTMF room-change
   frames) already exists. **[F]** (issue #92; `docs/IDEAS.md` DV network
   directory and WIRES-X entries; `docs/DVDIR_FORMAT.md`.)
4. **No Yaesu branding**: the page is "YSF rooms" / "C4FM reflectors", our
   own wording and icons; never "WIRES-X", never Yaesu artwork. **[E]**
5. **FCS** rooms can be listed from the directory now (names are public) but
   **linking stays disabled** until a citable non-GPL FCS protocol source
   exists; show FCS rooms greyed or omit them from the connect action until
   then. **[E]**
6. Transmit (keying a Fusion handheld through the radio, or a network PTT
   to a reflector) stays behind ShackBox's transmit switch, power cap, SWR
   trip and watchdog, and is bench-locked, exactly as the rest of the
   hotspot work — unchanged by this feature. **[F]** (CLAUDE.md,
   `docs/IDEAS.md` hotspot entries.)

Optional, low-risk nicety: accept a typed `#nnnnn`-style 5-digit ID as a
shortcut that maps to a YSF room in the directory (our own shortcut, using
only the public idea of "a numeric room ID"; no WIRES-X network frames).
**[E]**

## Size estimate

Rough, by ShackBox's usual "one slice, tested" measure; estimates, not
measured. **[E]**

- **YSF room picker + connect/disconnect on the radio** (list from
  `crates/dvdir`, link on the existing `crates/hsnet` YSF path, a LIST /
  CONNECT / DISCONNECT page, linked-room + listener display): **small**,
  mostly wiring of parts that exist. On the order of one firmware page plus
  a thin library query helper and its host tests; a few hundred lines,
  one PR-sized slice. The receive link, the directory and the format are
  already built. Needs a radio test (Wi-Fi joined, a live YSF reflector).
- **Typed numeric-ID shortcut**: **tiny** add on top of the picker.
- **FCS listing (no link)**: **tiny** (the directory already can carry FCS
  names). **FCS linking**: **medium and currently blocked** — needs a
  citable non-GPL FCS connect/ping description first; do not build from GPL
  gateway source.
- **A real WIRES-X node or client**: **out of scope** — closed, needs
  reverse-engineered undocumented frames, and runs against Yaesu's terms and
  this repo's clean-room rule. Recommend **not** building it.

## Sources (all read on the date shown)

- Yaesu UK, "HRI-200", https://www.yaesu.co.uk/hri-200/ (read 2026-12-24):
  HRI-200 connects a Yaesu radio to a PC by USB, runs Yaesu's "WIRES-X
  Software", "Registration on the WIRES-X Server is required", "Terms and
  Conditions apply".
- Yaesu FT2DR WIRES-X manual, "WIRES-X user ID",
  https://www.manualslib.com/manual/937189/Yaesu-Ft2dr.html?page=5 (read
  2026-12-24): Yaesu provides node IDs (5-digit DTMF ID + alphanumeric user
  ID); active nodes/rooms listed on Yaesu's site; closed-room concept.
- New England Digital Radio, "How Yaesu Wires-X Work",
  https://newenglanddigitalradio.com/wordpress/index.php/how-yeasu-wires-x-work/
  (read 2026-12-24): a node is a Yaesu radio + PC + (typically) HRI-200;
  rooms vs nodes; connect by DTMF or menu.
- SkyHubLink, "YSF, WIRES-X & Pi-Star",
  https://skyhublink.com/ysf-wires-x_pi-star/ (read 2026-12-24): "YSF is not
  WIRES-X"; WIRES-X is "Yaesu's proprietary system"; "You cannot connect to
  Wires-X directly with a hotspot"; a hotspot links to a YSF reflector by
  reflector number.
- TAPR DCC 2017, Chris Petersen K9EQ, "Fusion from the Inside",
  https://files.tapr.org/meetings/DCC_2017/DCC2017-Fusion_from_the_Inside_Chris_Petersen_K9EQ.pdf
  (read 2026-12-24): C4FM is "the RF segment", WIRES-X is "the Networking
  segment"; WIRES-X detail obtained by reverse engineering (Wireshark). Used
  for the RF/network split and the reverse-engineering fact only; no frame
  tables used.
- Wikipedia, "Wide-coverage Internet Repeater Enhancement System",
  https://en.wikipedia.org/wiki/Wide-coverage_Internet_Repeater_Enhancement_System
  (read 2026-09): WIRES-X carries C4FM over the internet.
- ShackBox repo docs (this repo), read 2026-12-24: `docs/IDEAS.md`
  (WIRES-X rooms and nodes, DV network directory), `docs/HS_NETWORKS.md`
  and `docs/PROVENANCE.md` (hotspot-network provenance audit; DVRef CC BY
  4.0; YSF framing from public docs; FCS protocol not found in a non-GPL
  source), `docs/DVDIR_FORMAT.md`. Issue #92 (bwattendorf/ShackBox).
- DVRef AUP, https://dvref.com/aup/ (read 2026-12-23, via the repo's DVRef
  provenance row): reflector directory data under Creative Commons
  Attribution 4.0.

No GPL/LGPL/AGPL source was read. No code or fixtures were added by this
research, so no `docs/PROVENANCE.md` row is required for it; the sources
above are documentation and public pages, cited in our own words.
