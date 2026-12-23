#!/usr/bin/env python3
"""The V/UHF LO's "settled" flag (src/drivers/radio.c lo_settled) has one
writer, radio_sub_apply (#107, 2026-12-23 review): radio_lo_bad() runs in
any task (the 800 MHz tuning check, radio_band.c) and used to set it,
racing radio_sub_apply's lo_settled = 0 for a new frequency, so a LO still
locking read as bad (a needless drop back below 470 MHz; fails safe).
radio.c has no host build (hardware throughout), so this reads the source:
every assignment of lo_settled is inside radio_sub_apply, radio_lo_bad only
reads it, and the new frequency's lo_settled = 0 comes before the
sublink_write that retunes the sub-CPU. Exit 1 on a failed check."""
import re
import sys
from pathlib import Path

root = Path(__file__).resolve().parent.parent / "src"
src = (root / "drivers" / "radio.c").read_text(errors="replace")
checks = failed = 0


def ok(c, what):
    global checks, failed
    checks += 1
    if not c:
        failed += 1
        print("FAIL: " + what)


def strip_comments(s):
    s = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), s, flags=re.S)
    return re.sub(r"//[^\n]*", "", s)


def body(s, name):
    """the body of function @name (from its definition's brace to the matching one)"""
    m = re.search(r"^[a-z][^\n;]*\b" + name + r"\s*\(void\)\s*\{", s, flags=re.M)
    if not m:
        return None, -1
    i, depth = m.end() - 1, 0
    for j in range(i, len(s)):
        if s[j] == "{":
            depth += 1
        elif s[j] == "}":
            depth -= 1
            if depth == 0:
                return s[i:j + 1], i
    return None, -1


s = strip_comments(src)
apply_b, apply_at = body(s, "radio_sub_apply")
bad_b, _ = body(s, "radio_lo_bad")
ok(apply_b is not None and bad_b is not None, "radio_sub_apply and radio_lo_bad found")
if apply_b is not None and bad_b is not None:
    writes = [m.start() for m in re.finditer(r"\blo_settled\s*=[^=]", s)]
    outside = [w for w in writes if not apply_at <= w < apply_at + len(apply_b)]
    ok(not outside, "lo_settled written only in radio_sub_apply (%d elsewhere, line %s)"
       % (len(outside), [s.count("\n", 0, w) + 1 for w in outside]))
    ok(re.search(r"\blo_settled\b", bad_b) is not None, "radio_lo_bad still reads lo_settled")
    ok(re.search(r"\blo_settled\s*=[^=]", bad_b) is None, "radio_lo_bad does not write lo_settled")
    ok(re.search(r"\blo_settled\s*=\s*1", apply_b) is not None, "radio_sub_apply sets it once settled")
    z = re.search(r"\blo_settled\s*=\s*0", apply_b)
    w6 = re.search(r"\bsublink_write\s*\(\s*6\b", apply_b)
    ok(z is not None and w6 is not None and z.start() < w6.start(),
       "the new frequency's lo_settled = 0 before the sub-CPU is told it")

print("test_lo_settled: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
