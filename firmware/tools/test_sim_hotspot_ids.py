#!/usr/bin/env python3
"""MENU > DV GW > SETUP > LINKS > IDs (issue #291) in the simulator
(sim/scripts/hotspot_ids.txt), on cards of made-up people: MAKE turns the
card's USER.CSV into IDS.BIN, the page says how many and the list's date, an
ID is found without a restart, no name is in the log; a file that is no such
list, and none at all, are said and make nothing; EXIT goes back to LINKS.

    make -C src sim && python3 tools/test_sim_hotspot_ids.py [OUT_DIR]
"""
import os
import pathlib
import re
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src/build/sim/shackbox-sim"
SCRIPT = REPO / "sim/scripts/hotspot_ids.txt"
HEAD = "RADIO_ID,CALLSIGN,FIRST_NAME,LAST_NAME,CITY,STATE,COUNTRY\n"
GOOD = HEAD + "".join("%d,N0C%c%c,Madeup,Lastname,Town%d,Nowhere,United States\n" % (3999001 + i, 65 + i // 26 % 26, 65 + i % 26, i % 9)
                      for i in range(600))
checks = failed = 0


def ok(good, what):
    global checks, failed
    checks += 1
    if not good:
        failed += 1
        print("  FAIL", what)


def run(name, csv, tmp, top):
    """the page's texts before MAKE, after it and after EXIT; all that was said; IDS.BIN there"""
    out = top / name
    out.mkdir(parents=True, exist_ok=True)
    card, img = tmp / name / "card", tmp / name / "card.img"
    (card / "SHACKBOX/CONFIG").mkdir(parents=True)
    if csv is not None:
        (card / "SHACKBOX/CONFIG/USER.CSV").write_text(csv)
    r = subprocess.run([SIM, "-v", "-c", card, "-o", out, SCRIPT], capture_output=True, text=True, timeout=120,
                       env={**os.environ, "SIM_CARD_IMG": str(img)})
    ok(r.returncode == 0, name + ": the simulator ran: " + r.stderr[-300:])
    said = r.stdout + r.stderr
    got = subprocess.run(["mdir", "-b", "-i", img, "::SHACKBOX/CONFIG"], capture_output=True, text=True,
                         env={**os.environ, "MTOOLS_SKIP_CHECK": "1"}).stdout
    parts, now = {"before": [], "after": [], "links": []}, None
    for line in r.stderr.splitlines() if "text: " in r.stderr else r.stdout.splitlines():
        if line.strip() in parts:
            now = line.strip()
        m = re.match(r'text: "(.*)"$', line)
        if m and now:
            parts[now].append(m[1])
    # ("text:" is one not cut off; the cut ones said are the DV GW page's, under this one)
    for what in ("before", "after"):
        ok("Call signs by DMR ID" in parts[what] and any("USER.CSV, then MAKE." in x for x in parts[what]),
           "%s, %s: the texts are whole: %s" % (name, what, parts[what]))
    return parts, said, got


with tempfile.TemporaryDirectory() as t:
    tmp = pathlib.Path(t)
    top = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else tmp / "out"
    p, said, files = run("good", GOOD, tmp, top)
    ok("None yet" in p["before"] and "MAKE" in p["before"], "before: %s" % p["before"])
    ok(any(re.match(r"600 calls, list of 20\d\d-\d\d-\d\d$", x) for x in p["after"]), "after: %s" % p["after"])
    ok("3999001: N0CAA, Madeup, Town0, Nowhere, United States" in said, "ids 3999001")
    ok("IDS.BIN" in files and ".TMP" not in files, "the card: " + files)
    ok("Lastname" not in said and said.count("Madeup") == 1, "no name said but the one asked for")
    ok("MAKE" not in p["links"] and p["links"], "EXIT: back to LINKS: %s" % p["links"])
    p, said, files = run("other", "<html>Checking your browser</html>\n", tmp, top)
    ok("USER.CSV: not RadioID's user.csv" in p["after"] and "None yet" in p["after"], "another file: %s" % p["after"])
    ok("IDS.BIN" not in files, "nothing made of it")
    p, said, files = run("none", None, tmp, top)
    ok("USER.CSV: not on the card" in p["after"], "no file: %s" % p["after"])
print("test_sim_hotspot_ids: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
