#!/usr/bin/env python3
"""The MULTI popup's MONITOR switched ON and OFF by a touch, on the main
screen and from the FT8 page's PWR key, in the screen simulator (issue
#179: MONITOR's ON/OFF was only in SET > Voice Modes, so a touch on MONITOR
did nothing).

    python3 tools/test_sim_monitor.py [OUTDIR]

src/build/sim/shackbox-sim (make -C src sim) runs scripts on a card of
its own; after each, its "multi" says what was set:
  - main screen, USB: MONITOR touched: ON; again: OFF; RF POWER untouched;
  - FT8 page: PWR opens RF POWER and MONITOR; MULTI turns RF POWER, MONITOR
    touched is ON, MULTI then turns its level; the return key and the MULTI
    push close it and MULTI picks decodes again; Transmit stays OFF.
The shots stay in OUTDIR (default a temporary folder).
"""
import pathlib
import re
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src" / "build" / "sim" / "shackbox-sim"
FIELDS = ("rf", "on", "level", "transmit")

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def run(name, script, out):
    """@script on a card of its own: what the simulator's "multi" says after it"""
    with tempfile.TemporaryDirectory(prefix="sim_mon_") as d:
        card = pathlib.Path(d)
        (card / "IC-705").mkdir()
        f = card / "script.txt"
        f.write_text(script + "multi\n")
        r = subprocess.run([str(SIM), "-c", str(card), "-o", str(out), str(f)], capture_output=True, text=True,
                           errors="replace", timeout=300)
    said = re.search(r"^sim: multi rf (\d+) monitor (\d+) level (\d+) transmit (\d+)$", r.stderr, re.M)
    ok(r.returncode == 0 and said is not None, "%s: the script ran (%s)" % (name, r.stderr.strip()[-300:]))
    if "fit" in script:
        ok(re.search(r"^fit: 0 faults", r.stdout, re.M) is not None, "%s: %s" % (name, r.stdout[-600:]))
    return dict(zip(FIELDS, (int(x) for x in said.groups()))) if said else dict.fromkeys(FIELDS, -1)


USB = "ui touch 42 38\nwait 400\nui touch 108 153\nwait 400\nui touch 152 188\nwait 600\n"
PLACE = ["ui touch 420 %d\nwait 400\n" % (30 + 56 * k) for k in range(4)]
PWR = "ui open FT8\nwait 800\nui touch 442 34\nwait 500\n"


def main():
    if not SIM.exists():
        ok(False, "the simulator is not built (%s): make -C src sim" % SIM)
        return 1
    out = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else tempfile.mkdtemp(prefix="sim_mon_shots_"))
    out.mkdir(parents=True, exist_ok=True)
    main_mon = USB + "ui key MULTI_push\nwait 500\n" + PLACE[3]
    s = run("main", main_mon + "shot main_on.png\n", out)
    ok(s["on"] == 1, "main screen: MONITOR touched is ON: %s" % s)
    level = s["level"]
    s = run("main twice", main_mon + PLACE[3] + "shot main_off.png\n", out)
    ok(s["on"] == 0, "main screen: touched again it is OFF: %s" % s)
    ok(s["level"] == level, "its level is kept: %s" % s)
    s = run("other", main_mon + PLACE[0] + PLACE[3], out)
    ok(s["on"] == 1, "MONITOR ON, another place picked, MONITOR picked again: still ON: %s" % s)

    s0 = run("ft8", PWR + "shot ft8_pwr.png\nui dial MULTI -5\nwait 300\nui dial MULTI 2\nwait 300\n", out)
    s1 = run("ft8 less", PWR + "ui dial MULTI -8\nwait 300\n", out)
    ok(s0["rf"] - s1["rf"] == 5,
       "FT8 page: PWR, then MULTI turns RF POWER: %s, %s" % (s0, s1))
    ok(s0["transmit"] == 0, "Transmit stays OFF: %s" % s0)
    s = run("ft8 monitor", PWR + PLACE[1] + "ui dial MULTI -7\nwait 300\nshot ft8_mon.png\n", out)
    ok(s["on"] == 1 and s["level"] == level - 7, "FT8 page: MONITOR ON and its level turned: %s" % s)
    ok(s["rf"] == s0["rf"] + 3, "FT8 page: RF POWER as it was: %s" % s)
    s = run("ft8 closed", PWR + PLACE[1] + "ui key MULTI_push\nwait 400\nui dial MULTI -7\nwait 300\n"
            "fit\nshot ft8_after.png\n", out)
    ok(s["on"] == 1 and s["level"] == level, "FT8 page: closed, MULTI is the page's again: %s" % s)
    print("shots in %s" % out)
    print("test_sim_monitor: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
