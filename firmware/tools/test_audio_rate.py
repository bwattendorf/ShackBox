#!/usr/bin/env python3
"""Every receiver that joins the audio feed says the feed's rate first.

sbx_audio_add() has no conversion to give until sbx_audio_set_rate() was
called (include/shackbox_audio.h): JS8.BIN did not call it, so it said "JS8
hears nothing" on the radio (2026-12-25). Reads the firmware's C files."""
import re
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parent.parent / "src"
checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def code(p):
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", p.read_text(encoding="utf-8", errors="replace"), flags=re.S)


users = 0
for top in ("app", "apps", "modes"):
    for p in sorted((SRC / top).rglob("*.c")):
        c = code(p)
        add = c.find("sbx_audio_add(")
        if add < 0:
            continue
        users += 1
        rate = c.find("sbx_audio_set_rate(")
        ok(0 <= rate < add, "%s: sbx_audio_set_rate() before sbx_audio_add()" % p.relative_to(SRC).as_posix())
ok(users >= 3, "the feed's users found (%d)" % users)
print("test_audio_rate: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
