# cloud/manual-refresh: regenerate the manual page from MANUAL.md

Built by a cloud session on 2026-12-24 with no radio. Only `tools/`,
`docs/` and a `build/` dir were touched (no `crates/`, no `firmware/`, no
`site/`, no `CLAUDE.md`). Nothing here keys or talks to a radio.

## Why

The live manual page `site/manual/index.html` was a rendering of an older
`docs/MANUAL.md` and had drifted from it: `docs/MANUAL.md` already has the
Setup Wizard section, the power-save/sleep page, the CW skimmer / WEFAX /
JT9 card-apps notes and more that were **not** in the committed
`site/manual/index.html`. There was no tool to regenerate the page, so the
site copy could only fall further behind. This adds a generator and a
staleness test so the page tracks the source.

## What was built

- `tools/manual_render.py`: a dependency-free (standard-library only)
  Markdown-to-HTML converter for exactly the constructs `docs/MANUAL.md`
  uses, wrapped in the site chrome:
  - ATX headings `#`..`######` with **GitHub-style anchor ids** (lowercase,
    inline markup stripped, punctuation dropped, spaces → hyphens, so
    `SET > Function` keeps its double hyphen);
  - horizontal rules, fenced code (`<pre><code>`, HTML-escaped, including a
    fence nested inside a list item), blockquotes (`<blockquote><p>…`),
    pipe tables (wrapped in `<div class="tablewrap">`), block-level images
    (rewritten from `../site/manual/img/…` to `img/…`, 480×272, lazy),
    ordered/unordered lists with nested lists and nested paragraph/code
    blocks inside a list item (first paragraph of an item is inline, later
    blocks keep their tags — the convention the old page used);
  - the inline run: code spans (protect their contents, so `A*.BIN` and
    `tx_guard` are literal), links, inline images, `**strong**` and
    `*emphasis*`; text escapes only `& < >` (quotes/apostrophes stay
    literal, as the page does); attribute values are fully escaped.
  - The page chrome (the CSP `<head>`, nav and footer) comes from the
    bundled template `tools/manual_tpl/{head,tail}.html` by default, or
    from an existing page with `--wrapper site/manual/index.html` so the
    laptop can keep the chrome in step with the live site when it moves the
    output in. The "made from docs/MANUAL.md … describes ShackBox vX" note
    takes the version from `docs/MANUAL.md`.
  - CLI: write the output (default), `--stdout`, `--check` (exit 1 if the
    committed output is stale), `--out`, `--wrapper`. It emits no inline
    script or event handler and keeps the page's CSP, so the result still
    passes `tools/site_test/test_release_json.mjs`.

- `build/site/manual/index.html`: the freshly generated page, **for the
  laptop to move into `site/manual/index.html`** (this session never writes
  `site/`). It now includes the Setup Wizard and the other sections the old
  committed page was missing.

- `tools/manual_tpl/head.html`, `tools/manual_tpl/tail.html`: the bundled
  chrome, lifted once from the current site page.

## Tested (host only, no radio)

- `python3 tools/test_manual_render.py` — 10 tests, 0 failed
  (standard-library `unittest`):
  - **up-to-date guard**: the committed `build/site/manual/index.html`
    equals a fresh render, and `manual_render.py --check` agrees. If
    `docs/MANUAL.md` changes without re-running the tool, this fails. This
    is the "generated output is up to date with MANUAL.md" check the task
    asked for.
  - **staleness is really detected** (failing-first style): rendering a
    patched copy of `docs/MANUAL.md` (with an extra heading) changes the
    output, adds the new heading with its slug, and that heading is absent
    from the committed page — so the up-to-date check cannot pass trivially.
  - every ATX heading in the source (outside code fences) reaches the page
    with its anchor id (152 headings); the rendered heading count equals
    the source heading count.
  - every markdown table reaches a `tablewrap`, every fenced block a
    `<pre><code>`, every manual image is rewritten to `img/…` with
    `loading="lazy"`, a nested list is really nested in a list item, no
    `](` link syntax or paragraph-leading `#`/`-` marker survives.
  - the page keeps the CSP, has no inline script or event handler
    (the `test_release_json.mjs` manual-page assertions), starts with
    `<!DOCTYPE html>`, and its tag nesting is well formed (an
    `html.parser` stack check leaves no unbalanced or leftover tags).
  - unit checks for `slug`, `inline` (bold/em/code/link, escaping, literal
    `*` and underscores), and the version note.
- A headless-Chromium render of the generated page (served with the site
  assets) loaded with no page errors and the styling intact.

## Not done / for the laptop

- The laptop moves `build/site/manual/index.html` into
  `site/manual/index.html` (optionally re-running with
  `--wrapper site/manual/index.html` first if the live chrome has changed),
  then the existing `tools/site_test/*.mjs` suite covers it as before.
- The converter targets the constructs `docs/MANUAL.md` uses today; it is
  not a full CommonMark implementation (no reference links, HTML blocks,
  setext headings or `_underscore_` emphasis — none of which the manual
  uses). If MANUAL.md starts using a new construct, extend
  `tools/manual_render.py` and its test together.
