#!/usr/bin/env python3
"""The build's power cap (src/Makefile TXCAP, drivers/tx_guard.h): the
default (release) build is at 100 % with Max TX Power's default 100 %
(Bruce, 2026-12-24: full power for v0.6.0; it was 10 % and 1 %), TXCAP
still builds the lower drive-table points for the bench, only drive-table
points (10, 25, 50, 100) compile, and anything else stops the build."""
import os, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "src")
CC = shutil.which("gcc") or shutil.which("cc")
fails = checks = 0


def build(defs, extra=""):
    with tempfile.TemporaryDirectory() as d:
        c = os.path.join(d, "t.c")
        with open(c, "w") as f:
            f.write('#include "tx_guard.h"\n'
                    'int cap(void) { return TX_GUARD_POWER_MAX_PCT; }\n'
                    '_Static_assert(TX_GUARD_POWER_MAX_PCT > 0, "cap");\n' + extra)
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
    head = f.read()
check("#define TX_GUARD_POWER_MAX_PCT 100\n" in head, "the default cap is 100")
check("#define TX_GUARD_MAX_POWER_DEFAULT 100\n" in head, "Max TX Power's default is 100")
ok, err = build([], '_Static_assert(TX_GUARD_POWER_MAX_PCT == 100, "default cap");\n'
                    '_Static_assert(TX_GUARD_MAX_POWER_DEFAULT == 100, "default Max TX Power");\n')
check(ok, "the default build's cap and Max TX Power are 100: " + err[-300:])
for v in (10, 25, 50, 100):
    ok, err = build(["-DTX_GUARD_POWER_MAX_PCT=%d" % v],
                    '_Static_assert(TX_GUARD_POWER_MAX_PCT == %d, "TXCAP");\n' % v)
    check(ok, "cap %d compiles, as %d: %s" % (v, v, err[-300:]))
for v in (0, 1, 5, 11, 30, 99, 101, 200):
    ok, err = build(["-DTX_GUARD_POWER_MAX_PCT=%d" % v])
    check(not ok and "drive-table point" in err, "cap %d is refused" % v)
print("test_txcap.py: %d checks, %d failed" % (checks, fails))
sys.exit(1 if fails else 0)
