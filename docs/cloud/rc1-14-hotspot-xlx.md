# RC1 job 14 — Hotspot networks (DCS, XLX, FCS, REF)

Branch `cloud/rc1-14-hotspot-xlx`, from `cloud/b4-rc-next`. Cloud session,
2026-12-26. No ARM build here (host tests, `cargo test` and the simulator
only). Nothing on the air: these hotspot networks are receive-only in this
firmware, as the others are; no transmit path, lock, watchdog, SWR, band
plan or `tx_guard` was touched. `tools/test_tx_paths.py` is unchanged.

## The job, and what the research found

Job 14 asked for **DCS, XLX and FCS** "from published descriptions",
**REF** "as far as it can be done without a closed registration", and to
"say what is not possible". A prior session (`cloud/hotspot-nets` /
`cloud/hs-provenance`, docs/HS_NETWORKS.md) had already built the
**addressing** (names, modules, ports) for REF/XRF/DCS and FCS room names,
and found no citable non-GPL byte-level source for the DCS/DPlus/FCS *link
handshakes*. I repeated the research (WebSearch/WebFetch):

- **Vexillum reference** (vexdv.io) has protocol pages only for DExtra,
  DMR, M17, NXDN, P25, VAFM and YSF — **no DCS, DPlus, FCS or XLX page**
  (re-confirmed 2026-12-26).
- The **qsl.net / KB9MWR** D-STAR documents (`DSTARUncovered.pdf`, the
  DCS-reflectors overview, ON1ARF's "formats of files and UDP-streams"
  PDF) describe the **over-the-air / gateway stream**, not the reflector
  link handshakes.
- **F4FXL**, "REF, XRF, DCS, XLX: what's the difference?"
  (https://f4fxl.org/ref-xrf-dcs-xlx-whats-the-difference, read
  2026-12-26): an **XLX reflector runs the REF, XRF and DCS protocols**
  plus its own interlink; a client reaches an XLX module with the
  **DExtra** protocol ("to reach XLX208 module C you use XRF208C ... not
  XLX208C"). And: **DPlus (REF) requires US-Trust registration**.

So the only reflector family that can be built from a citable non-GPL
description — beyond the DExtra link the firmware already has — is **XLX,
through DExtra**. DCS, native FCS and DPlus still have no open byte-level
link source, and REF additionally needs a closed registration.

## What is built

**XLX reflectors, linked via DExtra.** XLX needs no new link protocol: it
speaks DExtra, which ShackBox already has (`firmware/src/app/dextra.c`).

- `crates/hsnet/src/dstar.rs` (PC twin / published-description core):
  - `Family::Xlx` added (prefix `XLX`, reached on port 30001).
  - `Reflector::parse` accepts XLX names with a 3-character **alphanumeric**
    designator (`XLX307`, `XLXUSA`) and keeps it in a new `code` field;
    REF/XRF/DCS still require three digits.
  - `Family::link_with()` encodes what is possible: `Xrf → Xrf`,
    `Xlx → Xrf` (link as DExtra), `Ref → None`, `Dcs → None`;
    `Family::blocked_reason()` gives the short why for REF and DCS.
- `firmware/src/app/dextra.c` / `.h`: `dextra_dstar_ref()` accepts an XRF
  (`XRF`+3 digits) or XLX (`XLX`+3 alphanumerics) name and reports which;
  REF and DCS are refused. `dextra_ref` stays XRF-only (the
  `xreflector.net` DNS fallback is XRF-only).
- `firmware/src/app/hotspot.c`:
  - `configure_link` uses `dextra_dstar_ref`; an XLX name links by host
    (typed HOST or `REFLECT.CSV`), with no `xreflector.net` fallback.
  - `hotspot_set_ref` accepts XLX ("XRF and 3 digits, or XLX and 3
    characters").
- `firmware/src/app/dvdir_pick.c` / `.h` (pure, host-tested): DV GW SETUP's
  **LIST** makes XLX pickable under the D-STAR network (fills REFL + HOST,
  links via DExtra). REF and DCS stay greyed with honest reasons; new codes
  `DVG_REF_REG` and `DVG_DCS_NOPROTO`.
- `firmware/src/app/hotspot_ui.c`: `grey_text` maps the two new codes to
  lang keys.
- Screen words (English + Japanese, `lang.py` regenerated): new keys
  `HOTSPOT_LIST_REF_REG` ("REF: needs D-STAR registration"),
  `HOTSPOT_LIST_DCS_NOPROTO` ("DCS: no open link protocol"); the REFLECTOR
  prompt now says "XRF and 3 digits, or XLX (XRF012, XLX307)".

**Settings:** none. XLX rides the existing D-STAR network, host and module,
so `pad_j14` stays reserved at 0 (`firmware/docs/SETTINGS_MAP.md` updated).

## What is NOT done, and why (the "say what is not possible")

- **DCS (native link):** not built. No citable non-GPL byte-level
  description of the DCS connect/poll/voice handshake exists; the byte form
  lives only in GPL gateway source (ircDDBGateway, xlxd, …), which is
  off-limits. Addressing only. The LIST greys it "DCS: no open link
  protocol".
- **REF (DPlus):** not built, for **two** reasons. (a) Same missing
  byte-level source as DCS. (b) A DPlus reflector links only a call sign
  **registered in the D-STAR "US Trust" gateway system** — a closed
  registration ShackBox cannot grant itself, so even a correct protocol
  would be refused for an unregistered call. The LIST greys it "REF: needs
  D-STAR registration".
- **FCS (native link):** not built. No citable non-GPL byte-level source
  for the FCS connect/ping. Room naming only (as before). Many clients
  reach FCS through a YSF→FCS gateway using the YSF framing; that path is
  not wired here.
- **XLX on DMR / Fusion:** an XLX reflector's DMR and YSF sides are
  reachable by setting NET to DMR or YSF and pointing it at the XLX's DMR /
  YSF address and module — this is configuration of the existing networks,
  not new code, and was not separately wired or tested.
- **Encrypted calls:** unchanged — blocked/shown-not-played as on the other
  networks (this job added no voice path).

To finish DCS / native FCS / DPlus later needs either a citable non-GPL
byte-level description appearing, or a packet capture from a reflector the
operator runs themselves (never off-limits gateway source); DPlus also
needs the US-Trust registration question resolved.

## Tests (host `gcc`, this session)

| Test | Result | Was |
|---|---|---|
| `cargo test -p hsnet` | 45 passed, 0 failed (incl. fuzz) | 43 |
| `cargo clippy -p hsnet --all-targets` | clean | — |
| `test_dextra` | 8527 checks, 0 failed | 8508 |
| `test_dvdir_pick` | 201 checks, 0 failed | 193 |
| `test_lang` | 14448 checks, 0 failed (run from `build/test`) | — |
| `test_dvstream` | 55 checks, 0 failed | 55 |
| `test_hs_nets` | 179 checks, 0 failed | 179 |
| `lang.py gen --check` | 1 checks, 0 failed | — |
| `lang.py check ja.txt` | 3559/3559 translated, 0 skipped | — |

Could **not** run here (no `mkfs.vfat`; `dosfstools` not installable in
this environment): `test_settings` and `test_dvdir_card`, which build a FAT
image. I made **no** change to `settings.h` (so `pad_j14[4]` and the
`test_job_block` check are untouched); `dvdir_card.c` is unchanged. Both
should be run at the merge.

New/changed test coverage: `test_dextra` adds `dextra_dstar_ref` cases
(XRF/XLX accepted, REF/DCS/bad-length refused, `is_xlx` NULL-safe);
`test_dvdir_pick` adds XLX pickable under D-STAR (fills REFL `XLX307` +
host), REF greyed `DVG_REF_REG`, DCS greyed `DVG_DCS_NOPROTO`, and their
reason strings. The three stale assertions that said XLX/REF/DCS were all
`DVG_NOT_BUILT` were updated to the new deliberate behaviour (not weakened;
coverage grew).

## What the merge needs

- The **ARM build** (not possible in the cloud): keep stacks/RAM small —
  this job adds no buffers; `dextra_dstar_ref` and the dvdir_pick changes
  are tiny.
- Run `test_settings` and `test_dvdir_card` on the build machine (they need
  `mkfs.vfat`).
- Run the full `make test` and the screen self-test; walk DV GW SETUP's
  LIST and the REFLECTOR keyboard.

## What must be checked on the radio

1. DV GW SETUP, NET = DExtra: set REFLECTOR to an **XLX** name (e.g.
   `XLX307`), MODULE a letter, and HOST the XLX reflector's address (or an
   entry in `\SHACKBOX\CONFIG\REFLECT.CSV`); LINK and confirm it links and a
   call on that module plays. (Needs Wi-Fi and a reachable XLX reflector.)
2. An XRF reflector still links as before (no regression).
3. In the LIST (if a `DVDIR.BIN` is present): an XLX entry is pickable and
   fills REFL + HOST; REF and DCS show greyed with "needs D-STAR
   registration" / "no open link protocol"; FCS still greyed.
4. The REFLECTOR prompt reads "XRF and 3 digits, or XLX (XRF012, XLX307)",
   in English and in Japanese.
5. Nothing new keys: this is receive-only (confirm no transmit on LINK).

## Clean-room / rules

Only published, non-GPL sources were read (the F4FXL article; the Vexillum
and N6JET pages already cited; the qsl.net PDFs, which turned out not to
cover the link handshakes). No gateway/reflector source (ircDDBGateway,
xlxd, urfd, MMDVMHost, the *Reflector programs) was read or copied. No real
call sign, radio ID, name or e-mail is in the code, tests or docs (examples
use `XLX307`, `XLXUSA`, `example.net`). Provenance recorded in
`docs/PROVENANCE.md` and `docs/HS_NETWORKS.md`.
