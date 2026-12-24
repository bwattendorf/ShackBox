# cloud/morsebook-browser

A headless-Chromium (Playwright) test of the Morse book maker web page
(`web/morsebook.html` + `web/morsebook.js`), branched from `master`.

## Built

- `web/test/morsebook_browser.js`: loads `web/morsebook.html` in headless
  Chromium, served over a local HTTP server under a strict
  `Content-Security-Policy` header with `connect-src 'none'` (plus
  `object-src`, `frame-src`, `form-action` and `base-uri` `'none'`), then:
  - drops a made-up plain-text book (original text written in the test,
    nothing copyrighted) on the page;
  - waits for the conversion result to show, and checks there is no error,
    the suggested file name equals `morsebook.fileName()` in node, the
    summary names chapters and words, and the chapters table has rows;
  - **downloads** the Morse text file and checks it is character-for-
    character the text `web/morsebook.js`'s `convert()` builds in node from
    the same bytes and the page's default options;
  - checks the page carries its own offline CSP meta
    (`connect-src 'none'`);
  - checks there are **no CSP violations**, **no page errors**, and that
    the only network requests were `morsebook.html` and `morsebook.js`
    (nothing is fetched at run time);
  - saves desktop- and phone-width screenshots.

  The page keeps its page logic in an inline `<script>` (the pure library
  is `morsebook.js`), so the served policy does not restrict `script-src`
  (that would block the inline script); the guarantee under test is
  `connect-src 'none'` — nothing is fetched. It follows the existing
  `web/test/mapmake_browser.js` / `codeplug_browser.js` pattern and is a
  standalone optional check (`node web/test/morsebook_browser.js
  [out-dir]`); it does not change the existing node
  `web/test/morsebook.test.js`.

## Fixed (what the test found)

- `web/morsebook.html` had no Content-Security-Policy of its own, although
  its own comment says "No library and no outside request" and the sibling
  offline pages `web/theme-editor.html` and `web/codeplug.html` carry one.
  Added the same offline CSP meta
  (`connect-src 'none'; form-action 'none'; frame-src 'none';
  object-src 'none'`), which does not restrict `script-src` and so does not
  touch the page's inline script, so the "nothing is fetched, nothing is
  sent" guarantee holds even on a host that sends no CSP header. No code
  change was needed: under the strict policy the page converts and
  downloads the Morse text with no violation and no network request.

## Tested

- `node web/test/morsebook_browser.js`: PASS. Converted a 2-chapter,
  89-word made-up book; suggested name LANTERN.TXT; downloaded Morse text
  (475 chars) character-identical to the node build; two network requests
  only (`/morsebook.html`, `/morsebook.js`); no CSP violations; no page
  errors.
- `node web/test/morsebook.test.js`: still passes (49872 checks); the added
  CSP meta does not affect the page's pure-logic tests.

## Not done

- Only a plain-text input is exercised in the browser (the node test
  already covers EPUB, PDF and HTML parsing in depth); the browser test's
  job is the drop -> convert -> download -> strict-CSP -> nothing-fetched
  path.
- The test is a standalone optional check, not wired into a CI job (same as
  `mapmake_browser.js`); it needs Playwright and headless Chromium.
