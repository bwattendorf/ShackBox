#!/usr/bin/env python3
"""tools/boot_gap.py: BOOT.BIN's end read from its start as the radio reads
it (src/rtos/boot_gap.c, whose host test src/tests/test_boot_gap.c uses the
same words), and the build check refusing a BOOT.BIN that reaches the
heap's part or no longer reads back.

    python3 tools/test_boot_gap.py

Prints "test_boot_gap.py: N checks, M failed" as the C tests do (src/Makefile).
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import boot_gap  # noqa: E402

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


# BOOT.BIN's first 13 words as built from boot/start.S (2026-12-18): ldr sp,
# ldr r1, ldr r2 from the literals at 0x28..0x30, the .bss loop, bl main, wfi
START = [0xE59FD020, 0xE59F1020, 0xE59F2020, 0xE3A03000, 0xE1510002, 0x34813004, 0x3AFFFFFC,
         0xEB0000F5, 0xE320F003, 0xEAFFFFFD, 0x20A00000, 0x2071A1E0, 0x207449F4]
END = 0x207449F4


def raw(words):
    return struct.pack("<%dI" % len(words), *words)


def changed(i, value):
    w = list(START)
    w[i] = value
    return raw(w)


def test_reads():
    ok(boot_gap.boot_end(raw(START)) == END, "BOOT.BIN's own start reads its __bss_end")
    ok(boot_gap.boot_end(raw(START) + bytes(4000)) == END, "the rest of the image does not matter")
    # literals further on: the offsets are followed, not assumed
    w = START[:10] + [0] * 6 + START[10:]
    w[0], w[1], w[2] = 0xE59FD038, 0xE59F1038, 0xE59F2038
    ok(boot_gap.boot_end(raw(w)) == END, "literals 0x18 bytes further on")


def test_refuses():
    ok(boot_gap.boot_end(b"") == 0, "nothing")
    ok(boot_gap.boot_end(raw(START[:12])) == 0, "cut before the third literal")
    ok(boot_gap.boot_end(changed(0, 0xE59FE020)) == 0, "the first load is not sp")
    ok(boot_gap.boot_end(changed(1, 0xE59F3020)) == 0, "the second load is not r1")
    ok(boot_gap.boot_end(changed(2, 0xE51F2020)) == 0, "the third load counts down (U clear)")
    ok(boot_gap.boot_end(changed(2, 0xE3A02000)) == 0, "the third is no load")
    ok(boot_gap.boot_end(changed(2, 0xE59F2022)) == 0, "a literal not word-aligned")
    ok(boot_gap.boot_end(changed(10, 0x209F0000)) == 0, "the stack not at the top of RAM")
    ok(boot_gap.boot_end(changed(11, 0x20700000)) == 0, ".bss starting at BOOT.BIN's first byte")
    ok(boot_gap.boot_end(changed(11, 0x2071A1E2)) == 0, ".bss start not word-aligned")
    ok(boot_gap.boot_end(changed(12, 0x2071A1DC)) == 0, ".bss ending before it starts")
    ok(boot_gap.boot_end(changed(12, 0x20800004)) == 0, ".bss ending in the frame buffer")
    ok(boot_gap.boot_end(changed(12, 0x20800000)) == 0x20800000, ".bss up to the frame buffer is BOOT.BIN's")


def test_check():
    app = {"__bootgap_start": 0x20750000, "__bootgap_end": 0x20800000}
    bad, line = boot_gap.check({"__bss_end": END}, raw(START), app)
    ok(bad == [], "today's BOOT.BIN and gap: " + "; ".join(bad))
    ok("720896 bytes at 0x20750000" in line and "46604 bytes before it" in line, line)

    at = changed(12, 0x20750000)
    ok(boot_gap.check({"__bss_end": 0x20750000}, at, app)[0] == [], "BOOT.BIN ending at the gap's start")
    past = changed(12, 0x20750004)
    bad = boot_gap.check({"__bss_end": 0x20750004}, past, app)[0]
    ok(len(bad) == 1 and "past the heap's part" in bad[0], "BOOT.BIN 4 bytes into the gap")

    bad = boot_gap.check({"__bss_end": END}, changed(0, 0), app)[0]
    ok(len(bad) == 1 and "reads back" in bad[0], "a start.S that no longer reads back")
    bad = boot_gap.check({"__bss_end": END + 4}, raw(START), app)[0]
    ok(len(bad) == 1 and "reads back" in bad[0], "an ELF and a raw image that disagree")

    for gap, what in (((0x20750000, 0x20800004), "into the frame buffer"),
                      ((0x206F0000, 0x20800000), "below BOOT.BIN's megabyte"),
                      ((0x20760000, 0x20750000), "ending before it starts")):
        bad = boot_gap.check({"__bss_end": END}, raw(START),
                             {"__bootgap_start": gap[0], "__bootgap_end": gap[1]})[0]
        ok(any("outside" in b for b in bad), "a gap " + what)


test_reads()
test_refuses()
test_check()
print(f"test_boot_gap.py: {checks} checks, {failed} failed")
sys.exit(1 if failed else 0)
