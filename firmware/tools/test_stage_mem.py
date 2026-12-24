#!/usr/bin/env python3
"""tools/stage_mem.py: the staging area's parts (src/include/stage_mem.h)
checked against a program's symbols, as the build checks APP.elf, BOOT.BIN
and the apps: a map as it should be passes; APP.BIN's room for put and
restart.c not USB's window, its buffers in USB's window or outside
.stagemem, .stagemem outside STAGE_MEM, a BOOT.BIN too big for the room,
and an app with its own buffers in the part it lends are each refused.

    python3 tools/test_stage_mem.py

Prints "test_stage_mem.py: N checks, M failed" as the C tests do (src/Makefile).
"""
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import stage_mem  # noqa: E402

SRC = HERE.parent / "src"
checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


H = stage_mem.header(SRC / "include" / "stage_mem.h")
ROOM, ALL = 0x20900000 - 0x20840000, 0x209C0000 - 0x20840000


def app_bin(room=ROOM, lo=0x20900000, hi=0x209C0000, more=()):
    """APP.elf's symbols: FT8's ring and RECORD's in .stagemem, unless told"""
    syms = [(0x20100000, None, "__image_start"), (0x206F38C0, None, "__bss_used"),
            (0x206FC000, None, "__mmu_table"), (0x20200000, 0x1000, "radio_poll")]
    if room is not None:
        syms.append((room, None, "__stage_room"))
    if lo is not None:
        syms += [(lo, None, "__stagemem_start"), (hi, None, "__stagemem_end")]
    return syms + list(more)


RINGS = ((0x20900000, 0x80000, "ring"), (0x20980000, 0x40000, "ring_buf"))


def problems(syms):
    return stage_mem.check_app_bin(H, syms)[0]


def test_header():
    ok(H["STAGE_USB_START"] == 0x20840000 and H["STAGE_USB_END"] == 0x20900000,
       "USB's window 0x20840000..0x208FFFFF")
    ok(H["STAGE_MEM_START"] == 0x20900000 and H["STAGE_MEM_END"] == 0x209C0000,
       "STAGE_MEM 0x20900000..0x209BFFFF")
    ok(H["BOOT_FILE_MAX"] == ROOM, "BOOT.BIN at most USB's window")
    ok(H["APP_USB_RESERVE"] == 65536, "USB's budget 64 KB")
    with tempfile.TemporaryDirectory() as d:
        p = Path(d) / "h.h"
        p.write_text("#define STAGE_USB_START  (RAM_STAGE)\n")
        try:
            stage_mem.header(p)
            ok(False, "a header without plain numbers refused")
        except ValueError:
            ok(True, "")


def test_app_bin():
    bad, held = stage_mem.check_app_bin(H, app_bin(more=RINGS))
    ok(bad == [], "the map as it should be passes: %s" % bad)
    ok([n for _, _, n in held] == ["ring", "ring_buf"], "what .stagemem holds is listed")
    ok(problems(app_bin(lo=0, hi=0)) == [], "an empty .stagemem passes")

    bad = problems(app_bin(room=ALL, more=RINGS))
    ok(any("not USB's window" in b for b in bad), "the old 1.5 MB room refused")
    ok(any("runs into its .stagemem" in b for b in bad), "a room over the buffers refused")
    ok(any("no __stage_room" in b for b in problems(app_bin(room=None))), "no room said: refused")
    ok(any("no __stagemem" in b for b in problems(app_bin(lo=None))), "no .stagemem marks: refused")

    bad = problems(app_bin(more=RINGS + ((0x20850000, 0x100, "pkt"),)))
    ok(len(bad) == 1 and "USB's window" in bad[0], "a buffer in USB's window refused")
    bad = problems(app_bin(more=((0x2083FF00, 0x200, "fb_tail"),)))
    ok(len(bad) == 1 and "USB's window" in bad[0], "a buffer running into USB's window refused")
    bad = problems(app_bin(hi=0x209A0000, more=((0x20900000, 0x80000, "ring"),
                                                (0x209B0000, 0x100, "loose"))))
    ok(len(bad) == 1 and "outside .stagemem" in bad[0], "a buffer past .stagemem refused (not cleared)")
    bad = problems(app_bin(hi=0x209C0010, more=RINGS))
    ok(any("outside STAGE_MEM" in b for b in bad), ".stagemem into the copy loop refused")
    bad = problems(app_bin(lo=0x208F0000, more=RINGS))
    ok(any("outside STAGE_MEM" in b for b in bad), ".stagemem in USB's window refused")
    ok(problems(app_bin(more=RINGS + ((0x209C0200, 0x100, "handover"),))) == [],
       "past the staging area (the hand-over) not its business")


def test_boot():
    ok(stage_mem.check_boot(H, ROOM, 124048) == [], "BOOT.BIN as built (124 KB) passes")
    ok(stage_mem.check_boot(H, ROOM, ROOM) == [], "BOOT.BIN as big as the room passes")
    bad = stage_mem.check_boot(H, ROOM, ROOM + 1)
    ok(len(bad) == 1 and "BOOT_FILE_MAX" in bad[0], "BOOT.BIN one byte too big refused")
    bad = stage_mem.check_boot(H, 0x80000, 0x90000)
    ok(len(bad) == 1 and "room" in bad[0], "BOOT.BIN bigger than a smaller room refused")


def test_apps():
    good = [(0x20010400, None, "__image_start"), (ALL, None, "__stage_room"),
            (0x20840000, 0xC0000, "data"), (0x20700000, None, "__kit_free_end")]
    ok(stage_mem.check_app(H, good, "XARA.elf") == [], "an app as built passes")
    bad = stage_mem.check_app(H, good + [(0x20950000, 0x1000, "own")], "X.elf")
    ok(len(bad) == 1 and "it lends" in bad[0], "an app's buffer in the part it lends refused")
    bad = stage_mem.check_app(H, [(ROOM, None, "__stage_room")], "X.elf")
    ok(len(bad) == 1 and "not all of it" in bad[0], "an app with APP.BIN's room refused")


def test_sources():
    """the link scripts and start.S as stage_mem.h says: APP.BIN's
    .stagemem in STAGE_MEM and cleared before main(), as .bss is; an app's
    in its own .bss"""
    import re
    ld = (SRC / "rtos" / "app.ld").read_text()
    m = re.search(r"STAGEMEM \(rw\)\s*:\s*ORIGIN = (0x[0-9A-Fa-f]+), LENGTH = (0x[0-9A-Fa-f]+) - (0x[0-9A-Fa-f]+)", ld)
    ok(m is not None and int(m.group(1), 16) == H["STAGE_MEM_START"] == int(m.group(3), 16)
       and int(m.group(2), 16) == H["STAGE_MEM_END"], "rtos/app.ld STAGEMEM is STAGE_MEM")
    ok(re.search(r"\.stagemem \(NOLOAD\)\s*:\s*\{[^}]*__stagemem_start = \.;\s*\*\(\.stagemem\*\)[^}]*"
                 r"__stagemem_end = \.;[^}]*\}\s*> STAGEMEM", ld) is not None,
       "rtos/app.ld: .stagemem's marks around every .stagemem, in STAGEMEM (NOLOAD)")
    ok("__stage_room = ORIGIN(STAGEMEM) - 0x20840000;" in ld, "APP.BIN's room ends where .stagemem starts")
    ok("__stagemem_start = 0;" not in ld, "APP.BIN's marks are .stagemem's own")
    start = (SRC / "rtos" / "start.S").read_text()
    reset = start[start.index("reset:"):start.index("bl  main")]
    m = re.search(r"ldr r1, =__stagemem_start[^\n]*\n\s*ldr r2, =__stagemem_end[^\n]*\n(\d):\s*cmp r1, r2\n"
                  r"\s*strlo r3, \[r1\], #4\n\s*blo \1b", reset)
    ok(m is not None, "rtos/start.S clears __stagemem_start..__stagemem_end before main()")
    ok(m is not None and reset.index("mov r3, #0") < m.start(), "with r3 zero")
    kit = (SRC / "apps" / "kit" / "app.ld").read_text()
    bss = re.search(r"\.bss \(NOLOAD\)\s*:\s*\{(.*?)\}\s*> RAM", kit, re.S)
    ok(bss is not None and "*(.stagemem*)" in bss.group(1), "an app's .stagemem in its own .bss")
    ok("__stagemem_start = 0;" in kit and "__stagemem_end = 0;" in kit, "an app: start.S clears none")


test_header()
test_sources()
test_app_bin()
test_boot()
test_apps()
print(f"test_stage_mem.py: {checks} checks, {failed} failed")
sys.exit(1 if failed else 0)
