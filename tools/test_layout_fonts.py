#!/usr/bin/env python3
"""The layout file's fonts: the names ui/layout/README.md lists for a
`"font"` are exactly the ones ui/layout.c accepts, and each of them is a
font the firmware has (ui/fonts/NAME.c, `ui_font_NAME` in ui/theme.h).
A name the README offers that layout.c refuses would be reported as an
"unknown font" on the radio and drawn in the default font instead.

    python3 tools/test_layout_fonts.py [SRC]

Reads SRC (default src/ next to this folder). Prints
"test_layout_fonts.py: N checks, M failed" as the C tests do (src/Makefile).
"""
import re
import sys
from pathlib import Path

SRC = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "src"
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print("FAIL: " + what)


def layout_fonts(text):
    """the names in layout.c's font() table"""
    m = re.search(r"static const lv_font_t \*font\(.*?fonts\[\] = \{(.*?)\};", text, re.S)
    return re.findall(r'\{ "(\w+)", &ui_font_(\w+) \}', m.group(1)) if m else []


def readme_fonts(text):
    """the backticked names on the README's "Fonts:" paragraph"""
    m = re.search(r"^Fonts: (.*?)\n\n", text, re.S | re.M)
    return list(dict.fromkeys(re.findall(r"`(\w+)`", m.group(1)))) if m else []


def main():
    table = layout_fonts((SRC / "ui" / "layout.c").read_text())
    readme = readme_fonts((SRC / "ui" / "layout" / "README.md").read_text())
    theme_h = (SRC / "ui" / "theme.h").read_text()
    check(len(table) > 0, "layout.c: the font table found")
    check(len(readme) > 0, "layout/README.md: the Fonts line found")
    names = [n for n, _ in table]
    for name, sym in table:
        check(name == sym, "layout.c: %r names ui_font_%s" % (name, sym))
        check((SRC / "ui" / "fonts" / (name + ".c")).is_file(), "ui/fonts/%s.c exists" % name)
        check(re.search(r"\bextern lv_font_t ui_font_%s;|\bLV_FONT_DECLARE\(ui_font_%s\)" % (name, name),
                        theme_h) is not None, "theme.h declares ui_font_%s" % name)
    check(len(set(names)) == len(names), "layout.c: no font twice")
    for name in readme:
        check(name in names, "layout/README.md offers %r: layout.c accepts it" % name)
    for name in names:
        check(name in readme, "layout.c accepts %r: layout/README.md lists it" % name)
    print("test_layout_fonts.py: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
