# rc1-10 — Code plug exports and the browser tools on the site

Job 10 of docs/cloud/RC1_JOBS.md, on branch `cloud/rc1-10-site-tools` from
`cloud/b4-rc-next`. Two parts: (1) Yaesu ADMS and Icom memory CSV **export**
from the code plug tool, as far as published formats allow; (2) the browser
tools in `web/` (code plug, map maker, presets, themes) published as pages
of the ShackBox site. Library/web/site/docs only; no `firmware/`, no
transmit code, no settings bytes. Commits as `local <local@localhost>`.

## Built

### 1a. Icom memory CSV export

`crates/codeplug/src/icommem.rs::write` and `web/codeplug.js` `icomMemWrite`
(byte for byte the same). Each analog FM/WFM/AM/SSB/CW/RTTY and D-STAR
channel becomes one row of the CS-705 / `Csv\MemoryCh` memory-channel CSV,
numbered in book order, group from the first zone that holds it:

- FM/NFM keeps a CTCSS tone (TONE / TSQL) or a DCS code (DTCS Code and
  Polarity; a channel whose transmit and receive DCS codes differ keeps the
  transmit code, reported).
- A repeater shift is Dup DUP+/DUP- with Offset; a receive-only channel is
  written simplex (the format has no transmit-off mark, reported).
- D-STAR keeps Your/RPT1/RPT2 Call Sign (Your = CQCQCQ; a reflector link is
  not a memory field, reported).
- The digital network modes (DMR, YSF, P25, NXDN, M17) are left out — the
  same set CHIRP holds.
- Written as comma + `.` decimal; the importer also reads the `;` +
  decimal-comma form.

It **round-trips** through this crate's own `icommem::import` with no
refusals. It is the same format the existing importer reads, so the column
source is already in docs/PROVENANCE.md (a real IC-705 export + the IC-705
Advanced Manual).

### 1b. Yaesu FTM-6000 ADMS CSV export

New module `crates/codeplug/src/adms.rs::write` and `web/codeplug.js`
`admsWrite` (byte for byte the same). There is no single "Yaesu ADMS"
format — each ADMS version and radio differs, several column-position based
with model-specific C4FM fields. The one cleanly published, header-less,
comma-separated layout is the FTM-6000's (n1lks.oddbit.com/docs/ftm-6000/
csvformat, read 2026-12-26, recorded in docs/PROVENANCE.md): 19 fields a
line, analog **FM and AM only** (narrow is its own field; the CSV carries
no C4FM/AMS field). So the exporter writes that layout:

- Analog FM/NFM and AM channels only; every other mode (WFM, SSB, CW, RTTY
  and all digital) is left out and reported.
- Fields a ShackBox channel does not track are fixed, documented defaults:
  transmit power HIGH, tune step 25 kHz, name tag OFF, clock shift OFF.
- Names are cut to 6 characters (reported); a repeater shift is `+RPT`/
  `-RPT` with the offset; a receive-only channel is written simplex
  (reported); a DCS code is kept but its polarity is not (the layout has
  none, reported).

### 1c. Export report

`crates/codeplug/src/export.rs` and `web/codeplug.js` `exportReport` now
cover six targets (AnyTone, OpenGD77, CHIRP, Icom repeater list, Icom
memory CSV, Yaesu FTM-6000 ADMS): a line per channel each target cannot
hold and per field it cannot keep. The builder's save panel links
`MEMORY.csv` and `ADMS.csv` beside the existing exports.

### 2. The browser tools as pages of the site

`site/tools/` holds the four tools as **byte-identical copies** of the
`web/` tools the radio serves from its Wi-Fi page (the copies, not new
code): the code plug builder (`codeplug.html`, `codeplug.js`), the map
maker (`mapmake.html`, `osmpbf.js`, `mapmake.js`, `o7map.js`), the presets
editor (`presets.html`, `presets.js`) and the theme editor
(`theme-editor.html`, `theme-editor.css`, `theme.js`, `layout.js`,
`pack.js`, `theme-editor-default.js`, `theme-editor.js`). A landing page
`site/tools/index.html` in the site style lists them; the home page footer
links it. Each tool keeps its own `connect-src 'none'` CSP: everything runs
in the browser, files come in through a file picker and leave as downloads,
nothing is uploaded or fetched. **Nothing is published by this branch** —
the site deploys to GitHub Pages only on a push to `master` with
`SHACKBOX_PAGES = on` (pages.yml), i.e. at release.

## Tests (ran this session; counts)

- `cargo test -p codeplug --release`: **20 passed, 0 failed** (was 18). New:
  `icommem_export` (golden `own.icommem.csv` + round-trip, no refusals,
  channel count = held modes), `adms_export` (golden `own.adms.csv` + every
  line 19 comma fields numbered from 1 ending `0`, channel count = FM/AM).
  `export_report_lists_what_each_target_drops` extended to check the Icom
  memory section keeps a D-STAR channel.
- `cargo clippy -p codeplug --release`: clean (the workspace's `-D warnings`
  / no-panic lints; no `unwrap`/`expect`/`panic`/indexing added).
- `cargo fmt -p codeplug -- --check`: clean.
- `node web/test/codeplug.test.js`: **19 passed** (was 17). New: "Icom
  memory CSV export as Rust" (round-trips through `cp.icomMem`), "Yaesu
  FTM-6000 ADMS export as Rust". The JS exporters produce the Rust goldens
  byte for byte; the page still has no inline/remote script fetch.
- `node tools/site_test/test_tools.mjs` (new): **76 passed, 0 failed** —
  each `site/tools/` file identical to `web/`, each tool page loads only
  copied files and fetches nothing, the landing page links each tool, the
  home page links the tools.
- `node tools/site_test/test_site.mjs` 203/0, `test_make_app.mjs` 39/0,
  `test_release_json.mjs` 50/0, `test_services.mjs` 112/0,
  `test_contact_form.mjs` 20/0, `python3 tools/test_workflows.py` 25/0 — all
  pass with the pages.yml and site/index.html changes.

### Pre-existing failure, not touched by this job

`node tools/site_test/test_ideas.mjs` reports **2 failures** on this branch
— and the **same 2** on `cloud/b4-rc-next` before any of my changes
(`#stocks-transmit-protections-all-of-them-release-blocker` and
`#call-alert-somebody-is-calling-you-in-every-digital-voice-mode` "has its
line in CLAUDE.md"). They are about CLAUDE.md ↔ IDEAS.md heading sync, which
this job does not change (I added body text only, no new heading). Left for
whoever owns that sync.

## Not done / limits

- **No Yaesu ADMS import**, and ADMS export is the FTM-6000 layout only
  (analog FM/AM). Other ADMS versions and the C4FM fields are not written.
  There is no FTM-6000 importer, so the ADMS output is checked against a
  golden of the documented shape only — **not** round-tripped and **not**
  verified against ADMS or a radio. Yaesu's full export pads to 999 lines;
  this writes only the channels that fit.
- The Icom memory CSV export round-trips through **our own** importer, not a
  real CS-705 or IC-705.
- The code plug's own card format and the radio's code-plug pages (issue
  #126) are still future work; this job only touched export and the site.

## What must be seen on a radio / with the real software

- Load a `MEMORY.csv` the builder wrote into Icom's CS-705 (or import it on
  a real IC-705) and check the channels, tones and D-STAR calls read back.
- Load an `ADMS.csv` the builder wrote into Yaesu ADMS for an FTM-6000 and
  check it imports (the offset-unit, 999-line and default-field choices are
  unverified). If ADMS rejects a partial file, the padding-to-999 choice in
  `adms.rs` is the thing to revisit.
- None of the site pages were opened in a browser by this session; the
  copies are byte-identical to the `web/` tools, which the radio already
  serves, but the site chrome of `site/tools/index.html` was not rendered.

## What the merge needs

- No ARM build, no settings bytes, no `firmware/` change. Nothing keys the
  radio.
- `site/tools/` is new under `site/`, so the pages.yml "No Icom file on the
  site" scan runs on it (JS/HTML/CSS only, nothing Icom). The site deploys
  only at release; this branch publishes nothing.
- Keep `web/` as the source of the tools: any later change to a tool must be
  copied into `site/tools/` (or the copy re-made), and `test_tools.mjs`
  fails until they match.

## Files

- `crates/codeplug/src/icommem.rs` (`write`, `MEM_HEADS`, `mem_channel`,
  `mem_mode`, `dcs_digits`), `crates/codeplug/src/adms.rs` (new),
  `crates/codeplug/src/lib.rs` (`pub mod adms;`),
  `crates/codeplug/src/icom.rs` (`zone_of` now `pub(crate)`),
  `crates/codeplug/src/export.rs` (two new `Fmt` variants + notes).
- `crates/codeplug/tests/codeplug.rs` (two new tests + the report-test
  extension), goldens `own.icommem.csv`, `own.adms.csv`, updated
  `own.export_report.txt`.
- `web/codeplug.js` (`icomMemWrite`, `admsWrite`, report, save panel, api),
  `web/test/codeplug.test.js` (two new tests).
- `site/tools/` (index + 15 copied files), `site/index.html` (footer link),
  `tools/site_test/test_tools.mjs` (new), `.github/workflows/pages.yml`.
- `docs/CODEPLUG.md`, `docs/PROVENANCE.md`, `docs/MANUAL.md`,
  `docs/IDEAS.md`.
