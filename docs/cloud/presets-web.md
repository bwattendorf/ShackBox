# cloud/presets-web — offline PRESETS.TXT editor

Branch `cloud/presets-web`, from `b3-int`. web/ and docs only; no firmware,
site or CLAUDE.md changes.

A browser page that builds or fixes the one-tap activity presets file
(`\SHACKBOX\CONFIG\PRESETS.TXT`): type or drop the file, see the valid
presets in a table and the refused lines with their reasons, and download
the canonical rewrite. Everything is offline, the file is only changed on
download, and the strict-CSP / headless-Chromium test shape matches the
code-plug and log-viewer pages. This is the "web page editor for the same
file" step of the one-tap-presets idea.

A preset only tunes and opens a page: the editor has no transmit, PTT or
power field, and `tx=`, `ptt=`, `power=` are refused as unknown settings,
the same as the crate.

## Built

- `web/presets.html`: the page. Strict offline CSP in a `<meta>`
  (`connect-src 'none'`, plus `form-action`/`frame-src`/`object-src`/
  `base-uri` none); one local script (`presets.js`); no inline script or
  handlers. A drop zone / picker or the textarea feeds a live check:
  valid presets show in a table (name, frequency, mode, filter, page,
  settings), refused lines list their number and reason, "Download
  PRESETS.TXT" saves the canonical rewrite (a `blob:` URL), "Reformat"
  rewrites the textarea canonically, and "Load a sample" drops in an
  example.
- `web/presets.js`: the pure logic, shared by the page and the node test.
  `parseLine`, `loadFile`, `writePreset`, `writeFile`, `check`
  (band limits) follow `docs/PRESETS.md` and `crates/presets/src/lib.rs`
  exactly: the field layout and ranges (frequency Hz or MHz, modes/pages
  with their aliases, filter 1..3/FIL1..3, ft8off/wpm/pitch/path/duplex/
  tone/dcs), the refusal reasons (`REASON` keyed by the crate's
  `LineError`), case-insensitive duplicate names, the 32-preset limit, and
  the canonical writer (whole-hertz frequency, upper-case mode/page,
  settings in table order, signed `duplex`, one-decimal `tone`, three-digit
  `dcs`) so a valid preset round-trips.

## Tested

- `node web/test/presets.test.js` — 15 checks: a full valid line; frequency
  in Hz and MHz and the edges; mode/page any-case and the `CWR` alias;
  filter forms; name rules; every setting's range and the exact refusal
  reason (including that `tx=`/`power=` are unknown settings); APRS path /
  duplex / tone / dcs; too-long and missing-fields; blank/comment lines;
  trailing CR; canonical write round-trip; `loadFile` dedupe, the
  32-preset limit and problem reporting; `writeFile` round-trip; the
  band-limit check (`Preset::check`); and the page's script rules.
- `node web/test/presets_browser.js [out-dir]` — headless Chromium: the
  page served under a strict CSP header; a mixed PRESETS.TXT (valid lines,
  a duplicate name, an unknown-setting line) loaded through the picker; the
  preset table and refused-line list compared to the node load; the
  downloaded canonical file re-parses clean to the same valid presets; the
  "Reformat" button gives the canonical file; and no CSP violation, no page
  error, only the page and its one script fetched. Desktop/phone
  screenshots to `out-dir`.

All pass. Sample data is invented; no personal data.

## Not done / notes

- Matched to the firmware validation by the documented rules and the crate
  source (`crates/presets/src/lib.rs`), not by a Rust golden (this branch
  does not add to `crates/`). The node test encodes the exact reasons and
  canonical forms.
- The page validates format only; it does not apply a built-in band table
  (the band-limit check is region/radio dependent, so the firmware passes
  the limits). `check()` is exposed and tested but the page does not call
  it with a hard-coded region.
- Not wired into the site; a standalone `web/` page the laptop can move to
  `site/` later, like the other pages.
