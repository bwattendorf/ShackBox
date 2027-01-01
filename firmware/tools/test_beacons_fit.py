#!/usr/bin/env python3
"""The BEACONS page's table (src/apps/beacons/beacons_ui.c): every station's
call sign and place name is whole in its column.

A cell of the table is a label of a fixed width that clips what does not
fit (LV_LABEL_LONG_CLIP), so a name wider than its column loses its end on
the radio ("United Nations, New York" in a 150 px column, #201). This
measures every name of the station list as LVGL measures a label's text:
the advance widths of the radio's own font (src/ui/fonts/NAME.c, made by
tools/mkfont.py: no kerning), each rounded to a whole pixel as
lv_font_get_glyph_dsc_fmt_txt does.

    python3 tools/test_beacons_fit.py [REPO]

The list is the library's (crates/ncdxf/src/schedule.rs, what the radio
links) and the simulator's copy of it (src/sim/fake_ncdxf.c); the columns
and the cells' font are read from beacons_ui.c. A longer name added to the
list, a narrower column or a wider font fails here. Prints
"test_beacons_fit.py: N checks, M failed" as the C tests do (src/Makefile).
"""
import re
import sys
from pathlib import Path

REPO = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2]
SRC = REPO / "firmware" / "src"
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print("FAIL: " + what)
    return ok


class Font:
    """a font file of tools/mkfont.py's: the glyphs' advances, the ranges"""

    def __init__(self, path):
        text = path.read_text(encoding="utf-8")
        glyphs = text[text.index("glyph_dsc[] = {"):text.index("cmaps[] = {")]
        self.adv = [int(a) for a in re.findall(r"\.adv_w = (\d+)", glyphs)]
        self.ranges = [(int(a), int(n), int(g), t) for a, n, g, t in re.findall(
            r"\.range_start = (\d+), \.range_length = (\d+), \.glyph_id_start = (\d+),.*?\.type = (\w+)", text)]
        self.plain = (".kern_dsc = NULL" in text and
                      all(t == "LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY" for _, _, _, t in self.ranges))

    def glyph(self, cp):
        for start, n, first, _ in self.ranges:
            if start <= cp < start + n:
                return first + cp - start
        return 0

    def width(self, text):
        """as lv_text_get_width with no letter space: None if the font lacks a character"""
        w = 0
        for ch in text:
            g = self.glyph(ord(ch))
            if not g or g >= len(self.adv):
                return None
            w += (self.adv[g] + 8) >> 4     # 1/16 px, rounded: lv_font_get_glyph_dsc_fmt_txt
        return w


def ints(body, names):
    """a C initialiser's sums of numbers and #defines, as numbers"""
    out = []
    for term in body.split(","):
        term = term.strip()
        if not term:
            continue
        if not re.fullmatch(r"[A-Z_0-9 +]+", term):
            return None
        total = 0
        for part in term.split("+"):
            part = part.strip()
            if part not in names and not part.isdigit():
                return None
            total += names[part] if part in names else int(part)
        out.append(total)
    return out


def page():
    """beacons_ui.c: the columns' names, their x and width, the cells' font"""
    text = (SRC / "apps" / "beacons" / "beacons_ui.c").read_text(encoding="utf-8")
    names = {k: int(v) for k, v in re.findall(r"^#define (\w+)\s+(\d+)\s*$", text, re.M)}
    m = re.search(r"enum \{ ((?:C_\w+, )+)COLS \};", text)
    cols = [c.strip() for c in m.group(1).split(",") if c.strip()] if m else []
    mx = re.search(r"col_x\[COLS\] = \{(.*?)\};", text, re.S)
    mw = re.search(r"col_w\[COLS\] = \{(.*?)\};", text, re.S)
    x = ints(mx.group(1), names) if mx else None
    w = ints(mw.group(1), names) if mw else None
    # the rows' cells: label(u.row[i], col_x[c], 4, col_w[c], &ui_font_NAME, ...
    mf = re.search(r"u\.cell\[i\]\[c\] = label\(u\.row\[i\], col_x\[c\], \d+, col_w\[c\], &ui_font_(\w+),", text)
    clip = "lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP)" in text
    return cols, x, w, mf.group(1) if mf else None, clip


def library():
    """(call, place) of every beacon in crates/ncdxf's list"""
    text = (REPO / "crates" / "ncdxf" / "src" / "schedule.rs").read_text(encoding="utf-8")
    i = text.index("pub const BEACONS")
    body = text[i:text.index("\n];", i)]
    return re.findall(r'call: "([^"]*)",\s*qth: "([^"]*)"', body)


def simulator():
    text = (SRC / "sim" / "fake_ncdxf.c").read_text(encoding="utf-8")
    i = text.index("static const struct st beacons[")
    body = text[i:text.index("\n};", i)]
    return re.findall(r'\{ "([^"]*)", "([^"]*)",', body)


def main():
    cols, x, w, font_name, clip = page()
    if not check(cols and x and w and len(x) == len(cols) == len(w) and font_name,
                 "beacons_ui.c: the columns (col_x, col_w) and the cells' font found"):
        return done()
    check(clip, "beacons_ui.c: a cell clips what does not fit (else this test measures the wrong thing)")
    font = Font(SRC / "ui" / "fonts" / (font_name + ".c"))
    check(font.plain and len(font.adv) > 95, "ui/fonts/%s.c: plain ranges, no kerning (what width() assumes)" % font_name)
    lib, sim = library(), simulator()
    check(len(lib) >= 18, "crates/ncdxf: the station list found (%d)" % len(lib))
    check(sim == lib, "the simulator's station list (sim/fake_ncdxf.c) is the library's")
    for i in range(len(cols) - 1):
        check(x[i] + w[i] <= x[i + 1], "%s (x %d, %d wide) ends before %s starts (x %d)"
              % (cols[i], x[i], w[i], cols[i + 1], x[i + 1]))
    space = font.width(" ")
    for col, what, texts in (("C_CALL", "call sign", [c for c, _ in lib + sim]),
                             ("C_QTH", "place", [q for _, q in lib + sim])):
        if not check(col in cols and cols.index(col) + 1 < len(cols), "the %s column found" % what):
            continue
        c = cols.index(col)
        for t in dict.fromkeys(texts):
            tw = font.width(t)
            if not check(tw is not None, "%s %r: every character is in ui_font_%s" % (what, t, font_name)):
                continue
            check(tw <= w[c], "%s %r is %d px in ui_font_%s: the column is %d px (it would be cut off)"
                  % (what, t, tw, font_name, w[c]))
            check(x[c] + tw + space <= x[c + 1], "%s %r (%d px from x %d) ends a space (%d px) before %s (x %d)"
                  % (what, t, tw, x[c], space, cols[c + 1], x[c + 1]))
    return done()


def done():
    print("test_beacons_fit.py: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
