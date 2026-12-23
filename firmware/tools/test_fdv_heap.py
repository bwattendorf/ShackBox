#!/usr/bin/env python3
"""FreeDV's heap (#107, 2026-12-23 review): codec2's allocations come from
the FreeRTOS heap, where a failed pvPortMalloc stops the program (the
malloc-failed hook), and fdv.c tried freedv_open every batch after a
failure. modes/fdv.c and fdv_port.c need codec2 (no host build), so this
reads the source: in fdv_port.c every pvPortMalloc is behind heap_room()
in malloc() and calloc/codec2_* go through malloc(); in fdv.c's modem()
freedv_open is called only after fdv_gate_due() and
heap_room(FDV_OPEN_ROOM), and each failure calls fdv_gate_failed()
(tests/test_fdv_gate.c tests the gate). Exit 1 on a failed check."""
import re
import sys
from pathlib import Path

root = Path(__file__).resolve().parent.parent / "src"
checks = failed = 0


def ok(c, what):
    global checks, failed
    checks += 1
    if not c:
        failed += 1
        print("FAIL: " + what)


def strip_comments(s):
    s = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), s, flags=re.S)
    return re.sub(r"//[^\n]*", "", s)


def body(s, name):
    m = re.search(r"^[^\n;]*\b" + name + r"\s*\([^)]*\)\s*\{(.*?)\n\}", s, flags=re.S | re.M)
    return m.group(1) if m else None


port = strip_comments((root / "modes/fdv_port.c").read_text(errors="replace"))
mal = body(port, "malloc")
ok(mal is not None, "fdv_port.c malloc found")
if mal:
    ok(re.search(r"heap_room\s*\(\s*n\s*\)", mal) is not None and
       mal.find("heap_room") < mal.find("pvPortMalloc"), "malloc: heap_room(n) before pvPortMalloc")
ok(len(re.findall(r"pvPortMalloc\s*\(", port)) == 1, "fdv_port.c: pvPortMalloc only in malloc")
for f in ("calloc", "codec2_malloc", "codec2_calloc"):
    b = body(port, f)
    ok(b is not None and re.search(r"\b(malloc|calloc)\s*\(", b) is not None, "%s goes through malloc" % f)

fdv = strip_comments((root / "modes/fdv.c").read_text(errors="replace"))
mod = body(fdv, "modem")
ok(mod is not None, "fdv.c modem found")
if mod:
    o = mod.find("freedv_open")
    ok(o > 0, "modem: freedv_open there")
    d = mod.find("fdv_gate_due")
    r = mod.find("heap_room(FDV_OPEN_ROOM)")
    ok(0 <= d < o, "modem: fdv_gate_due before freedv_open (no try every batch)")
    ok(0 <= r < o, "modem: heap_room(FDV_OPEN_ROOM) before freedv_open")
    ok(len(re.findall(r"fdv_stats\.open_fail\+\+", mod)) == len(re.findall(r"fdv_gate_failed\s*\(", mod)) >= 2,
       "modem: each failure (no room, open failed) starts the back-off")
    ok("fdv_gate_ok" in mod[o:], "modem: an open that worked clears the back-off")
ok(len(re.findall(r"\bfreedv_open\s*\(", fdv)) == 1, "fdv.c: freedv_open only in modem()")

print("test_fdv_heap: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
