# cloud/log-viewer — offline ADIF log viewer

Branch `cloud/log-viewer`, from `b3-int`. web/ and docs only; no firmware,
site or CLAUDE.md changes.

A browser page that opens the ShackBox log (an ADIF `.adi` file from the
card's `\SHACKBOX\LOGS`) and lets the operator look through it without a
laptop program: search, sort, filter by band, mode and date, see duplicates
and totals, and export a selection. Everything is offline: the file is read
in the browser and never changed, and nothing is uploaded or fetched. The
same idea and strict-CSP, headless-Chromium test shape as the code-plug
builder (`web/codeplug.html`).

## Built

- `web/logview.html`: the page. Strict offline CSP in a `<meta>`
  (`connect-src 'none'`, plus `form-action`, `frame-src`, `object-src`,
  `base-uri` none); its one script is a local file (`logview.js`); no
  inline script or event handlers. A file picker / drop zone opens the log;
  a sortable table shows the contacts; controls above it search and filter;
  "Export shown" downloads the listed contacts as a new ADIF file (a
  `blob:` URL built in the browser), leaving the original untouched.
- `web/logview.js`: the pure logic, shared by the page and the node test.
  - `parseAdif(text)` reads ADIF 3 the way the firmware does
    (`crates/logbook/src/adif.rs`): `<NAME:length[:type]>value` with the
    length counting bytes, `<EOR>` ends a record, an optional `<EOH>` ends
    the header, names are case-insensitive; a value may hold `<`/`>`; a
    record cut short (no `<EOR>`, or a value running off the end) is dropped
    and `truncated` is set, matching `Reader::next_record`.
  - `bandOf` uses the record's `BAND`, else derives it from `FREQ` with the
    same band table and `parse_mhz` rules as `crates/logbook/src/band.rs`
    (ADIF 3.1.8 Band Enumeration; see `docs/PROVENANCE.md`). `modeOf` shows
    `MODE` with `SUBMODE` when it adds information (e.g. `MFSK/FT4`,
    `DIGITALVOICE/DMR`).
  - `filterRecords` (free-text over every field, band, mode, inclusive
    `QSO_DATE` range), `sortRecords` (date/time, call, band, mode, freq,
    name, grid; stable), the duplicate rule `dupeKey`/`dupeFlags`
    (call + band + mode + UTC day, the log's own dupe rule), `totals`
    (count, unique calls, per-band and per-mode tallies, duplicate count),
    and `toAdif` (re-serialise a selection, byte lengths recomputed so it
    round-trips).

## Tested

- `node web/test/logview.test.js` — 16 checks against a made-up
  ShackBox-style fixture (`web/test/logview_sample.adi`): header and all
  records, band-from-frequency, derived mode, distinct bands/modes,
  band/mode/search/date filters (and combinations), sorting (including
  stability and an unknown key), the duplicate rule, totals, export
  round-trip (and that an exported selection re-parses to just that
  selection), `<`/`>` inside a value, a cut-short record dropped and
  flagged, empty input, a header-less file, and the page's script rules
  (no inline/remote script, nothing fetched).
- `node web/test/logview_browser.js [out-dir]` — headless Chromium
  (Playwright): the page is served under a strict CSP header; the fixture
  is opened through the picker; the table, totals, duplicate shading,
  band filter, search, duplicates-only and a header-click sort are
  exercised; "Export shown" downloads a blob that re-parses to the shown
  rows; and the run asserts no CSP violation, no page error, and that the
  only network requests are the page and its one local script. Writes
  desktop- and phone-width screenshots to `out-dir`.

All the above pass. The fixture is invented (calls K1ABC/W2DEF/… with
made-up grids); no personal data.

## Not done / notes

- The parser is cross-checked against the firmware reader only by the
  documented ADIF semantics in `crates/logbook/src/adif.rs`, not by a
  byte-for-byte Rust golden (there is no existing log golden, and this
  branch does not add to `crates/`). The node test encodes the exact
  expected parse.
- The viewer reads the common fields the ShackBox log writes
  (CALL, QSO_DATE, TIME_ON, BAND, FREQ, MODE/SUBMODE, RST, GRIDSQUARE,
  NAME, and keeps every other field for export). It does not interpret
  POTA/SIG fields beyond carrying them through.
- Not wired into any menu or the site; it is a standalone web page the
  laptop can move to `site/` later, like the other `web/` pages.
