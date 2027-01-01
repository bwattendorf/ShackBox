#!/usr/bin/env python3
"""MENU > DV GW > SAVED (issue #268) in the simulator
(sim/scripts/hotspot_saved.txt): two setups saved, the first taken again,
the second deleted with two touches; the card's HOTSETS.TXT has the one left
and no password; LINK, RELAY and RF TX stay off.

    make -C src sim && python3 tools/test_sim_hotspot_saved.py [OUT_DIR]
"""
import os
import pathlib
import re
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src/build/sim/shackbox-sim"
SCRIPT = REPO / "sim/scripts/hotspot_saved.txt"
BM, TGIF = "3102.master.brandmeister.network", "tgif.network"
checks = failed = 0


def ok(good, what):
    global checks, failed
    checks += 1
    if not good:
        failed += 1
        print("  FAIL", what)


with tempfile.TemporaryDirectory() as tmp:
    out = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else tmp + "/out")
    out.mkdir(parents=True, exist_ok=True)
    card, img = pathlib.Path(tmp) / "card", pathlib.Path(tmp) / "card.img"
    (card / "SHACKBOX/CONFIG").mkdir(parents=True)
    (card / "SHACKBOX/CONFIG/HOTSPOT.TXT").write_text("DMR_PASSWORD@%s=made-up-1\n" % BM)
    r = subprocess.run([SIM, "-v", "-c", card, "-o", out, SCRIPT], capture_output=True, text=True, timeout=120,
                       env={**os.environ, "SIM_CARD_IMG": str(img)})
    ok(r.returncode == 0, "the simulator ran: " + r.stderr[-300:])
    got = subprocess.run(["mtype", "-i", img, "::SHACKBOX/CONFIG/HOTSETS.TXT"], capture_output=True, text=True,
                         env={**os.environ, "MTOOLS_SKIP_CHECK": "1"}).stdout
    lines = [x for x in got.splitlines() if x and x[0] != "#"]
    ok(len(lines) == 1 and lines[0].startswith("Q|DMR|%s|" % BM), "HOTSETS.TXT: %r" % got)
    ok("made-up-1" not in got and "made-up-1" not in r.stdout + r.stderr, "no password in the file or the log")
    said = r.stderr
    ok(re.findall(r"^hotspot: LINK (\w+), \w+; .* via (\S+)", said, re.M) == [("off", TGIF), ("off", BM)],
       "the second's server, then the first's again, LINK off")
    ok(len(re.findall(r"^net -> RF: RF TX off, .* keyed 0,", said, re.M)) == 2, "RF TX off both times, nothing keyed")
    ok(not [x for x in said.splitlines() if x.startswith("fit: ")], "no text cut off or covered")
    for s in ("none", "one", "two", "back", "sure", "deleted"):
        ok((out / (s + ".png")).exists(), s + ".png")
print("test_sim_hotspot_saved: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
