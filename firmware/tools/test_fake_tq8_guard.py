#!/usr/bin/env python3
"""sim/fake_tq8.c must never reach a radio build.

fake_tq8.c stands in for the tq8 C interface (shackbox_tq8.h) in the
simulator only: it does no real reading or sealing, so a radio that linked it
would "load" a certificate that is not real (docs/LOGGING_DESIGN.md B5). The
radio links the Rust tq8 library instead.

This guard checks that:
  1. fake_tq8.c lives under firmware/src/sim/ (only sim/sim.mk's wildcard
     sim/*.c compiles it; the radio Makefile and build.py never wildcard
     sim/);
  2. no radio build file (src/Makefile, apps/pages.mk, build.py) names
     fake_tq8 in a source list;
  3. fake_tq8.c actually defines the sbx_tq8_* entry points (a real stand-in)
     and carries the "never a radio build" warning.
"""
import re
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parent.parent / "src"
REPO_FW = SRC.parent

checks = 0
fails = 0


def ok(cond, msg):
    global checks, fails
    checks += 1
    if not cond:
        fails += 1
        print("FAIL:", msg)


fake = SRC / "sim" / "fake_tq8.c"
ok(fake.exists(), "firmware/src/sim/fake_tq8.c is there")

# 1. it lives under sim/ and nowhere else
others = [p for p in SRC.rglob("fake_tq8.c") if p != fake]
ok(not others, "fake_tq8.c exists only under sim/ (%s)" % ", ".join(str(p) for p in others))

# 2. no radio build file names it in a source list. The one allowed mention
# is the test target invoking this guard by its own name
# (rt test_fake_tq8_guard ...): that compiles nothing. Any other line that
# names fake_tq8 (a source list, a wildcard, an object) is a failure.
for rel in ("Makefile", "apps/pages.mk"):
    txt = (SRC / rel).read_text(errors="replace")
    stray = [ln for ln in txt.splitlines()
             if "fake_tq8" in ln and not re.search(r"\btest_fake_tq8_guard\b", ln)]
    ok(not stray, "%s names fake_tq8 outside the guard's own test runner: %s"
       % (rel, " | ".join(ln.strip() for ln in stray)))
    # and the radio Makefile must not wildcard sim/*.c into a radio list
    if rel == "Makefile":
        ok(not re.search(r"(APP_SRC|BOOT_SRC|GUI|COMMON)\b[^\n]*\bsim/", txt),
           "Makefile does not pull sim/ into a radio source list")
bp = REPO_FW / "build.py"
if bp.exists():
    ok("fake_tq8" not in bp.read_text(errors="replace"), "build.py does not name fake_tq8")

# 3. it is a real stand-in and warns against shipping
body = fake.read_text(errors="replace") if fake.exists() else ""
for sym in ("sbx_tq8_file_kind", "sbx_tq8_p12_info", "sbx_tq8_p12_seal",
            "sbx_tq8_seal", "sbx_tq8_open_seal", "sbx_tq8_p12_password_state",
            "sbx_tq8_sealed_len"):
    ok(re.search(r"\b%s\b\s*\(" % sym, body) is not None,
       "fake_tq8.c defines %s (a stand-in for the library)" % sym)
ok(re.search(r"never\b.*\bradio build", body, re.I | re.S) is not None,
   "fake_tq8.c carries the 'never a radio build' warning")

print("test_fake_tq8_guard %d checks, %d failed" % (checks, fails))
sys.exit(1 if fails else 0)
