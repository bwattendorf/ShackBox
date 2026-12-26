#!/usr/bin/env python3
"""The RAM a ShackBox app (src/apps/kit/app.ld) leaves to lend, printed each
build: the span from the end of its program to BOOT.BIN, plus the three
app_kit_spans adds (the staging area's cached part, the end of BOOT.BIN's
megabyte, APP.BIN's .highram). Fails the build when the whole is under
--need bytes (XARA's HF 2300/2750 station: 6.5 MiB, shackbox-modes HEAP_HF2300).

  app_room.py NM ELF [--need BYTES] [--no-gap]

BYTES: a number, FILE:NAME (the #define NAME in FILE, so that the number is
the source's own), or several of them with + between. --no-gap: the end of
BOOT.BIN's megabyte is not counted: app_kit_spans lends it only when the
BOOT.BIN that runs leaves it free.
"""
import argparse
import re
import subprocess
import sys

STAGE_CACHED = 0x20900000               # src/apps/kit/app_kit.c
RAM_TRAMP = 0x209C0000                  # src/include/board.h
GAP = (0x20750000, 0x20800000)          # BOOTGAP, as rtos/app.ld's
HIGH = (0x209D1000, 0x209E8000)         # APP.BIN's .highram, lent by an app
NEED = 13 << 19                         # shackbox-modes HEAP_HF2300: 6.5 MiB


def symbols(nm, elf):
    out = subprocess.run([nm, elf], check=True, capture_output=True, text=True).stdout
    syms = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3:
            syms[parts[2]] = int(parts[0], 16)
    return syms


def room(syms):
    """(program end, free span, staging, gap, high, total) from the symbols"""
    lo, hi = syms["__kit_free_start"], syms["__kit_free_end"]
    free = hi - lo
    stage = RAM_TRAMP - STAGE_CACHED
    gap = GAP[1] - GAP[0]
    high = HIGH[1] - HIGH[0]
    return lo, free, stage, gap, high, free + stage + gap + high


def need_of(text):
    """--need's @text in bytes; SystemExit for a name that is not there"""
    total = 0
    for part in text.split("+"):
        if ":" in part:
            path, name = part.rsplit(":", 1)
            with open(path, encoding="utf-8") as f:
                m = re.search(r"^#define\s+%s\s+(.+?)\s*(?:/\*.*)?$" % re.escape(name), f.read(), re.M)
            value = re.sub(r"\b(0[xX][0-9a-fA-F]+|\d+)[uUlL]+\b", r"\1", m.group(1)) if m else ""
            if not re.fullmatch(r"[0-9a-fA-FxX\s()+*]+", value):
                raise SystemExit("app_room: no #define %s of a number in %s" % (name, path))
            part = str(eval(value, {"__builtins__": {}}))   # digits, brackets, + and * only
        total += int(part, 0)
    return total


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("nm")
    ap.add_argument("elf")
    ap.add_argument("--need", default=str(NEED))
    ap.add_argument("--no-gap", action="store_true")
    a = ap.parse_args(argv)
    a.need = need_of(a.need)
    syms = symbols(a.nm, a.elf)
    for s in ("__kit_free_start", "__kit_free_end", "__image_start", "__bss_end"):
        if s not in syms:
            print("app_room: %s has no %s (not linked with apps/kit/app.ld?)" % (a.elf, s))
            return 1
    end, free, stage, gap, high, total = room(syms)
    code = syms["__bss_end"] - syms["__image_start"]
    print("app_room: program %d bytes (code, data, .bss) at %08x..%08x; lent: %d below BOOT.BIN"
          " + %d staging + %d after BOOT.BIN + %d high = %d bytes (%.2f MiB); %d needed"
          % (code, syms["__image_start"], end, free, stage, gap, high, total, total / 1048576.0, a.need))
    if a.no_gap:
        total -= gap
        print("app_room: without the %d after BOOT.BIN: %d bytes, %d more than needed" % (gap, total, total - a.need))
    if total < a.need:
        print("app_room: FAILED: %d bytes short" % (a.need - total))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
