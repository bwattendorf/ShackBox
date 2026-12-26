#!/usr/bin/env python3
"""Host test of tools/app_room.py: the room an app leaves to lend, on a
made-up nm: --need as bytes and as the source's own #defines added up,
--no-gap, and one byte short.

    python3 tools/test_app_room.py

Prints "test_app_room: N checks, M failed".
"""
import contextlib
import io
import os
import re
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import app_room as R  # noqa: E402

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def run(*argv):
    out = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
        try:
            status = R.main([str(a) for a in argv])
        except SystemExit as e:
            status = e.code
    return status, out.getvalue()


def main():
    free = 0x20700000 - 0x20300000
    gap = R.GAP[1] - R.GAP[0]
    rest = R.RAM_TRAMP - R.STAGE_CACHED + R.HIGH[1] - R.HIGH[0]
    with tempfile.TemporaryDirectory() as d:
        nm = Path(d) / "nm"
        nm.write_text("#!/bin/sh\ncat <<X\n20010400 T __image_start\n202ff000 B __bss_end\n"
                      "20300000 B __kit_free_start\n20700000 B __kit_free_end\nX\n")
        os.chmod(nm, 0o755)
        for more, room in (((), free + gap + rest), (("--no-gap",), free + rest)):
            ok(run(nm, "x.elf", "--need", room, *more)[0] == 0, "just enough: passes %s" % (more,))
            status, out = run(nm, "x.elf", "--need", room + 1, *more)
            ok(status == 1 and "1 bytes short" in out, "one byte short: fails %s (%s)" % (more, out))
        h = Path(d) / "a.h"
        h.write_text("#define ONE 4000000u /* a */\n#define TWO (2u * 512u)\n")
        ok(R.need_of("%s:ONE+%s:TWO+76" % (h, h)) == 4001100, "--need FILE:NAME+FILE:NAME+BYTES")
        status, out = run(nm, "x.elf", "--need", "%s:ONE+%s:NONE" % (h, h))
        ok(status not in (0, 1) and "NONE" in str(status) + out, "a name that is not there: said (%s)" % status)

    # JS8.BIN: the receiver's biggest need and the dictionary, by the app's own numbers
    src = Path(__file__).resolve().parents[1] / "src"
    rule = re.search(r"apps/JS8\.elf --need (\S+) (--no-gap)?", (src / "Makefile").read_text())
    ok(rule and rule.group(2), "JS8's rule counts no room after BOOT.BIN: an app may not get it")
    cwd = os.getcwd()
    os.chdir(src)
    try:
        need = R.need_of(rule.group(1)) if rule else 0
        parts = [R.need_of("app/js8_rx.h:JS8_RX_MOST"), R.need_of("app/js8_dict.h:JS8_DICT_BYTES"),
                 R.need_of("app/js8_dict.h:JS8_DICT_EDGES")]
    finally:
        os.chdir(cwd)
    ok(need == sum(parts) and parts[1] == 3748919, "JS8's need: %s = %d" % (" + ".join(map(str, parts)), need))
    print("test_app_room: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
