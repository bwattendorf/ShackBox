# cloud/codeplug-browser

A headless-Chromium (Playwright) test of the code plug builder web page
(`web/codeplug.html` + `web/codeplug.js`), branched from `codeplug`.

## Built

- `web/test/codeplug_browser.js`: loads `web/codeplug.html` in headless
  Chromium, served over a local HTTP server under a strict
  `Content-Security-Policy` header
  (`default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline';
  img-src 'none'; connect-src 'none'; object-src 'none'; frame-src 'none';
  base-uri 'none'; form-action 'none'`). The test then:
  - drops every vendor and ShackBox fixture in
    `crates/codeplug/tests/data` (AnyTone, OpenGD77, Icom, CHIRP and the
    `own/` ShackBox CSVs), one file at a time, plus a `junk.csv`, so the
    page's dropped order is deterministic and matches a node build;
  - checks the build button enables and `junk.csv` is shown as "not
    recognised: left out";
  - builds the code plug (region USA) and checks the on-screen counts
    (channels, destinations, RX groups, zones, stations, merged, refused,
    receive-only, unknown) match `web/codeplug.js`'s `build()`/`compile()`
    run in node on the same files in the same order;
  - checks all six save links are present (`CODEPLUG.BIN` and the five
    CSVs), each a `blob:` download built in the browser;
  - **downloads** `CODEPLUG.BIN` from the page and checks it is
    byte-for-byte the bin node builds from the same files;
  - checks the page carries its own offline CSP meta
    (`connect-src 'none'`);
  - checks there are **no CSP violations**, **no page errors**, and that
    the only network requests were `codeplug.html` and `codeplug.js`
    (nothing is fetched at run time);
  - saves desktop- (1000 px) and phone-width (390 px) screenshots.

  It follows the existing `web/test/mapmake_browser.js` pattern and is a
  standalone optional check (`node web/test/codeplug_browser.js [out-dir]`),
  like the other browser tests; it does not change the existing node
  `web/test/codeplug.test.js`.

## Fixed (what the test found)

- `web/codeplug.html` had no Content-Security-Policy of its own, although
  the page's whole premise is "your files are never uploaded" and the
  sibling offline page `web/theme-editor.html` already carries one. Added
  the same offline CSP meta
  (`connect-src 'none'; form-action 'none'; frame-src 'none';
  object-src 'none'`), so the "nothing is fetched, nothing is sent"
  guarantee holds even on a host that sends no CSP header. No code change
  was needed: under the strict policy the page builds and downloads
  `CODEPLUG.BIN` with no violation and no network request.

## Tested

- `node web/test/codeplug_browser.js`: PASS. Built 28 channels, 14
  destinations, 2 RX groups, 6 zones, 5 stations (12 merged, 31 refused, 5
  receive-only, 1 unrecognised); downloaded `CODEPLUG.BIN` (10240 bytes)
  byte-identical to the node build; two network requests only
  (`/codeplug.html`, `/codeplug.js`); no CSP violations; no page errors.
- `node web/test/codeplug.test.js`: still 10 passed (the added CSP meta
  does not break the page's static "no inline/remote script, nothing
  fetched" checks).

## Not done

- No new vendor fixtures or import formats (out of scope for this branch).
- The test is a standalone optional check, not wired into a CI job (same
  as `mapmake_browser.js`); it needs Playwright and headless Chromium.
