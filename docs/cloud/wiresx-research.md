# cloud/wiresx-research: what was gathered and what was not

Cloud session, 2026-12-24, no radio. **Docs only.** This branch adds
`docs/WIRESX_RESEARCH.md` and this summary. No code, nothing transmits,
nothing on a radio. Branched from `bench-1223`, not merged into master;
Bruce's local session reviews and merges.

## Task (issue #92)

Research, from public sources only, WIRES-X versus YSF/FCS reflectors for
ShackBox: what WIRES-X is, Yaesu's terms, what is publicly documented, the
open path (a YSF/FCS room picker from DVRef's CC BY 4.0 lists), with a
recommendation and a size estimate. No code. No GPL gateway source read.

## What was done

- Wrote `docs/WIRESX_RESEARCH.md`: short answer + recommendation up front,
  then what WIRES-X is (Yaesu's closed network: HRI-200/PDN node, Yaesu PC
  software, Yaesu-issued 5-digit node/room IDs, registration on Yaesu's
  server), WIRES-X vs the open YSF/FCS reflector networks (same C4FM audio,
  community-run, hotspot-reachable), what is and is not publicly documented
  (the WIRES-X network protocol is **not** published — only reverse
  engineering, which we won't do), Yaesu's terms, the open path ShackBox
  should take, a size estimate, and a dated source list.

## Findings in one line each

- WIRES-X is Yaesu's **closed, proprietary** internet-linking network; a
  node is Yaesu hardware (HRI-200 or PDN) + Yaesu software + a Yaesu-issued,
  registered node ID. A hotspot cannot connect to WIRES-X directly.
- Yaesu publishes **no** WIRES-X network protocol; the only public technical
  detail comes from packet-capture reverse engineering (off-limits here).
- The **open path** is the YSF (and FCS) reflector networks: same C4FM, run
  by the community, reachable from a hotspot. ShackBox already receives YSF
  reflectors (`crates/hsnet`) and has a DV room directory (`crates/dvdir`,
  DVRef CC BY 4.0).
- **Recommended feature:** a YSF/FCS **room picker with connect/disconnect
  on the radio**, fed by the existing directory. No Yaesu branding; our own
  wording and icons.
- **Size:** YSF room picker = **small** (mostly wiring existing parts). FCS
  listing = tiny; FCS **linking** = medium and **blocked** on a citable
  non-GPL protocol source. A real WIRES-X client = **out of scope** (closed,
  reverse engineering, terms).

## Sources

All cited with read-dates in `docs/WIRESX_RESEARCH.md`: Yaesu UK HRI-200
page and a Yaesu FT2DR WIRES-X manual page (2026-12-24), New England Digital
Radio and SkyHubLink explainers (2026-12-24), the TAPR DCC 2017 K9EQ talk
(2026-12-24, for the RF/network split and the reverse-engineering fact
only), Wikipedia, and the repo's own `docs/HS_NETWORKS.md`,
`docs/PROVENANCE.md` (DVRef CC BY 4.0, YSF framing, FCS not found non-GPL),
`docs/DVDIR_FORMAT.md` and `docs/IDEAS.md`.

## Provenance / clean-room

No GPL/LGPL/AGPL source read. No code, fixtures or constants added — pure
documentation — so no `docs/PROVENANCE.md` row is required for this branch.
No Yaesu names, artwork or icons are proposed for the UI. No radio; nothing
transmits.

## Not done

- Yaesu's exact current WIRES-X terms-of-use text (behind the portal) not
  fetched; the doc records only what Yaesu's public product page and manuals
  state (registration + T&Cs required) and recommends Bruce read the current
  terms directly before any WIRES-X-touching work (which is not recommended).
- FCS native connect/ping protocol: no citable non-GPL source found
  (consistent with the repo's earlier hotspot-networks audit).
