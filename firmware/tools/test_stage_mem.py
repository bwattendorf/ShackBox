#!/usr/bin/env python3
"""tools/stage_mem.py: the staging area's parts (src/include/stage_mem.h)
checked against the board (board.h) and a program's symbols, as the build
checks APP.elf, BOOT.BIN and the apps: a map as it should be passes; the
parts out of step with the board, APP.BIN's room for put not USB's window, its buffers in USB's window or outside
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
B = stage_mem.board(SRC / "board" / "ic705" / "board.h")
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
    """the parts as the board and the MMU have them (relations, not the
    numbers chosen): the real header and board pass; each relation broken
    on its own is refused; the whole map moved together passes"""
    ok(stage_mem.check_layout(H, B) == [], "stage_mem.h in step with board.h: %s"
       % stage_mem.check_layout(H, B))
    ok(H["BOOT_FILE_MAX"] == H["STAGE_USB_SIZE"], "BOOT.BIN at most USB's window")

    def moved(**kw):
        h = dict(H)
        h.update(kw)
        h["STAGE_USB_SIZE"] = h["STAGE_USB_END"] - h["STAGE_USB_START"]
        return stage_mem.check_layout(h, B)

    def one(bad, words, what):
        ok(len(bad) == 1 and words in bad[0], "%s refused: %s" % (what, bad))

    one(moved(STAGE_USB_START=B["RAM_STAGE"] + 0x10000), "RAM_STAGE", "USB's window not at RAM_STAGE")
    one(moved(STAGE_USB_END=H["STAGE_USB_END"] - 0x10000), "uncached megabyte",
        "USB's window short of the uncached megabyte's end")
    bad = moved(STAGE_USB_END=H["STAGE_USB_END"] + 0x10000)
    ok(any("uncached megabyte" in x for x in bad) and any("cached megabyte" in x for x in bad),
       "USB's window into the cached megabyte refused: %s" % bad)
    one(moved(STAGE_MEM_START=H["STAGE_USB_END"] - 0x10000), "cached megabyte", "STAGE_MEM in USB's window")
    one(moved(STAGE_MEM_END=B["RAM_TRAMP"] + 0x10), "RAM_TRAMP", "STAGE_MEM into the copy loop")
    one(moved(STAGE_MEM_END=B["RAM_TRAMP"] - 0x10000), "RAM_TRAMP", "STAGE_MEM short of the copy loop")
    in_fb = B["RAM_FB"] + 0x10000
    bad = stage_mem.check_layout(dict(H, STAGE_USB_START=in_fb, STAGE_USB_SIZE=H["STAGE_USB_END"] - in_fb),
                                 dict(B, RAM_STAGE=in_fb))
    ok(len(bad) == 1 and "frame buffer" in bad[0], "USB's window in the frame buffer refused: %s" % bad)
    b2 = dict(B, RAM_STAGE=B["RAM_STAGE"] + 0x8000)
    bad = stage_mem.check_layout(dict(H, STAGE_USB_START=b2["RAM_STAGE"],
                                      STAGE_USB_SIZE=H["STAGE_USB_END"] - b2["RAM_STAGE"]), b2)
    ok(any("64 KB clusters" in x for x in bad), "a window of part clusters refused: %s" % bad)
    # the board's frame buffer and staging area a megabyte up, the parts with them: passes
    up = dict(B, RAM_FB=B["RAM_FB"] + 0x100000, RAM_STAGE=B["RAM_STAGE"] + 0x100000,
              RAM_TRAMP=B["RAM_TRAMP"] + 0x100000)
    hu = {k: (v + 0x100000 if k.startswith("STAGE_") and not k.endswith("SIZE") else v) for k, v in H.items()}
    ok(stage_mem.check_layout(hu, up) == [], "the map moved together passes: %s"
       % stage_mem.check_layout(hu, up))

    # USB's budget: within the RAM free over the floor, or said (not refused yet)
    syms = app_bin()
    free, left, under = stage_mem.ram_free(H, syms, 32768)
    ok(free == 0x206FC000 - 0x206F38C0 and left == free - H["APP_USB_RESERVE"],
       "RAM free and after the budget")
    ok(under == (left < 32768), "under the floor said when it is")
    ok(stage_mem.ram_free(H, [(0x20000000, None, "__bss_used"), (0x20800000, None, "__mmu_table")],
                          32768)[2] is False, "plenty free: not under")
    ok(stage_mem.ram_free(H, [], 32768) is None, "no marks: nothing said")
    with tempfile.TemporaryDirectory() as d:
        p = Path(d) / "h.h"
        p.write_text("#define STAGE_USB_START  (RAM_STAGE)\n")
        for f in (stage_mem.header, stage_mem.board):
            try:
                f(p)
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


# `objdump -h -w` of an APP.elf as built (made up, the columns as objdump writes them)
TABLE = """
build/app/APP.elf:     file format elf32-littlearm

Sections:
Idx Name          Size      VMA       LMA       File off  Algn  Flags
  0 .text         0012f3a0  20100000  20100000  00010000  2**6  CONTENTS, ALLOC, LOAD, READONLY, CODE
  1 .data         00004a10  2022f3a0  2022f3a0  0013f3a0  2**3  CONTENTS, ALLOC, LOAD, DATA
  2 .bss          004c4520  20233dc0  20233dc0  00143db0  2**6  ALLOC
  3 .midbss       00007c00  209c0400  209c0400  00143db0  2**3  ALLOC
  4 .stagemem     000c0000  20900000  20900000  00143db0  2**3  ALLOC
  5 .highram      00017000  209d1000  209d1000  00143db0  2**2  ALLOC
  6 .ARM.attributes 00000039  00000000  00000000  00143db0  2**0  CONTENTS, READONLY
  7 .debug_info   00123456  00000000  00000000  00143de9  2**0  CONTENTS, READONLY, DEBUGGING, OCTETS
"""
LO, HI = 0x20900000, 0x209C0000


def table(*more, stagemem="  4 .stagemem     000c0000  20900000  20900000  00143db0  2**3  ALLOC"):
    lines = [x if not x.startswith("  4 .stagemem") else stagemem for x in TABLE.splitlines()]
    return stage_mem.parse_sections("\n".join(lines + list(more)))


def test_sections():
    secs = table()
    ok([s[0] for s in secs][:6] == [".text", ".data", ".bss", ".midbss", ".stagemem", ".highram"],
       "objdump's table read: %s" % [s[0] for s in secs])
    ok(secs[4][1:3] == (0x20900000, 0xC0000) and secs[4][3] == {"ALLOC"}, ".stagemem's address, size, flags")
    ok(stage_mem.check_sections(H, secs, LO, HI) == [], "APP.BIN as built passes: %s"
       % stage_mem.check_sections(H, secs, LO, HI))
    # a section without a symbol in USB's window: refused
    bad = stage_mem.check_sections(H, table("  8 .usbpkt       00000100  20850000  20850000  00143db0  2**2  ALLOC"),
                                   LO, HI)
    ok(len(bad) == 1 and ".usbpkt" in bad[0] and "USB's window" in bad[0], "a section in USB's window: %s" % bad)
    # one running into the window from below (the frame buffer's tail)
    bad = stage_mem.check_sections(H, table("  8 .fbtail       00000200  2083ff00  2083ff00  00143db0  2**2  ALLOC"),
                                   LO, HI)
    ok(len(bad) == 1 and "USB's window" in bad[0], "a section into USB's window: %s" % bad)
    # past .stagemem's end mark (start.S clears to it only)
    bad = stage_mem.check_sections(H, table(), LO, 0x209A0000)
    ok(len(bad) == 1 and ".stagemem" in bad[0] and "outside .stagemem" in bad[0],
       ".stagemem past its end mark: %s" % bad)
    bad = stage_mem.check_sections(H, table("  8 .loose        00000100  209b0000  209b0000  00143db0  2**2  ALLOC"),
                                   LO, 0x209A0000)
    ok(any(".loose" in b for b in bad), "a section past .stagemem: %s" % bad)
    # .stagemem loaded (in the file): refused
    bad = stage_mem.check_sections(H, table(stagemem="  4 .stagemem     000c0000  20900000  20900000  00143db0  "
                                                     "2**3  CONTENTS, ALLOC, LOAD, DATA"), LO, HI)
    ok(len(bad) == 1 and "NOLOAD" in bad[0], ".stagemem loaded: %s" % bad)
    # not in memory (debug), the hand-over and past: not its business
    ok(stage_mem.check_sections(H, table("  8 .debug_line   00100000  20850000  20850000  00143db0  2**0  "
                                         "CONTENTS, READONLY, DEBUGGING"), LO, HI) == [],
       "a section not in memory passes")
    # an app: nothing in STAGE_MEM; its own .bss below, USB's window its to use
    app = stage_mem.parse_sections("""
  0 .text         00100000  20010400  20010400  00010000  2**6  CONTENTS, ALLOC, LOAD, READONLY, CODE
  1 .bss          00200000  20200000  20200000  00110000  2**6  ALLOC
  2 .usb          00010000  20840000  20840000  00110000  2**6  ALLOC
""")
    ok(stage_mem.check_sections(H, app, 0, 0, "XARA.elf") == [], "an app as built passes")
    bad = stage_mem.check_sections(H, app + stage_mem.parse_sections(
        "  3 .heapx        00001000  20950000  20950000  00110000  2**2  ALLOC"), 0, 0, "X.elf")
    ok(len(bad) == 1 and "it lends" in bad[0] and ".heapx" in bad[0], "an app's section in what it lends: %s" % bad)
    ok(stage_mem.objdump_for("/opt/arm/bin/arm-none-eabi-nm") == "/opt/arm/bin/arm-none-eabi-objdump",
       "objdump next to nm")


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


def test_launch():
    """the launch block (relations to the board, not its address): free in a
    program as built; lent, not kept, used or moved into the stacks: refused"""
    lo, size = B["RAM_LAUNCH"], B["RAM_LAUNCH_SIZE"]
    good = [(lo, None, "__kit_high_end"), (lo - 0x100, 0x100, "ring"), (lo + size, 4, "after")]
    ok(stage_mem.check_launch(B, good, [], "X.elf") == [], "a program that keeps off it passes")
    ok(stage_mem.check_launch(B, [(lo + size, None, "__kept_end")], [], "APP.BIN") == [], "kept from load passes")

    def one(syms, secs, words, b=B):
        bad = stage_mem.check_launch(b, syms, secs, "X.elf")
        ok(len(bad) == 1 and words in bad[0], "%s refused: %s" % (words, bad))

    one([(lo + 1, None, "__kit_high_end")], [], "lends")
    one([(lo, None, "__kept_end")], [], "from \"load\"")
    one([(lo + 8, 4, "own")], [], "own at")
    one([], [(".highram", lo - 8, 16, {"ALLOC"})], "section .highram")
    one([], [], "between the log and the stacks", dict(B, RAM_LAUNCH=B["RAM_STACK"] - size + 4))


def test_rules():
    """every app src/Makefile builds (APPS) has the check on its own ELF
    in its image rule, as XARA.BIN's"""
    import re
    mk = (SRC / "Makefile").read_text()
    m = re.search(r"^APPS\s*:=\s*(.*)$", mk, re.M)
    apps = re.findall(r"apps/(\w+)\.BIN", m.group(1)) if m else []
    ok(len(apps) >= 1, "src/Makefile's APPS read")
    for a in apps:
        rule = re.search(r"\$\(eval \$\(call image,apps/%s\.BIN,(.*?)--app %s " % (a, a), mk, re.S)
        ok(rule is not None and ("stage_mem.py $(NM) $(STAGE_MEM_H) --app $(OUT)/apps/%s.elf" % a) in rule.group(1),
           "%s.BIN's rule checks %s.elf with stage_mem.py --app" % (a, a))


test_header()
test_launch()
test_app_bin()
test_sections()
test_boot()
test_apps()
test_rules()
print(f"test_stage_mem.py: {checks} checks, {failed} failed")
sys.exit(1 if failed else 0)
