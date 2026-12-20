#!/usr/bin/env python3
"""A new shackbox-modes library relinks what links it (Fix 2026-12-20: a
new libshackbox_modes.a left APP.BIN as it was, make saw nothing new).

    python3 tools/test_relink.py [SRC]

Runs make -n in SRC (default src/ next to this folder) on a scratch
build folder and a scratch copy of the library (an empty file is
enough: nothing is built or linked), for each target that links it:
build/app/APP.BIN and build/apps/XARA.BIN (SBX_MODES_LIB) and
xara_bench_pc (SBX_MODES_HOST_LIB). With the target newer than all its
prerequisites make has nothing to do; with the library touched after
it, make must link it again.

Prints "test_relink: N checks, M failed" as the C tests do.
"""
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

SRC = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "src"
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print("FAIL: " + what)


def make(args):
    r = subprocess.run(["make", "--no-print-directory", "-C", str(SRC)] + args,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    return r.returncode, r.stdout


def prerequisites(common, target):
    """the prerequisites make knows for @target (its database, -p)"""
    _, out = make(common + ["-p", "-q", "--eval", "sbx-relink-noop: ;", "sbx-relink-noop"])
    for line in out.splitlines():
        if line.startswith(target + ":") and not line.startswith(target + "::"):
            rest = line[len(target) + 1:]
            if rest.startswith("=") or rest.lstrip().startswith(("LDLIBS", "CFLAGS")):
                continue                # a target-specific variable, not a rule
            return rest.split("|")[0].split()
    return None


with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    lib = tmp / "lib" / "target" / "armv7a-none-eabihf" / "release" / "libshackbox_modes.a"
    host = tmp / "lib" / "target" / "release" / "libshackbox_modes.a"
    out = tmp / "out"
    for p in (lib, host):
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(b"!<arch>\n")
    common = ["OUT=" + str(out), "SBX_MODES_LIB=" + str(lib), "SBX_MODES_HOST_LIB=" + str(host)]
    for target, used in ((out / "app" / "APP.BIN", lib), (out / "apps" / "XARA.BIN", lib),
                         (out / "test" / "xara_bench_pc", host)):
        name = target.relative_to(out).as_posix()
        pre = prerequisites(common, str(target))
        check(pre is not None, "%s: a rule for it" % name)
        if pre is None:
            continue
        check(str(used) in pre, "%s has the library %s among its prerequisites" % (name, used.name))
        # every prerequisite but the library old and not to be made; the target newer
        old = [a for p in pre if p != str(used) for a in ("-o", p)]
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(b"")
        t = target.stat().st_mtime
        os.utime(used, (t - 100, t - 100))
        for p in pre:                   # the real files among them (sources, link scripts)
            q = Path(p) if os.path.isabs(p) else SRC / p
            if q.exists() and q.stat().st_mtime >= t and str(q).startswith(str(tmp)):
                os.utime(q, (t - 100, t - 100))
        link = re.compile(r"-o\s+%s\b" % re.escape(str(target.with_suffix(".elf") if target.suffix else target)))
        rc, said = make(common + ["-n"] + old + [str(target)])
        check(rc == 0 and not link.search(said), "%s: nothing to link when it is newer than the library" % name)
        os.utime(used, (t + 100, t + 100))  # a new library
        rc, said = make(common + ["-n"] + old + [str(target)])
        check(rc == 0 and link.search(said) is not None,
              "%s: linked again after a new library (make -n said: %s)" % (name, said.strip()[-300:]))

print("test_relink: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
