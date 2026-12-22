#!/usr/bin/env python3
"""The MULTI popup's places (src/app/multi_place.h) against the code: a
place marked live has its settings field read outside the menu (the radio
uses it); a place marked not live has no reader, so the popup's "not yet"
is true. A field that gains a reader fails here until its place is made
live again.

    python3 tools/test_multi_live.py [SRC]

Prints "test_multi_live.py: N checks, M failed" as the C tests do.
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


# where a setting is only shown, changed or stored, not used
NOT_A_USE = {"app/radio_ui.c", "rtos/settings.c"}
SKIP_DIRS = {"tests", "sim", "third_party", "build"}

hdr = SRC / "app" / "multi_place.h"
check(hdr.exists(), "src/app/multi_place.h exists")
places = re.findall(r"X\((M_\w+),\s*(\w+),\s*([01])\)", hdr.read_text(encoding="utf-8")) if hdr.exists() else []
check(len(places) >= 8, "multi_place.h lists the MULTI places (%d)" % len(places))

sources = []
for p in SRC.rglob("*.c"):
    rel = p.relative_to(SRC).as_posix()
    if rel.split("/")[0] in SKIP_DIRS or rel in NOT_A_USE:
        continue
    sources.append((rel, p.read_text(encoding="utf-8", errors="replace")))

for place, field, live in places:
    pat = re.compile(r"[.>]" + re.escape(field) + r"\b")
    readers = [rel for rel, text in sources if pat.search(text)]
    if live == "1":
        check(bool(readers), "%s is live: %s is read outside the menu" % (place, field))
    else:
        check(not readers, "%s says \"not yet\": nothing reads %s (read in %s)" % (place, field, ", ".join(readers) or "-"))

ui = (SRC / "app" / "radio_ui.c").read_text(encoding="utf-8")
check('#include "multi_place.h"' in ui, "radio_ui.c takes its places from multi_place.h")
check("multi_place_live(" in ui, "radio_ui.c's MULTI refuses a place that is not live")

print("test_multi_live.py: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
