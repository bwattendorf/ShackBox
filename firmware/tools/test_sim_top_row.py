#!/usr/bin/env python3
"""The main screen's top row with RIT on and DUP- set (issue #269), in the
simulator (sim/scripts/top_row.txt): the amber offset and the white tags
before it are apart, and RIT alone keeps its long form.

    make -C src sim && python3 tools/test_sim_top_row.py [OUT_DIR]
"""
import pathlib
import subprocess
import sys
import tempfile

from test_sim_tx_freq import REPO, SIM, rows

ROW = (300, 27, 480, 44)        # the tags from ATT's place on: x0, y0, x1, y1
checks = failed = 0


def ok(good, what):
    global checks, failed
    checks += 1
    if not good:
        failed += 1
        print("  FAIL", what)


def ink(png):
    """the columns with amber ink, and those with white ink"""
    r, bpp = rows(png)
    amber, white = set(), set()
    for y in range(ROW[1], ROW[3]):
        for x in range(ROW[0], ROW[2]):
            c = r[y][x * bpp:x * bpp + 3]
            if c[0] > 180 and c[2] < 110:
                amber.add(x)
            elif min(c) > 150:
                white.add(x)
    return amber, white


with tempfile.TemporaryDirectory() as tmp:
    out = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else tmp + "/out")
    out.mkdir(parents=True, exist_ok=True)
    card = pathlib.Path(tmp) / "card"
    card.mkdir()
    r = subprocess.run([SIM, "-v", "-c", card, "-o", out, REPO / "sim/scripts/top_row.txt"], capture_output=True,
                       text=True, timeout=60)
    ok(r.returncode == 0, "the simulator ran: " + r.stderr[-300:])
    amber, white = ink(out / "rit_dup.png")
    ok(amber and white, "both the offset and DUP- are shown")
    # "Rd" before the figures is 9 px more than "R": room for it too
    ok(amber and white and min(amber) - max(white) >= 3 + 9, "apart: white ends at %s, amber begins at %s"
       % (max(white, default=0), min(amber, default=0)))
    alone, _ = ink(out / "rit.png")
    ok(alone and max(alone) - min(alone) > max(amber) - min(amber) + 10, "RIT alone: its long form")
print("test_sim_top_row: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
