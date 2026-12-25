#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Tests for tools/manual_render.py (standard library only).

The point of the tool is that the generated manual page never drifts from
docs/MANUAL.md. These tests:

- check the committed output (build/site/manual/index.html) is up to date
  with the current docs/MANUAL.md and the bundled chrome template, so an
  edit to MANUAL.md without re-running the tool fails here;
- prove the generator really reflects MANUAL.md, by rendering a modified
  copy of MANUAL.md and showing the output changes (so staleness is
  detectable, not a no-op check);
- check every ATX heading in MANUAL.md reaches the page with its anchor id,
  that images, tables, code and lists are rendered, that the page keeps the
  site's CSP and has no inline script or event handler, and that its tag
  nesting is well formed.

Run: python3 tools/test_manual_render.py
"""

import os
import re
import unittest
from html.parser import HTMLParser

import manual_render as mr

def rd(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


TOP = mr.TOP
OUT = mr.OUT
MD = rd(mr.SRC)

VOID = {"area", "base", "br", "col", "embed", "hr", "img", "input", "link",
        "meta", "param", "source", "track", "wbr"}


def md_headings(md):
    """ATX headings outside fenced code blocks (a '#' line inside a ```
    sample is code, not a heading)."""
    out = []
    in_fence = False
    for line in md.split("\n"):
        if re.match(r"^\s*```", line):
            in_fence = not in_fence
            continue
        if not in_fence:
            m = re.match(r"^#{1,6} +(.*?)\s*$", line)
            if m:
                out.append(m.group(1))
    return out


def md_fence_count(md):
    return len(re.findall(r"(?m)^\s*```", md)) // 2


def nesting_errors(src):
    """Return a list of (unexpected_end_tag, stack) and leftover open tags."""
    errs = []

    class P(HTMLParser):
        def __init__(self):
            super().__init__()
            self.stack = []

        def handle_starttag(self, tag, attrs):
            if tag not in VOID:
                self.stack.append(tag)

        def handle_startendtag(self, tag, attrs):
            pass

        def handle_endtag(self, tag):
            if tag in VOID:
                return
            if not self.stack or self.stack[-1] != tag:
                errs.append((tag, list(self.stack)))
            else:
                self.stack.pop()

    p = P()
    p.feed(src)
    return errs, p.stack


class ManualRender(unittest.TestCase):
    def test_slug(self):
        self.assertEqual(mr.slug("1. About ShackBox"), "1-about-shackbox")
        self.assertEqual(mr.slug("New in this release"), "new-in-this-release")
        # a '>' with spaces around it leaves the GitHub double hyphen
        self.assertEqual(
            mr.slug("Max transmit power: SET > Function > Max TX Power"),
            "max-transmit-power-set--function--max-tx-power")
        # inline markup is stripped before slugging
        self.assertEqual(mr.slug("**Bold** and `code`"), "bold-and-code")

    def test_inline(self):
        self.assertEqual(mr.inline("plain text"), "plain text")
        self.assertEqual(mr.inline("**bold**"), "<strong>bold</strong>")
        self.assertEqual(mr.inline("*em*"), "<em>em</em>")
        self.assertEqual(mr.inline("`tx_guard`"), "<code>tx_guard</code>")
        # the underscores inside a code span are literal, not emphasis
        self.assertEqual(mr.inline("`A*.BIN`"), "<code>A*.BIN</code>")
        self.assertEqual(mr.inline("[a](#b)"), '<a href="#b">a</a>')
        # text angle brackets escape; quotes and apostrophes stay literal
        self.assertEqual(mr.inline("SET > Function, Icom's"),
                         "SET &gt; Function, Icom's")
        # a lone * outside a span is literal
        self.assertEqual(mr.inline("3 * 4"), "3 * 4")

    def test_up_to_date(self):
        """The committed output equals a fresh render: if MANUAL.md changed
        and the tool was not re-run, this fails (the staleness guard)."""
        self.assertTrue(os.path.exists(OUT),
                        "%s missing: run tools/manual_render.py" % OUT)
        cur = rd(OUT)
        self.assertEqual(cur, mr.render_page(),
                         "build/site/manual/index.html is stale; "
                         "re-run tools/manual_render.py")
        # the CLI --check agrees
        self.assertEqual(mr.main(["--check"]), 0)

    def test_staleness_is_detected(self):
        """Prove the render tracks MANUAL.md: a changed source yields changed
        output that no longer matches the committed page, and the new content
        (heading + its slug) appears. Guards against a trivial always-pass."""
        page_now = mr.render_page()
        marker = "ZZ Unique Regen Probe"
        patched = MD + "\n\n## " + marker + "\n\nBody of the probe.\n"
        orig = mr.SRC
        tmp = os.path.join(TOP, "build", "_probe_MANUAL.md")
        os.makedirs(os.path.dirname(tmp), exist_ok=True)
        with open(tmp, "w", encoding="utf-8") as f:
            f.write(patched)
        try:
            mr.SRC = tmp
            page_changed = mr.render_page()
        finally:
            mr.SRC = orig
            os.remove(tmp)
        self.assertNotEqual(page_now, page_changed)
        self.assertIn('id="zz-unique-regen-probe"', page_changed)
        self.assertNotIn(marker, rd(OUT))

    def test_every_heading_present(self):
        page = rd(OUT)
        headings = md_headings(MD)
        self.assertGreater(len(headings), 100)
        got = set(re.findall(r'<h[1-6] id="([^"]+)"', page))
        for h in headings:
            self.assertIn(mr.slug(h), got,
                          "heading missing from page: %r -> %s" % (h, mr.slug(h)))

    def test_blocks_rendered(self):
        page = rd(OUT)
        # every markdown table reaches a tablewrap
        n_tables = len(re.findall(r"^\s*\|?\s*:?-{1,}:?\s*(?:\|\s*:?-{1,}:?\s*)+\|?\s*$",
                                  MD, re.M))
        self.assertEqual(page.count('<div class="tablewrap">'), n_tables)
        self.assertGreater(n_tables, 10)
        # every fenced block (including one inside a list item) reaches a
        # <pre><code>
        self.assertEqual(page.count("<pre><code>"), md_fence_count(MD))
        self.assertGreaterEqual(md_fence_count(MD), 9)
        # every manual image is rewritten to img/ with lazy loading
        n_img = len(re.findall(r"!\[[^\]]*\]\(\.\./site/manual/img/", MD))
        self.assertEqual(page.count('<img src="img/'), n_img)
        self.assertGreater(n_img, 10)
        self.assertNotIn("../site/manual/img/", page)
        self.assertIn("<blockquote><p>", page)
        self.assertIn("<ol>", page)
        self.assertIn("<ul>", page)
        # a nested list really nested inside a list item
        self.assertIn("</strong><ul><li>", page)

    def test_no_leftover_markdown(self):
        page = rd(OUT)
        body = page.split(mr.WRAP_OPEN, 1)[1].split(mr.WRAP_CLOSE, 1)[0]
        # no raw link syntax survived the render (every [..](..) became an
        # anchor or image)
        self.assertNotIn("](", body)
        # no heading or list marker leaked as the start of a paragraph
        self.assertFalse(re.search(r"<p>#{1,6} ", body))
        self.assertFalse(re.search(r"<p>- ", body))
        # the number of rendered headings equals the ATX headings in source
        self.assertEqual(len(re.findall(r"<h[1-6] id=", body)),
                         len(md_headings(MD)))

    def test_security_and_chrome(self):
        page = rd(OUT)
        self.assertFalse(re.search(r"<script(?![^>]*\ssrc=)[^>]*>", page, re.I),
                         "no inline script")
        self.assertFalse(re.search(r"\son[a-z]+\s*=",
                                   re.sub(r"<!--[\s\S]*?-->", "", page), re.I),
                         "no inline event handler")
        self.assertIn('Content-Security-Policy" content="default-src \'self\'; '
                      "script-src 'self';", page)
        self.assertTrue(page.startswith("<!DOCTYPE html>"))
        self.assertIn("</html>", page)
        self.assertIn('<section class="manual"', page)

    def test_well_formed(self):
        page = rd(OUT)
        errs, left = nesting_errors(page)
        self.assertEqual(errs, [], "tag nesting mismatches: %r" % errs[:5])
        self.assertEqual(left, [], "unclosed tags: %r" % left)

    def test_version_note(self):
        page = rd(OUT)
        ver = mr.manual_version(MD)
        self.assertTrue(re.match(r"v\d+\.\d+\.\d+", ver), ver)
        self.assertIn("It describes ShackBox %s.</p>" % ver, page)


if __name__ == "__main__":
    unittest.main(verbosity=2)
