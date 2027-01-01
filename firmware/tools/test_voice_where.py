#!/usr/bin/env python3
"""SET > Voice Modes' grey line "Tones, offset, VOX" (src/app/voice_ui.c):
it says where each of the three is on the radio today, in every language,
and it fits its place on the page.

The line said "not yet" until rc.3 (#202, #206), then "in FUNCTION, and
SET > Function": VOX is not in the FUNCTION popup, it is the VOX key. So
this reads where they are from the program (src/app/radio_ui.c: the
FUNCTION popup's TONE and DUP tiles and their captions, the VOX key's
handler) and holds each language's line to it: a tile renamed or moved,
or a translation that drops a place, fails here.

The two texts are labels side by side on a row beside the return key:
the first must end before the second starts (GREY_X), the second before
the key. Widths as LVGL measures them: the page's font
(src/ui/fonts/NAME.c, no kerning), and for a character it lacks the
translation's own font as tools/lang_font.py makes it from tools/fonts'
Latin font (at the largest of its sizes that is not larger); a character
that font lacks too (Japanese: its font is not in this repository) counts
as one em, which is what a full-width character takes.

    python3 tools/test_voice_where.py [REPO]

Prints "test_voice_where.py: N checks, M failed" (src/Makefile).
"""
import os
import re
import sys

TOOLS = os.path.dirname(os.path.abspath(__file__))
REPO = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(TOOLS))
SRC = os.path.join(REPO, "firmware", "src")
sys.path.insert(0, TOOLS)
import lang_font  # noqa: E402
import mkfont  # noqa: E402

LANGS = ("en", "de", "es", "fr", "ja")
LANG_FONT_SIZES = (12, 14, 16)          # tools/lang_font.py --sizes, its default
GAP = 4                                 # px between the two texts, and before the key: a space of the font
checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAILED: " + what)
    return cond


def read(*path):
    with open(os.path.join(SRC, *path), encoding="utf-8") as f:
        return f.read()


def texts(lang):
    out = {}
    for line in read("ui", "lang", lang + ".txt").split("\n"):
        if line and not line.startswith("#") and "=" in line:
            k, v = line.split("=", 1)
            out[k] = v
    return out


class Font:
    """the page's font and, behind it, a translation's"""

    def __init__(self, name):
        text = read("ui", "fonts", name + ".c")
        glyphs = text[text.index("glyph_dsc[] = {"):text.index("cmaps[] = {")]
        self.adv = [int(a) for a in re.findall(r"\.adv_w = (\d+)", glyphs)]
        self.ranges = [(int(a), int(n), int(g)) for a, n, g in re.findall(
            r"\.range_start = (\d+), \.range_length = (\d+), \.glyph_id_start = (\d+)", text)]
        self.plain = ".kern_dsc = NULL" in text
        self.px = int(re.search(r"(\d+)$", name).group(1))
        self.latin = None

    def builtin(self, cp):
        for start, n, first in self.ranges:
            if start <= cp < start + n and first + cp - start < len(self.adv):
                return self.adv[first + cp - start]
        return None

    def other(self, ch):
        """1/16 px from the translation's font; one em where it has no such character"""
        from PIL import ImageFont

        if self.latin is None:
            ttf = os.path.join(TOOLS, "fonts", "AtkinsonHyperlegible-Regular.ttf")
            px = max([s for s in LANG_FONT_SIZES if s <= self.px] or [min(LANG_FONT_SIZES)])
            self.latin = (ImageFont.truetype(ttf, px), lang_font.font_cmap(ttf), px)
        font, has, px = self.latin
        if ord(ch) not in has:
            return px * 16
        return mkfont.glyph(font, ch, font.getmetrics()[0])[0]

    def width(self, text):
        w = 0
        for ch in text:
            adv = self.builtin(ord(ch))
            if adv is None:
                adv = self.other(ch)
            w += (adv + 8) >> 4             # lv_font_get_glyph_dsc_fmt_txt's rounding
        return w


def define(text, name):
    m = re.search(r"^#define %s\s+(\d+)\b" % name, text, re.M)
    return int(m.group(1)) if m else None


def function_tiles(radio):
    """the FUNCTION popup (radio_ui.c): its tiles in order, and each one's caption key"""
    m = re.search(r"enum \{ (F_PREAMP,[^}]*?), F_COUNT \};", radio)
    tiles = [t.strip() for t in m.group(1).split(",")] if m else []
    m = re.search(r"static const uint16_t names\[F_COUNT\] = \{(.*?)\};", radio, re.S)
    names = [n.strip() for n in m.group(1).split(",") if n.strip()] if m else []
    return tiles, dict(zip(tiles, names))


def main():
    radio = read("app", "radio_ui.c")
    page = read("app", "voice_ui.c")
    en = texts("en")

    # where each is: the FUNCTION popup's TONE and DUP tiles, the VOX key
    tiles, names = function_tiles(radio)
    ok("F_TONE" in tiles and "F_DUP" in tiles, "radio_ui.c: the FUNCTION popup has a tone tile and a duplex tile")
    m = re.search(r"if \(i == F_TONE\) \{[^}]*?it->name = \"(\w+)\";", radio, re.S)
    tone = m.group(1) if m else None
    ok(tone is not None, "radio_ui.c func_item(): the tone tile's caption found")
    dup = en.get(names.get("F_DUP", "").replace("STR_", "", 1))
    ok(dup is not None, "radio_ui.c func_item(): the duplex tile's caption found (%s)" % names.get("F_DUP"))
    ok(not any("VOX" in t for t in tiles), "radio_ui.c: VOX is no tile of the FUNCTION popup (the line would say so)")
    ok(re.search(r"\[KEY_VOX\]\s*=\s*key_vox\b", radio) is not None, "radio_ui.c: the VOX key has its handler (key_vox)")

    # the page shows these two keys side by side, and which font and where
    m = re.search(r"\{ STR_(\w+), STR_(\w+) \},[^\n]*\n\s*\{ STR_VOICE_DV, STR_VOICE_DV_WHERE \},", page)
    if not ok(m is not None, "voice_ui.c: the row before \"Digital voice\" found"):
        return done()
    k_what, k_where = m.group(1), m.group(2)
    m = re.search(r"static void small\(.*?&ui_font_(\w+),", page, re.S)
    rows = re.search(r"small\(LBL_X, y, tr_id\(\w+\[i\]\[0\]\), UI_FAINT\);\s*small\(GREY_X, y, tr_id\(\w+\[i\]\[1\]\), UI_FAINT\);", page)
    key = re.search(r"ui_return_icon\(key\(LV_HOR_RES - (\d+) - UI_POPUP_RETURN_W,", page)
    lbl_x, grey_x = define(page, "LBL_X"), define(page, "GREY_X")
    lcd_w = define(read("board", "ic705", "board.h"), "LCD_W")
    ret_w = define(read("ui", "popup.h"), "UI_POPUP_RETURN_W")
    if not ok(m and rows and key and None not in (lbl_x, grey_x, lcd_w, ret_w),
              "voice_ui.c: the rows' font, their two columns and the return key found"):
        return done()
    font = Font(m.group(1))
    ok(font.plain and len(font.adv) > 95, "ui/fonts/%s.c: no kerning (what width() assumes)" % m.group(1))
    key_x = lcd_w - int(key.group(1)) - ret_w
    ok(lbl_x < grey_x < key_x, "the columns: the first text, the second, then the return key")

    items = None
    for lang in LANGS:
        t = texts(lang)
        what, where = t.get(k_what), t.get(k_where)
        if not ok(what and where, "%s.txt has %s and %s" % (lang, k_what, k_where)):
            continue
        # it says where: each place by the name the radio shows, in the order of the first text
        at = [where.find("FUNCTION > " + (tone or "?")), where.find(dup or "?"), where.rfind("VOX")]
        ok(-1 not in at and at == sorted(at),
           "%s.txt %s=%r: names FUNCTION > %s, then %s, then the VOX key" % (lang, k_where, where, tone, dup))
        ok(not re.search(r"not yet|noch nicht|todav|pas encore|未対応|まだ", where, re.I),
           "%s.txt %s=%r: says not yet, and all three are there" % (lang, k_where, where))
        n = len([p for p in re.split(r"[,、]", what) if p.strip()])
        items = n if items is None else items
        ok(n == items and what.rstrip().endswith("VOX"),
           "%s.txt %s=%r: the same %s things as the English (tones, offset, VOX)" % (lang, k_what, what, items))
        w = font.width(what)
        ok(lbl_x + w + GAP <= grey_x, "%s.txt %s=%r is %d px from x %d: the next text starts at %d"
           % (lang, k_what, what, w, lbl_x, grey_x))
        w = font.width(where)
        ok(grey_x + w + GAP <= key_x, "%s.txt %s=%r is %d px from x %d: the return key starts at %d"
           % (lang, k_where, where, w, grey_x, key_x))
    ok("VOX key" in en.get(k_where, ""), "en.txt %s: VOX is \"the VOX key\"" % k_where)
    return done()


def done():
    print("test_voice_where.py: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
