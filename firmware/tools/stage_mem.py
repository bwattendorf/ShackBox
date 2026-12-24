#!/usr/bin/env python3
"""The staging area's parts (src/include/stage_mem.h) against the programs
built, each build; fails the build on any of:

  - APP.BIN's room for put and restart.c (__stage_room) not exactly USB's
    window (STAGE_USB_START..STAGE_USB_END), or running into its buffers;
  - APP.BIN's .stagemem (__stagemem_start..__stagemem_end) outside
    STAGE_MEM, or anything else of APP.BIN's in the staging area (in USB's
    window, or past .stagemem, where start.S would not clear it);
  - BOOT.BIN's file bigger than APP.BIN's room (restart.c reads it there
    before the copy loop starts it) or than BOOT_FILE_MAX;
  - an app (--app) with anything of its own in STAGE_MEM, the part it lends
    to its heap (apps/kit/app_kit.c), or a room that is not all of the
    staging area.

It prints what .stagemem holds and the RAM APP.BIN has free below its MMU
table with and without USB's budget (APP_USB_RESERVE).

    stage_mem.py NM HEADER APP_ELF BOOT_BIN [--margin N]   (APP.BIN's build)
    stage_mem.py NM HEADER --app ELF...                     (an app's)
"""
import argparse
import os
import re
import subprocess
import sys

NAMES = ("STAGE_USB_START", "STAGE_USB_END", "STAGE_MEM_START", "STAGE_MEM_END", "APP_USB_RESERVE")


def header(path):
    """the numbers stage_mem.h writes out"""
    text = open(path).read()
    found = {}
    for name in NAMES:
        m = re.search(r"^#define\s+%s\s+(0x[0-9A-Fa-f]+|\d+)[uU]?\b" % name, text, re.M)
        if not m:
            raise ValueError("%s: no plain number for %s" % (path, name))
        found[name] = int(m.group(1), 0)
    found["STAGE_USB_SIZE"] = found["STAGE_USB_END"] - found["STAGE_USB_START"]
    found["BOOT_FILE_MAX"] = found["STAGE_USB_SIZE"]
    return found


def symbols(nm, elf):
    """[(address, size or None, name)] of the defined symbols"""
    out = subprocess.run([nm, "-S", "--defined-only", elf], check=True,
                         capture_output=True, text=True).stdout
    syms = []
    for line in out.splitlines():
        p = line.split()
        if len(p) == 4:
            syms.append((int(p[0], 16), int(p[1], 16), p[3]))
        elif len(p) == 3:
            syms.append((int(p[0], 16), None, p[2]))
    return syms


def named(syms, name):
    for a, _, n in syms:
        if n == name:
            return a
    return None


def inside(a, size, lo, hi):
    """the symbol at @a (@size bytes, None: a mark) within lo..hi"""
    if size is None:
        return lo <= a <= hi
    return lo <= a and a + size <= hi


def touches(a, size, lo, hi):
    """the symbol at @a (@size bytes, None or 0: a mark) in any of lo..hi"""
    if size:
        return a < hi and a + size > lo
    return lo <= a < hi


def check_app_bin(h, syms):
    """(problems, the symbols in .stagemem) for APP.elf's symbols"""
    bad = []
    room = named(syms, "__stage_room")
    lo, hi = named(syms, "__stagemem_start"), named(syms, "__stagemem_end")
    stage_lo, stage_hi = h["STAGE_USB_START"], h["STAGE_MEM_END"]
    if room is None:
        bad.append("APP.elf has no __stage_room (rtos/app.ld): put's room in the staging area")
    elif room != h["STAGE_USB_SIZE"]:
        bad.append("APP.BIN's room for put and restart.c is %d bytes, not USB's window's %d "
                   "(stage_mem.h, rtos/app.ld __stage_room)" % (room, h["STAGE_USB_SIZE"]))
    if lo is None or hi is None:
        bad.append("APP.elf has no __stagemem_start/__stagemem_end (rtos/app.ld .stagemem)")
        return bad, []
    if hi < lo or (hi > lo and not (h["STAGE_MEM_START"] <= lo and hi <= h["STAGE_MEM_END"])):
        bad.append("APP.BIN's .stagemem %08x..%08x is outside STAGE_MEM %08x..%08x"
                   % (lo, hi, h["STAGE_MEM_START"], h["STAGE_MEM_END"]))
    if room is not None and hi > lo and h["STAGE_USB_START"] + room > lo:
        bad.append("APP.BIN's room for put and restart.c (to %08x) runs into its .stagemem at %08x"
                   % (h["STAGE_USB_START"] + room, lo))
    held = []
    for a, size, name in syms:
        if name in ("__stagemem_start", "__stagemem_end") or not touches(a, size, stage_lo, stage_hi):
            continue
        if hi > lo and inside(a, size, lo, hi):
            if size:
                held.append((a, size, name))
            continue
        where = "USB's window" if a < h["STAGE_USB_END"] else "the staging area outside .stagemem"
        bad.append("APP.BIN's %s at %08x (%s bytes) is in %s" % (name, a, size, where))
    return bad, held


def check_boot(h, room, boot_size):
    bad = []
    if boot_size > h["BOOT_FILE_MAX"]:
        bad.append("BOOT.BIN is %d bytes, more than BOOT_FILE_MAX %d (stage_mem.h: restart.c "
                   "reads it into USB's window)" % (boot_size, h["BOOT_FILE_MAX"]))
    elif room is not None and boot_size > room:
        bad.append("BOOT.BIN is %d bytes, more than APP.BIN's room %d for it (restart.c)"
                   % (boot_size, room))
    return bad


def check_app(h, syms, name):
    """an app (apps/kit/app.ld): nothing of its own in the part it lends"""
    bad = []
    room = named(syms, "__stage_room")
    if room != h["STAGE_MEM_END"] - h["STAGE_USB_START"]:
        bad.append("%s: its room in the staging area is %s, not all of it" % (name, room))
    for a, size, sym in syms:
        if not touches(a, size, h["STAGE_MEM_START"], h["STAGE_MEM_END"]):
            continue
        bad.append("%s: its %s at %08x (%s bytes) is in the staging area's part it lends "
                   "(stage_mem.h STAGE_MEM, app_kit.c)" % (name, sym, a, size))
    return bad


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("nm")
    ap.add_argument("header")
    ap.add_argument("app_elf", nargs="?")
    ap.add_argument("boot_bin", nargs="?")
    ap.add_argument("--app", action="append", default=[])
    ap.add_argument("--margin", type=int, default=0)
    a = ap.parse_args(argv)
    h = header(a.header)
    if not a.app_elf:
        if not a.app:
            ap.error("APP_ELF and BOOT_BIN, or --app ELF")
        bad = []
        for elf in a.app:
            bad += check_app(h, symbols(a.nm, elf), os.path.basename(elf))
            print("stage_mem: %s: nothing of its own in %08x..%08x, the part it lends"
                  % (os.path.basename(elf), h["STAGE_MEM_START"], h["STAGE_MEM_END"])
                  if not bad else "stage_mem: %s checked" % os.path.basename(elf))
        for b in bad:
            print("stage_mem: FAILED: " + b)
        return 1 if bad else 0
    if not a.boot_bin:
        ap.error("APP_ELF and BOOT_BIN")
    syms = symbols(a.nm, a.app_elf)
    bad, held = check_app_bin(h, syms)
    room = named(syms, "__stage_room")
    boot_size = os.path.getsize(a.boot_bin)
    bad += check_boot(h, room, boot_size)
    for elf in a.app:
        bad += check_app(h, symbols(a.nm, elf), os.path.basename(elf))
    lo, hi = named(syms, "__stagemem_start"), named(syms, "__stagemem_end")
    if lo is not None and hi is not None:
        print("stage_mem: .stagemem %08x..%08x, %d of %d bytes: %s" % (
            lo, hi, hi - lo, h["STAGE_MEM_END"] - h["STAGE_MEM_START"],
            ", ".join("%s %d" % (n, s) for _, s, n in sorted(held)) or "empty"))
    print("stage_mem: put and restart.c in %08x..%08x (%s bytes); BOOT.BIN %d bytes, at most %d"
          % (h["STAGE_USB_START"], h["STAGE_USB_START"] + (room or 0), room, boot_size,
             min(h["BOOT_FILE_MAX"], room or h["BOOT_FILE_MAX"])))
    used, table = named(syms, "__bss_used"), named(syms, "__mmu_table")
    if used is not None and table is not None:
        free = table - used
        left = free - h["APP_USB_RESERVE"]
        print("stage_mem: RAM free %d bytes; %d after USB's budget of %d (stage_mem.h "
              "APP_USB_RESERVE)%s" % (free, left, h["APP_USB_RESERVE"],
                                      "; under the %d floor once it is used" % a.margin
                                      if a.margin and left < a.margin else ""))
    for b in bad:
        print("stage_mem: FAILED: " + b)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
