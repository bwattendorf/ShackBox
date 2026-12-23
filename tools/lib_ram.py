#!/usr/bin/env python3
"""Measure the ARM static library's static RAM and keep it under a limit.

libshackbox_modes.a (crates/shackbox-ffi, target armv7a-none-eabihf, the
release profile firmware/build.py links) keeps its .bss and .data in the
radio's RAM. This sums every symbol's .bss + .data size and fails if the
total is over a stated limit, so a new static buffer that would push the
firmware below its free-RAM floor is caught here first.

    python3 tools/lib_ram.py                 # build the lib, then check
    python3 tools/lib_ram.py --top 40        # also list the biggest symbols
    python3 tools/lib_ram.py --lib PATH.a    # check a lib already built
    python3 tools/lib_ram.py --limit N       # override the limit

.rodata (`r`/`R`, e.g. immutable lookup tables and `const`) is NOT counted:
it lives in the code image, not the RAM the floor measures. Moving a buffer
to caller-lent memory (the `*_work_size` / `*_work_init` / `*_work_done`
pattern) or to a shared work area takes it out of this total.
"""
import argparse
import re
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
TARGET = "armv7a-none-eabihf"
LIB_REL = f"target/{TARGET}/release/libshackbox_modes.a"

# The cap, in bytes. After moving the WEFAX and NAVTEX state to caller-lent
# memory (cloud/lib-ram-diet), the total is 1 459 864 B. The cap sits a
# little above that and well below the pre-lent master total of 2026-12-22
# (1 534 288 B), so a regrowth of that size fails the check. Raise it only
# with a reason: every byte of .bss/.data is a byte off the firmware's
# free-RAM floor.
DEFAULT_LIMIT = 1_475_000

_NM_LINE = re.compile(r"^\s*[0-9a-fA-F]*\s+([0-9a-fA-F]+)\s+([a-zA-Z])\s+(.+)$")


def sum_ram(nm_output):
    """(.bss+.data total, [(size, kind, name), ...]) from `nm --print-size`.

    Counts only `b`/`B` (.bss) and `d`/`D` (.data); ignores `r`/`R`
    (.rodata), `t`/`T` (code) and the rest.
    """
    total = 0
    syms = []
    for line in nm_output.splitlines():
        m = _NM_LINE.match(line)
        if not m:
            continue
        size = int(m.group(1), 16)
        t = m.group(2).lower()
        name = m.group(3)
        if t == "b":
            total += size
            syms.append((size, "bss", name))
        elif t == "d":
            total += size
            syms.append((size, "data", name))
    return total, syms


def find_nm():
    """llvm-nm from the rustc sysroot (reads ARM objects), or arm nm/nm."""
    try:
        sysroot = subprocess.check_output(
            ["rustc", "--print", "sysroot"], text=True
        ).strip()
        hits = list(Path(sysroot).rglob("llvm-nm"))
        if hits:
            return str(hits[0])
    except (OSError, subprocess.CalledProcessError):
        pass
    for name in ("arm-none-eabi-nm", "llvm-nm", "nm"):
        from shutil import which

        if which(name):
            return name
    raise SystemExit("no nm found (need llvm-nm, arm-none-eabi-nm or nm)")


def build():
    subprocess.check_call(
        ["cargo", "build", "--release", "-p", "shackbox-ffi", "--target", TARGET],
        cwd=REPO,
    )


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--lib", help="a .a to check instead of building one")
    ap.add_argument("--limit", type=int, default=DEFAULT_LIMIT)
    ap.add_argument("--top", type=int, default=0, help="list the N biggest symbols")
    ap.add_argument("--no-build", action="store_true")
    args = ap.parse_args(argv)

    lib = Path(args.lib) if args.lib else REPO / LIB_REL
    if not args.lib and not args.no_build:
        build()
    if not lib.exists():
        raise SystemExit(f"library not found: {lib} (build it first)")

    nm = find_nm()
    out = subprocess.check_output([nm, "--print-size", str(lib)], text=True)
    total, syms = sum_ram(out)

    print(f"libshackbox_modes.a static RAM (.bss + .data): {total} bytes")
    print(f"limit: {args.limit} bytes")
    if args.top:
        print(f"--- {args.top} biggest symbols ---")
        for size, kind, name in sorted(syms, reverse=True)[: args.top]:
            print(f"{size:>8}  {kind:4}  {name}")

    if total > args.limit:
        print(f"FAIL: over the limit by {total - args.limit} bytes", file=sys.stderr)
        return 1
    print(f"OK: {args.limit - total} bytes of headroom")
    return 0


if __name__ == "__main__":
    sys.exit(main())
