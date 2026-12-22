# cloud/hs-provenance: provenance & licence audit of the hotspot reflector networks

Cloud session, 2026-12-22. No radio; nothing transmits. **Docs only** — no
code was read into, written to or changed in `crates/` or `firmware/`. The
subject, `crates/hsnet`, lives on branch `cloud/hotspot-nets` (33+4 passing
tests) and was **read, not modified**.

Deliverables on this branch:

- `docs/HS_NETWORKS.md` — the full audit: per-network provenance table
  (P25, NXDN, YSF, FCS, D-STAR DPlus/DExtra/DCS), a clean-room verdict, the
  P25 standardized-interface answer, and flags for Bruce.
- `docs/PROVENANCE.md` — three rows appended for `crates/hsnet`, carrying the
  audit-confirmed source licence and the P25/NXDN interop caveat. (The
  `cloud/hotspot-nets` branch, cut from an older master, also adds hsnet
  rows; at merge keep **one** set — these audit versions, which add the
  licence status and the interop flag. See "Merge note" below.)

## What was gathered (verified directly this session)

- **vexdv.io exists** and is Vexillum, a multi-mode amateur reflector by
  Steve Miller **KC1AWV** (Go, v0.2.0 beta). Site footer: **"© 2026 KC1AWV,
  Vexillum Developers, et al. All rights reserved."** Read: `/`,
  `/reference/vafm/` (in full), `/users/supported-modes/`,
  `/developers/reflector-availability/`.
- The **P25/NXDN/YSF/DExtra per-mode reference pages exist** — confirmed from
  the "Mode Protocol Reference" sidebar on the pages that were fetched.
- **No password/token** on P25, NXDN or YSF — confirmed on the developer
  page ("unauthenticated-first-packet UDP protocol").
- **All UDP ports confirmed** at N6JET `dv-ports-guide.html` (read in full,
  no licence statement): P25 41000, NXDN 41400, YSF 42000, FCS 42001,
  DPlus/REF 20001, DExtra/XRF 30001, DCS 30051.
- **Key interop finding** from N6JET `vexillum-reflector.html` (independent
  write-up by the operator): Vexillum's **YSF follows the mainstream MMDVM
  YSFReflector convention**; its **P25 and NXDN are simplified and
  Vexillum-specific, explicitly not the official spec**, and are not claimed
  to work against the standard P25Reflector/NXDNReflector networks.
- **P25 standardized side** (open question #2): the ISSI/CSSI/FSI are
  SIP/RTP/IP infrastructure interfaces in the **sold, paywalled** TIA-102
  series (ISSI = TIA-102.BACA-A per NIST; FSI = TIA-102.BAHA, confirmed title
  "Project 25 Fixed Station Interface Messages and Procedures", inactive,
  sold via IHS). No free complete byte-level spec; NIST hosts only
  supporting material. The hobby "P25 reflector" UDP format is the only
  publicly documented P25 network side, and it is unrelated to the TIA
  standard. Sources: Wikipedia "P25 ISSI", NIST ISSI page, the TIA listing.

## What was NOT gathered / could not be verified

- **The byte tables on `/reference/p25/`, `/reference/nxdn/`,
  `/reference/ysf/`, `/reference/dextra/` were not re-fetched.** They are not
  indexed by the available search engine, and the fetch tool needs a
  search-surfaced URL; this scheduled run had no interactive approver for a
  direct fetch. Their existence, ports, no-password model and documentation
  style are confirmed; the exact field layouts in `crates/hsnet` still rest
  on the `cloud/hotspot-nets` author's reading and want a line-by-line
  re-read plus a bench check against a live reflector.
- **No native FCS connect/ping source, no DPlus/DCS link-handshake source.**
  Confirmed (as the prior session found) that no citable non-GPL byte-level
  description is publicly available; `crates/hsnet` correctly builds only the
  addressing for these. Not resolved this session.
- **Vexillum's software licence** is still unconfirmed (its repo was down per
  N6JET). Does not affect the crate (no Vexillum source read), noted only so
  no one assumes it is open-source.

## Clean-room verdict

`crates/hsnet` could have been (and was, per its branch) built **without**
reading any off-limits GPL/closed source. Every format it builds has a
public non-GPL description; the two cases with no clean public source
(native FCS, DPlus/DCS handshakes) are exactly the ones it declined to build.
One qualification for the record: the primary source is Vexillum's published
docs under "all rights reserved", relied on for **interoperability facts
only** (ports, tags, field order) and re-expressed in our own code — standard
clean-room, not an openly-licensed spec.

## Flags for Bruce (nothing changed in code)

1. P25/NXDN framing follows Vexillum's *simplified* protocol — cleanly
   sourced but may not interoperate with the mainstream
   P25Reflector/NXDNReflector networks. Bench-check before relying on it.
2. YSF follows the mainstream MMDVM YSFReflector convention — best placed.
3. Primary source is "all rights reserved" published docs (facts only).
4. Native FCS and DPlus/DCS handshakes have no clean public source — left
   unbuilt on purpose.
5. The four Vexillum reference pages' byte tables were not re-fetched this
   run; a later interactive session should open them and check the crate's
   field layouts line by line.

## Merge note for the laptop

`cloud/hotspot-nets` and this branch both touch `docs/PROVENANCE.md` and both
add hsnet rows (that branch was cut from an older master, so a 3-way merge
will show the divergence too). Resolve by keeping **this** branch's three
hsnet rows (they add the source licence and the interop caveat) and dropping
the plainer ones from `cloud/hotspot-nets`. `docs/HS_NETWORKS.md` is new here
and does not conflict.

## Checks that actually ran

- Web fetches (2026-12-22): vexdv.io `/`, `/reference/vafm/`,
  `/users/supported-modes/`, `/developers/reflector-availability/`; N6JET
  `dv-ports-guide.html`, `vexillum-reflector.html`; Wikipedia P25 ISSI; NIST
  ISSI page; TIA-102.BAHA standards listing. All returned content and are
  cited in `docs/HS_NETWORKS.md`.
- No build, no tests: this branch changes only Markdown. `crates/hsnet` was
  not compiled or modified here (it is not on this branch's master base).
