# cloud/mapmake-csp

Strict-CSP hardening and a run-time check for the street map maker web page
(`web/mapmake.html` + `web/mapmake.js` + `web/osmpbf.js` + `web/o7map.js`),
branched from `master`.

## Built / changed

- Extended the existing `web/test/mapmake_browser.js`: it now serves the
  page under a strict `Content-Security-Policy` with `connect-src 'none'`
  (plus `object-src`, `frame-src`, `form-action`, `base-uri` `'none'`),
  checks the page carries its own offline CSP meta, collects
  `securitypolicyviolation` events and every network request, and fails if
  there is any CSP violation or any network request other than the page and
  its three local scripts. Its existing checks are unchanged: it bakes a
  made-up few-MB `.osm.pbf` in the browser and confirms the result is
  byte-identical to `mapmake.js` run in node, and saves screenshots.

## Fixed (what the check found)

- `web/mapmake.html` had no Content-Security-Policy of its own, although the
  page is a purely offline converter (the extract is read with FileReader
  and the map file leaves as a download, nothing uploaded) and the sibling
  offline pages `web/theme-editor.html`, `web/codeplug.html` and
  `web/morsebook.html` carry one. Added the same offline CSP meta
  (`connect-src 'none'; form-action 'none'; frame-src 'none';
  object-src 'none'`). It does not restrict `script-src`, so the page's
  inline script and its three local scripts are unaffected. No code change
  was needed: under the strict policy the page bakes the map and downloads
  it with no violation and no network request.

## Tested

- `node web/test/mapmake_browser.js`: PASS. Baked a 4.6 MB made-up extract
  (1,297,206 nodes, 400,441 ways) to a 287.4 kB map file byte-identical to
  the node build; four network requests only (`/mapmake.html`,
  `/osmpbf.js`, `/mapmake.js`, `/o7map.js`); no CSP violations; no page
  errors.
- `node web/test/mapmake.test.js`: still 12 tests passed; the added CSP
  meta does not affect the page's pure-logic tests.

## Not done

- The test is a standalone optional check, not wired into a CI job (same as
  before); it needs Playwright and headless Chromium.
- The other web pages that legitimately talk to the radio over Wi-Fi
  (`aprsmap.html`, `hamclock.html`, `webmic.html`, `fieldday.html`) are not
  given `connect-src 'none'`: they must fetch, so that meta does not apply
  to them.
