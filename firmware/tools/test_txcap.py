#!/usr/bin/env python3
"""The bench-only power cap (src/Makefile TXCAP, drivers/tx_guard.h):
the default build stays at 10 %, only drive-table points (10, 25, 50,
100) compile, and anything else stops the build."""
import os, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "src")
CC = shutil.which("gcc") or shutil.which("cc")
fails = checks = 0


def build(defs):
    with tempfile.TemporaryDirectory() as d:
        c = os.path.join(d, "t.c")
        with open(c, "w") as f:
            f.write('#include "tx_guard.h"\n'
                    'int cap(void) { return TX_GUARD_POWER_MAX_PCT; }\n'
                    '_Static_assert(TX_GUARD_POWER_MAX_PCT > 0, "cap");\n')
        r = subprocess.run([CC, "-fsyntax-only", "-I", os.path.join(SRC, "drivers"),
                            "-I", SRC] + defs + [c], capture_output=True, text=True)
        return r.returncode == 0, r.stderr


def check(ok, what):
    global fails, checks
    checks += 1
    if not ok:
        fails += 1
        print("FAIL:", what)


if not CC:
    print("test_txcap.py: no C compiler, did not run")
    sys.exit(1)
ok, err = build(["-DTXCAP_DEFAULT_PROBE"])
check(ok, "the default build compiles: " + err[-300:])
with open(os.path.join(SRC, "drivers", "tx_guard.h"), encoding="utf-8") as f:
    check("#define TX_GUARD_POWER_MAX_PCT 10\n" in f.read(), "the default cap is 10")
for v in (10, 25, 50, 100):
    ok, err = build(["-DTX_GUARD_POWER_MAX_PCT=%d" % v])
    check(ok, "cap %d compiles: %s" % (v, err[-300:]))
for v in (0, 1, 5, 11, 30, 99, 101, 200):
    ok, err = build(["-DTX_GUARD_POWER_MAX_PCT=%d" % v])
    check(not ok and "drive-table point" in err, "cap %d is refused" % v)
print("test_txcap.py: %d checks, %d failed" % (checks, fails))
sys.exit(1 if fails else 0)
