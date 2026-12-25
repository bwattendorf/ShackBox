#!/usr/bin/env python3
"""The staging area's parts (src/include/stage_mem.h) against the board
and the programs built, each build; fails the build on any of:

  - the parts out of step with the board (board.h): USB's window not
    starting the staging area (RAM_STAGE) after the frame buffer, or not
    ending with the frame buffer's uncached megabyte (lib/mmu.c); STAGE_MEM
    not after it in the cached megabyte, or not ending at the copy loop
    (RAM_TRAMP); USB's window not whole 64 KB clusters (put's pieces);
  - APP.BIN's room for put (__stage_room) not exactly USB's window
    (STAGE_USB_START..STAGE_USB_END), or running into its buffers;
  - APP.BIN's .stagemem (__stagemem_start..__stagemem_end) outside
    STAGE_MEM, or anything else of APP.BIN's in the staging area (in USB's
    window, or past .stagemem, where start.S would not clear it): its
    symbols, and its sections' addresses (objdump -h), so that an input
    section without a symbol is seen too; .stagemem not NOLOAD;
  - BOOT.BIN's file bigger than BOOT_FILE_MAX (restart.c reads it into
    USB's window before the copy loop starts it: remote/card.c load_boot)
    or than APP.BIN's room (put holds it whole there);
  - the launch block (board.h RAM_LAUNCH, lib/launch.h) not in the free RAM
    between APP.BIN's .highram, which an app lends (__kit_high_end), and the
    stacks, not kept from "load" by APP.BIN (__kept_end), or with anything
    of a program's own in it;
  - an app (--app) with anything of its own in STAGE_MEM, the part it lends
    to its heap (apps/kit/app_kit.c), symbol or section, or a room that is
    not all of the staging area.

OBJDUMP is NM's own (arm-none-eabi-nm: arm-none-eabi-objdump) unless
--objdump says.

It prints what .stagemem holds and the RAM APP.BIN has free below its MMU
table with and without USB's budget (APP_USB_RESERVE), and says so when
the budget would take it under the floor (--margin, RAM_MARGIN): not a
failure until USB uses the budget.

    stage_mem.py NM HEADER APP_ELF BOOT_BIN [--margin N] [--board BOARD_H]   (APP.BIN's build)
    stage_mem.py NM HEADER --app ELF... [--board BOARD_H]                     (an app's)

BOARD_H is board/ic705/board.h next to HEADER's include/ unless given.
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


BOARD_NAMES = ("RAM_FB", "RAM_STAGE", "RAM_TRAMP", "LCD_W", "LCD_H", "RAM_LAUNCH", "RAM_LAUNCH_SIZE", "RAM_LOG",
               "LOG_SIZE", "RAM_STACK")
CLUSTER_MAX = 0x10000                   # the biggest FAT cluster put writes (fat.c write_chain)
MB = 0x100000                           # the MMU's section (lib/mmu.c)


def board(path):
    """the numbers board.h writes out that the parts depend on"""
    text = open(path).read()
    found = {}
    for name in BOARD_NAMES:
        m = re.search(r"^#define\s+%s\s+(0x[0-9A-Fa-f]+|\d+)[uUlL]*\b" % name, text, re.M)
        if not m:
            raise ValueError("%s: no plain number for %s" % (path, name))
        found[name] = int(m.group(1), 0)
    return found


def check_layout(h, b):
    """the parts against the board: [] if in step"""
    bad = []
    fb_end = b["RAM_FB"] + b["LCD_W"] * b["LCD_H"] * 2
    uncached_end = (b["RAM_FB"] & ~(MB - 1)) + MB
    if h["STAGE_USB_START"] != b["RAM_STAGE"]:
        bad.append("USB's window starts at %08x, not the staging area's start (board.h RAM_STAGE %08x)"
                   % (h["STAGE_USB_START"], b["RAM_STAGE"]))
    if h["STAGE_USB_START"] < fb_end:
        bad.append("USB's window at %08x is in the frame buffer (to %08x)" % (h["STAGE_USB_START"], fb_end))
    if h["STAGE_USB_END"] != uncached_end:
        bad.append("USB's window ends at %08x, not where the frame buffer's uncached megabyte ends "
                   "(%08x, lib/mmu.c)" % (h["STAGE_USB_END"], uncached_end))
    if h["STAGE_MEM_START"] < h["STAGE_USB_END"] or h["STAGE_MEM_START"] < uncached_end:
        bad.append("STAGE_MEM at %08x is not after USB's window, in the cached megabyte"
                   % h["STAGE_MEM_START"])
    if h["STAGE_MEM_END"] != b["RAM_TRAMP"]:
        bad.append("STAGE_MEM ends at %08x, not at the copy loop (board.h RAM_TRAMP %08x)"
                   % (h["STAGE_MEM_END"], b["RAM_TRAMP"]))
    if h["STAGE_MEM_END"] <= h["STAGE_MEM_START"]:
        bad.append("STAGE_MEM %08x..%08x is empty" % (h["STAGE_MEM_START"], h["STAGE_MEM_END"]))
    if h["STAGE_USB_SIZE"] <= 0 or h["STAGE_USB_SIZE"] % CLUSTER_MAX:
        bad.append("USB's window, put's piece, is %d bytes: not whole 64 KB clusters (fat.c write_chain)"
                   % h["STAGE_USB_SIZE"])
    return bad


def check_launch(b, syms, secs, who):
    """the launch block kept free of @who's symbols and sections, below the
    stacks, after what is lent or loaded over"""
    bad = []
    lo, hi = b["RAM_LAUNCH"], b["RAM_LAUNCH"] + b["RAM_LAUNCH_SIZE"]
    if lo < b["RAM_LOG"] + b["LOG_SIZE"] or hi > b["RAM_STACK"]:
        bad.append("the launch block %08x..%08x is not between the log and the stacks (board.h)" % (lo, hi))
    lent, kept = named(syms, "__kit_high_end"), named(syms, "__kept_end")
    if lent is not None and lent > lo:
        bad.append("%s lends its high RAM up to %08x, into the launch block" % (who, lent))
    if kept and kept < hi:
        bad.append('%s keeps from "load" only up to %08x, not the launch block (to %08x)' % (who, kept, hi))
    for a, size, name in syms:
        if size and touches(a, size, lo, hi):
            bad.append("%s: %s at %08x (%d bytes) is in the launch block" % (who, name, a, size))
    for name, a, size, flags in secs:
        if "ALLOC" in flags and size and touches(a, size, lo, hi):
            bad.append("%s: section %s at %08x is in the launch block" % (who, name, a))
    return bad


def ram_free(h, syms, margin):
    """(free, free after USB's budget, under the floor) below APP.BIN's MMU
    table, or None without the marks"""
    used, table = named(syms, "__bss_used"), named(syms, "__mmu_table")
    if used is None or table is None:
        return None
    free = table - used
    left = free - h["APP_USB_RESERVE"]
    return free, left, bool(margin) and left < margin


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


def objdump_for(nm):
    return nm[:-2] + "objdump" if nm.endswith("nm") else "objdump"


SECTION = re.compile(r"^\s*\d+\s+(\S+)\s+([0-9a-fA-F]+)\s+([0-9a-fA-F]+)\s+[0-9a-fA-F]+\s+[0-9a-fA-F]+"
                     r"\s+2\*\*\d+\s*(.*)$")


def parse_sections(text):
    """[(name, address, size, flags)] of `objdump -h -w`'s table"""
    secs = []
    for line in text.splitlines():
        m = SECTION.match(line)
        if m:
            secs.append((m.group(1), int(m.group(3), 16), int(m.group(2), 16),
                         {f.strip() for f in m.group(4).split(",") if f.strip()}))
    return secs


def sections(objdump, elf):
    return parse_sections(subprocess.run([objdump, "-h", "-w", elf], check=True,
                                         capture_output=True, text=True).stdout)


def check_sections(h, secs, lo, hi, app=None):
    """the sections in memory (ALLOC) against the parts: APP.BIN's (@app
    None) only .stagemem in the staging area, within @lo..@hi, NOLOAD; an
    app's none in STAGE_MEM"""
    bad = []
    if app is None:
        span, who = (h["STAGE_USB_START"], h["STAGE_MEM_END"]), "APP.BIN's"
    else:
        span, who = (h["STAGE_MEM_START"], h["STAGE_MEM_END"]), app + ": its"
    for name, a, size, flags in secs:
        if "ALLOC" not in flags or not size or not touches(a, size, *span):
            continue
        if app is None and name == ".stagemem" and hi > lo and h["STAGE_MEM_START"] <= a and a + size <= hi:
            if "LOAD" in flags or "CONTENTS" in flags:
                bad.append("APP.BIN's .stagemem is loaded (in the file): it must be NOLOAD (rtos/app.ld)")
            continue
        if app is not None:
            where = "the staging area's part it lends (stage_mem.h STAGE_MEM, app_kit.c)"
        elif a < h["STAGE_USB_END"]:
            where = "USB's window"
        else:
            where = "the staging area outside .stagemem"
        bad.append("%s section %s at %08x (%d bytes) is in %s" % (who, name, a, size, where))
    return bad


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
        bad.append("APP.BIN's room for put is %d bytes, not USB's window's %d "
                   "(stage_mem.h, rtos/app.ld __stage_room)" % (room, h["STAGE_USB_SIZE"]))
    if lo is None or hi is None:
        bad.append("APP.elf has no __stagemem_start/__stagemem_end (rtos/app.ld .stagemem)")
        return bad, []
    if hi < lo or (hi > lo and not (h["STAGE_MEM_START"] <= lo and hi <= h["STAGE_MEM_END"])):
        bad.append("APP.BIN's .stagemem %08x..%08x is outside STAGE_MEM %08x..%08x"
                   % (lo, hi, h["STAGE_MEM_START"], h["STAGE_MEM_END"]))
    if room is not None and hi > lo and h["STAGE_USB_START"] + room > lo:
        bad.append("APP.BIN's room for put (to %08x) runs into its .stagemem at %08x"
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
        bad.append("BOOT.BIN is %d bytes, more than APP.BIN's room %d for it (put)"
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
    ap.add_argument("--board")
    ap.add_argument("--objdump")
    a = ap.parse_args(argv)
    od = a.objdump or objdump_for(a.nm)
    h = header(a.header)
    b = board(a.board or os.path.join(os.path.dirname(os.path.abspath(a.header)), os.pardir,
                                      "board", "ic705", "board.h"))
    layout = check_layout(h, b)
    if not a.app_elf:
        if not a.app:
            ap.error("APP_ELF and BOOT_BIN, or --app ELF")
        bad = list(layout)
        for elf in a.app:
            syms, secs = symbols(a.nm, elf), sections(od, elf)
            bad += check_app(h, syms, os.path.basename(elf))
            bad += check_sections(h, secs, 0, 0, os.path.basename(elf))
            bad += check_launch(b, syms, secs, os.path.basename(elf))
            print("stage_mem: %s: nothing of its own in %08x..%08x, the part it lends"
                  % (os.path.basename(elf), h["STAGE_MEM_START"], h["STAGE_MEM_END"])
                  if not bad else "stage_mem: %s checked" % os.path.basename(elf))
        for line in bad:
            print("stage_mem: FAILED: " + line)
        return 1 if bad else 0
    if not a.boot_bin:
        ap.error("APP_ELF and BOOT_BIN")
    syms = symbols(a.nm, a.app_elf)
    bad, held = check_app_bin(h, syms)
    bad = layout + bad
    lo, hi = named(syms, "__stagemem_start"), named(syms, "__stagemem_end")
    if lo is not None and hi is not None:
        bad += check_sections(h, sections(od, a.app_elf), lo, hi)
    bad += check_launch(b, syms, sections(od, a.app_elf), "APP.BIN")
    room = named(syms, "__stage_room")
    boot_size = os.path.getsize(a.boot_bin)
    bad += check_boot(h, room, boot_size)
    for elf in a.app:
        bad += check_app(h, symbols(a.nm, elf), os.path.basename(elf))
        bad += check_sections(h, sections(od, elf), 0, 0, os.path.basename(elf))
    if lo is not None and hi is not None:
        print("stage_mem: .stagemem %08x..%08x, %d of %d bytes: %s" % (
            lo, hi, hi - lo, h["STAGE_MEM_END"] - h["STAGE_MEM_START"],
            ", ".join("%s %d" % (n, s) for _, s, n in sorted(held)) or "empty"))
    print("stage_mem: put in %08x..%08x (%s bytes); BOOT.BIN %d bytes, at most %d"
          % (h["STAGE_USB_START"], h["STAGE_USB_START"] + (room or 0), room, boot_size,
             min(h["BOOT_FILE_MAX"], room or h["BOOT_FILE_MAX"])))
    rf = ram_free(h, syms, a.margin)
    if rf:
        free, left, under = rf
        print("stage_mem: RAM free %d bytes; %d after USB's budget of %d (stage_mem.h "
              "APP_USB_RESERVE)%s" % (free, left, h["APP_USB_RESERVE"],
                                      "; WARNING: under the %d floor once it is used" % a.margin
                                      if under else ""))
    for b in bad:
        print("stage_mem: FAILED: " + b)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
