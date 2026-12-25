#!/usr/bin/env python3
"""MENU > DIGITAL > APPS shows every app it can list, each whole on the screen.

It had six rows, the sixth half below the screen, and dropped the seventh
app without a word: WEFAX.BIN could not be started (the radio, 2026-12-25).
Reads the page's sizes (src/app/apps_ui.c), the list's (apps.h) and the
apps a release carries (src/Makefile's APPS)."""
import re
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parent.parent / "src"
SCREEN_H, TITLE_H = 272, 46             # the page starts under the title bar (menu_ui.c)
checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def num(text, name, default=None):
    m = re.search(r"^#define\s+%s\s+(\d+)" % name, text, re.M)
    return int(m.group(1)) if m else default


ui = (SRC / "app" / "apps_ui.c").read_text(encoding="utf-8")
most = num((SRC / "app" / "apps.h").read_text(encoding="utf-8"), "APPS_MAX")
shipped = len(re.findall(r"apps/\w+\.BIN", re.search(r"^APPS\s*:=(.*)$", (SRC / "Makefile").read_text(encoding="utf-8"),
                                                    re.M).group(1)))
rows, cols = num(ui, "ROWS"), num(ui, "COLS", 1)
row_h, gap, first = num(ui, "ROW_H"), num(ui, "ROW_GAP", 4), num(ui, "ROW_TOP", 44)
ok(shipped >= 7, "the release's apps found (%d)" % shipped)
ok(shipped <= most, "a release's %d apps fit the list (%d)" % (shipped, most))
ok(rows * cols >= most, "the page has a place for each of the list's %d apps (%d)" % (most, rows * cols))
end = TITLE_H + first + rows * row_h + (rows - 1) * gap
ok(end <= SCREEN_H, "the last row ends on the screen (%d of %d)" % (end, SCREEN_H))
print("test_apps_page: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
