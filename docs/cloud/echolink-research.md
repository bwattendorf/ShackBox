# cloud/echolink-research: what was gathered and what was not

Cloud session, 2026-12-24, no radio. Docs only: this branch adds
`docs/ECHOLINK_RESEARCH.md` and this summary, and one `docs/PROVENANCE.md`
row. **No code, nothing transmits, nothing on a radio, nothing connected to
the EchoLink network.** Not merged into master; Bruce's local session
reviews and merges.

## Task

Research, from public sources only, whether a ShackBox EchoLink client can
be built cleanly, answering: is EchoLink's protocol published outside GPL
programs; what Synergenics' / the operator's terms say about third-party
clients; how it checks licences (the user's own account); its audio codec
(GSM 06.10) and the ETSI spec; a size estimate; and a clear recommendation.

## No GPL source read

Per the task and CLAUDE.md, **no source of SvxLink, Qtel, TheLinkBox,
`microlink`, theBridge or any other EchoLink program was opened** — not
their `.c`/`.h`/`.cpp`, not their in-tree reverse-engineering notes. The
`microlink` and `rtpdir` README/landing pages were read as **prose only**
(for facts like ports and codec), via a summarising fetch, with nothing
copied. The svxlink.org `echolink_proxy_protocol` *documentation* page
redirected and was not usable this session; it was not needed.

## Findings (full detail in docs/ECHOLINK_RESEARCH.md)

- **Protocol published outside GPL?** No official spec. Ports and broad
  design are in non-GPL prose (UDP 5198 audio / 5199 RTCP / TCP 5200
  directory-login). Full packet-level detail is reverse-engineered and lives
  mostly in GPL projects — so ShackBox uses behaviour + public prose +
  captures of its own account, never that code. Independent non-GPL clients
  exist (existence proof that clean re-derivation is feasible).
- **Terms / third-party clients.** Access Policies don't forbid third-party
  software (many open clients exist), and contain no reverse-engineering or
  "official software only" clause as read. But: validation is
  per-licensed-operator; and **item 4 forbids "interconnect[ing] EchoLink
  with other VoIP systems that support direct access from a computer"** —
  which reads as blocking EchoLink↔DMR/YSF/AllStar cross-mode bridging.
  Privately run, access can be withdrawn without notice.
- **Licence check.** Of the operator, not the software: callsign validated
  against the government database (FCC/ULS in the US), one callsign per
  person, account+password. ShackBox would just use the user's own
  already-validated account; password masked, never logged.
- **Codec.** GSM Full Rate (RPE-LTP), GSM 06.10 = ETSI ETS 300 961 / 3GPP
  TS 46.010. 8 kHz, 13 kbps, 20 ms = 160 samples → 260 bits = 33 bytes per
  frame. Public standard, free, patents expired, test vectors included. No
  AMBE/DVSI licence. Write from the spec (or reuse ShackBox's own GSM);
  don't copy libgsm.
- **Size.** Codec dominates: Large if a new GSM-FR crate is needed, Medium
  if ShackBox already has GSM. EchoLink login+audio session is Medium.
- **Recommendation.** Buildable cleanly as a standalone EchoLink client
  (way 1: radio mic/speaker, no bridge), subject to two Bruce decisions:
  (a) comfort putting an AI-written client on a privately-run network (a
  courtesy note to the operator advised), and (b) **no cross-mode bridge**
  without resolving Access Policy item 4. RF link node (way 2) later, RF
  transmit bench-locked through tx_guard. Nothing connects to live servers
  from an automated session.

## Not done / open for Bruce

- Bruce's two decisions above (AI-written client on the live net; the item 4
  interconnect question for cross-mode).
- A courtesy note to the EchoLink operator (SharkRF EchoLink support).
- Confirming the exact TCP 5200 login record bytes and the UDP audio framing
  (frames-per-packet) — done later by capturing ShackBox's **own** validated
  account on the wire, not from GPL source.
- The Windows client's own EULA (if any) was not located this session; it
  would bind that program's users, not a clean-room client.

## Sources

Listed in the table at the end of `docs/ECHOLINK_RESEARCH.md`, each with its
URL and what it was used for. All public, all read 2026-12-24.
