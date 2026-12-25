#!/usr/bin/env python3
"""Regenerate the operator's manual HTML page from docs/MANUAL.md.

The site's manual page (site/manual/index.html) is a rendering of
docs/MANUAL.md wrapped in the site chrome (nav, footer, the CSP head).
This tool re-renders the body from MANUAL.md so the page never drifts
from the source, and writes the whole page (chrome + body) to an output
file for the laptop to move into site/manual/index.html.

It is a small, dependency-free Markdown converter that handles exactly
the constructs MANUAL.md uses: ATX headings (with GitHub-style anchor
ids), horizontal rules, fenced code, blockquotes, pipe tables,
block-level images, ordered/unordered lists (with nested lists and
nested paragraph/code blocks in a list item), paragraphs, and the inline
run: code spans, links, images, **strong** and *emphasis*. It emits no
inline scripts or event handlers and keeps the page's CSP, so the result
still passes tools/site_test/test_release_json.mjs.

Usage:
  python3 tools/manual_render.py                 # write the default output
  python3 tools/manual_render.py --check         # exit 1 if the output is stale
  python3 tools/manual_render.py --stdout        # print the page, write nothing
  python3 tools/manual_render.py --wrapper site/manual/index.html
        # take the chrome (head/footer) from an existing page instead of the
        # bundled tools/manual_tpl, so the laptop can keep the chrome in step
        # with the live site when it moves the output into site/.
"""

import argparse
import html
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.dirname(HERE)
SRC = os.path.join(TOP, "docs", "MANUAL.md")
TPL_HEAD = os.path.join(HERE, "manual_tpl", "head.html")
TPL_TAIL = os.path.join(HERE, "manual_tpl", "tail.html")
OUT = os.path.join(TOP, "build", "site", "manual", "index.html")

WRAP_OPEN = '  <div class="wrap">\n'
WRAP_CLOSE = "  </div>\n</section>"

# Image paths in MANUAL.md are written relative to docs/ (../site/manual/img/..);
# on the manual page they are served from img/.. . All manual screenshots are
# the radio's 480x272 screen.
IMG_SRC_PREFIX = "../site/manual/img/"
IMG_W, IMG_H = 480, 272


# ---------------------------------------------------------------- slugs
def slug(text):
    """GitHub-style heading anchor: strip inline markup, lowercase, drop
    punctuation other than spaces and hyphens, then spaces -> hyphens."""
    # remove inline markup so the slug is from the visible text
    text = re.sub(r"`([^`]*)`", r"\1", text)
    text = re.sub(r"\*\*([^*]+)\*\*", r"\1", text)
    text = re.sub(r"\*([^*]+)\*", r"\1", text)
    text = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", text)
    s = text.strip().lower()
    s = s.replace("'", "").replace("\u2019", "")
    s = re.sub(r"[^\w\- ]", "", s)   # keep word chars, hyphen, space
    s = s.replace(" ", "-")
    return s


# ---------------------------------------------------------------- inline
_CODE = re.compile(r"`([^`]+)`")
_IMG = re.compile(r"!\[([^\]]*)\]\(([^)]+)\)")
_LINK = re.compile(r"\[([^\]]*)\]\(([^)]+)\)")
_STRONG = re.compile(r"\*\*(.+?)\*\*")
_EM = re.compile(r"(?<!\*)\*(?!\s)([^*]+?)\*(?!\*)")


def _img_src(src):
    if src.startswith(IMG_SRC_PREFIX):
        return "img/" + src[len(IMG_SRC_PREFIX):]
    return src


def esc(text):
    """Escape text content: only & < > (quotes stay literal, as the manual
    page does). Attribute values use html.escape(..., quote=True)."""
    return html.escape(text, quote=False)


def inline(text):
    """Render an already soft-joined run of inline Markdown to HTML.

    Scans left to right; the first construct that matches at the current
    position wins, so code spans protect their contents from every other
    rule. Plain text between constructs is HTML-escaped."""
    out = []
    i = 0
    n = len(text)
    while i < n:
        ch = text[i]
        if ch == "`":
            m = _CODE.match(text, i)
            if m:
                out.append("<code>" + esc(m.group(1)) + "</code>")
                i = m.end()
                continue
        if ch == "!":
            m = _IMG.match(text, i)
            if m:
                out.append(
                    '<img src="%s" alt="%s" width="%d" height="%d" loading="lazy">'
                    % (html.escape(_img_src(m.group(2)), quote=True),
                       html.escape(m.group(1), quote=True), IMG_W, IMG_H))
                i = m.end()
                continue
        if ch == "[":
            m = _LINK.match(text, i)
            if m:
                out.append('<a href="%s">%s</a>'
                           % (html.escape(m.group(2), quote=True),
                              inline(m.group(1))))
                i = m.end()
                continue
        if ch == "*":
            m = _STRONG.match(text, i)
            if m:
                out.append("<strong>" + inline(m.group(1)) + "</strong>")
                i = m.end()
                continue
            m = _EM.match(text, i)
            if m:
                out.append("<em>" + inline(m.group(1)) + "</em>")
                i = m.end()
                continue
        out.append(esc(ch))
        i += 1
    return "".join(out)


# ---------------------------------------------------------------- blocks
HEADING = re.compile(r"^(#{1,6}) +(.*?)\s*$")
FENCE = re.compile(r"^```")
LIST_ITEM = re.compile(r"^(\s*)([-*]|\d+\.) +(.*)$")


def is_table_sep(line):
    return bool(re.match(r"^\s*\|?\s*:?-{1,}:?\s*(\|\s*:?-{1,}:?\s*)+\|?\s*$",
                         line)) and "-" in line


def split_row(line):
    s = line.strip()
    if s.startswith("|"):
        s = s[1:]
    if s.endswith("|"):
        s = s[:-1]
    return [c.strip() for c in s.split("|")]


def render_table(lines):
    header = split_row(lines[0])
    body = [split_row(ln) for ln in lines[2:]]
    out = ['<div class="tablewrap"><table><thead><tr>']
    for c in header:
        out.append("<th>" + inline(c) + "</th>")
    out.append("</tr></thead><tbody>")
    for row in body:
        out.append("<tr>")
        for c in row:
            out.append("<td>" + inline(c) + "</td>")
        out.append("</tr>")
    out.append("</tbody></table></div>")
    return "".join(out)


def render_blocks(lines):
    """Render a list of source lines (no trailing newlines) to HTML blocks,
    one block per element of the returned list."""
    blocks = []
    i = 0
    n = len(lines)
    while i < n:
        line = lines[i]
        if line.strip() == "":
            i += 1
            continue

        # fenced code
        if FENCE.match(line):
            i += 1
            code = []
            while i < n and not FENCE.match(lines[i]):
                code.append(lines[i])
                i += 1
            i += 1  # closing fence
            blocks.append("<pre><code>" + esc("\n".join(code)) + "</code></pre>")
            continue

        # heading
        m = HEADING.match(line)
        if m:
            level = len(m.group(1))
            text = m.group(2)
            blocks.append("<h%d id=\"%s\">%s</h%d>"
                          % (level, slug(text), inline(text), level))
            i += 1
            continue

        # horizontal rule
        if line.strip() == "---":
            blocks.append("<hr>")
            i += 1
            continue

        # blockquote
        if line.lstrip().startswith(">"):
            quoted = []
            while i < n and lines[i].lstrip().startswith(">"):
                q = lines[i].lstrip()[1:]
                if q.startswith(" "):
                    q = q[1:]
                quoted.append(q)
                i += 1
            inner = render_blocks(quoted)
            blocks.append("<blockquote>" + "".join(inner) + "</blockquote>")
            continue

        # table: a pipe row followed by a separator row
        if "|" in line and i + 1 < n and is_table_sep(lines[i + 1]):
            tbl = [line, lines[i + 1]]
            i += 2
            while i < n and lines[i].strip().startswith("|"):
                tbl.append(lines[i])
                i += 1
            blocks.append(render_table(tbl))
            continue

        # block-level image on its own line
        if _IMG.fullmatch(line.strip()):
            blocks.append(inline(line.strip()))
            i += 1
            continue

        # list
        if LIST_ITEM.match(line):
            block, i = render_list(lines, i)
            blocks.append(block)
            continue

        # paragraph: gather soft-wrapped lines until a blank line or a line
        # that begins another block
        para = [line.strip()]
        i += 1
        while i < n:
            nxt = lines[i]
            if nxt.strip() == "":
                break
            if (HEADING.match(nxt) or FENCE.match(nxt) or nxt.strip() == "---"
                    or nxt.lstrip().startswith(">") or LIST_ITEM.match(nxt)
                    or ("|" in nxt and i + 1 < n and is_table_sep(lines[i + 1]))
                    or _IMG.fullmatch(nxt.strip())):
                break
            para.append(nxt.strip())
            i += 1
        blocks.append("<p>" + inline(" ".join(para)) + "</p>")
    return blocks


def render_list(lines, start):
    """Parse one list starting at `start`; return (html, next_index)."""
    m = LIST_ITEM.match(lines[start])
    base = len(m.group(1))
    ordered = m.group(2)[0].isdigit()
    tag = "ol" if ordered else "ul"

    items = []        # each item is a list of its (dedented) source lines
    i = start
    n = len(lines)
    while i < n:
        line = lines[i]
        if line.strip() == "":
            # a blank line belongs to the list only if indented content follows
            j = i + 1
            while j < n and lines[j].strip() == "":
                j += 1
            if j < n and not lines[j].startswith(" ") and not LIST_ITEM.match(lines[j]):
                break
            if j < n:
                mj = LIST_ITEM.match(lines[j])
                if mj and len(mj.group(1)) <= base:
                    # next sibling item; keep going (the blank just separates)
                    items[-1].append("")
                    i += 1
                    continue
            items[-1].append("")
            i += 1
            continue

        mi = LIST_ITEM.match(line)
        if mi and len(mi.group(1)) == base:
            marker = mi.group(2)
            width = base + len(marker) + 1
            items.append([mi.group(3)])
            i += 1
            # gather continuation / nested lines (indented past the marker)
            while i < n:
                cont = lines[i]
                if cont.strip() == "":
                    items[-1].append("")
                    i += 1
                    continue
                indent = len(cont) - len(cont.lstrip(" "))
                nxt_item = LIST_ITEM.match(cont)
                if indent < width and (nxt_item and len(nxt_item.group(1)) == base
                                       or indent <= base):
                    break
                items[-1].append(cont[width:] if len(cont) >= width else cont.lstrip(" "))
                i += 1
            continue
        # a non-item line at or below base indent ends the list
        indent = len(line) - len(line.lstrip(" "))
        if indent <= base and not mi:
            break
        # otherwise (shouldn't happen) stop to be safe
        break

    out = ["<" + tag + ">"]
    for item in items:
        # drop trailing blanks
        while item and item[-1] == "":
            item.pop()
        inner = render_blocks(item)
        if not inner:
            out.append("<li></li>")
            continue
        # the first block, if a paragraph, is emitted inline (no <p>); the
        # rest of the blocks keep their tags
        first = inner[0]
        if first.startswith("<p>") and first.endswith("</p>"):
            first = first[3:-4]
        out.append("<li>" + first + "".join(inner[1:]) + "</li>")
    out.append("</" + tag + ">")
    return "".join(out), i


# ---------------------------------------------------------------- page
def manual_version(md):
    m = re.search(r"v\d+\.\d+\.\d+(?:-[0-9A-Za-z.]+)?", md)
    return m.group(0) if m else ""


def render_body(md):
    """The manual body: the injected 'made from MANUAL.md' note, then the
    rendering of MANUAL.md, each top-level block on its own line."""
    version = manual_version(md)
    note = ('<p class="note">This page is made from '
            '<a href="https://github.com/bwattendorf/ShackBox/blob/master/docs/MANUAL.md">'
            "docs/MANUAL.md</a>. It describes ShackBox %s.</p>" % esc(version))
    lines = md.replace("\r\n", "\n").replace("\r", "\n").split("\n")
    blocks = render_blocks(lines)
    return note + "\n" + "\n".join(blocks) + "\n"


def chrome(wrapper):
    """Return (head, tail): the page before the manual body and after it.
    Either from a donor page (--wrapper) or the bundled template."""
    if wrapper:
        with open(wrapper, encoding="utf-8") as f:
            src = f.read()
        a = src.index(WRAP_OPEN) + len(WRAP_OPEN)
        b = src.index(WRAP_CLOSE)
        return src[:a], src[b:]
    with open(TPL_HEAD, encoding="utf-8") as f:
        head = f.read()
    with open(TPL_TAIL, encoding="utf-8") as f:
        tail = f.read()
    return head, tail


def render_page(wrapper=None):
    with open(SRC, encoding="utf-8") as f:
        md = f.read()
    head, tail = chrome(wrapper)
    return head + render_body(md) + tail


def main(argv=None):
    ap = argparse.ArgumentParser(description="Regenerate the manual HTML from docs/MANUAL.md")
    ap.add_argument("--out", default=OUT, help="output path (default build/site/manual/index.html)")
    ap.add_argument("--wrapper", default=None,
                    help="take the page chrome from this file instead of tools/manual_tpl")
    ap.add_argument("--stdout", action="store_true", help="print the page, write nothing")
    ap.add_argument("--check", action="store_true",
                    help="exit 1 if the output file is missing or stale")
    args = ap.parse_args(argv)

    page = render_page(args.wrapper)

    if args.stdout:
        sys.stdout.write(page)
        return 0
    if args.check:
        if not os.path.exists(args.out):
            sys.stderr.write("manual_render: %s does not exist; run tools/manual_render.py\n" % args.out)
            return 1
        with open(args.out, encoding="utf-8") as f:
            cur = f.read()
        if cur != page:
            sys.stderr.write("manual_render: %s is stale; re-run tools/manual_render.py\n" % args.out)
            return 1
        return 0

    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    with open(args.out, "w", encoding="utf-8") as f:
        f.write(page)
    sys.stderr.write("manual_render: wrote %s (%d bytes)\n" % (args.out, len(page)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
