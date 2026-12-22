#!/usr/bin/env python3
"""The HamClock app's screen in the simulator: runs sim/scripts/hamclock.txt
and checks the "hamclock state" lines it prints (hc_ui_state): the clock
from ShackBox's hand-over at the start (the app's own GPS has no time yet),
then the GPS's; the sun and moon placed; the stations on the map; the
views.

Needs the simulator built first (python3 build.py --sim, or make -C src
sim). Usage: python3 tools/test_sim_hamclock.py; prints
"test_sim_hamclock N checks, M failed" as the host tests do; exit status 1
on a failure.
"""
import pathlib
import re
import subprocess
import sys

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src" / "build" / "sim" / "shackbox-sim"
SCRIPT = REPO / "sim" / "scripts" / "hamclock.txt"


def main():
    checks = failed = 0

    def check(ok, what):
        nonlocal checks, failed
        checks += 1
        if not ok:
            failed += 1
            print(f"test_sim_hamclock: {what}")

    if not SIM.exists():
        print(f"test_sim_hamclock: {SIM} not built (python3 build.py --sim)")
        print("test_sim_hamclock 1 checks, 1 failed")
        return 1
    r = subprocess.run([str(SIM), "-v", str(SCRIPT)], cwd=REPO, capture_output=True, text=True,
                       timeout=600)
    check(r.returncode == 0, f"simulator exit status {r.returncode}")
    out = r.stdout + r.stderr
    states = [dict(re.findall(r"(\w+)=(\S+)", l)) for l in out.splitlines() if l.startswith("hamclock: ")]
    check(len(states) == 3, f"{len(states)} state lines, not 3:\n{out[-2000:]}")
    states += [{}] * (3 - len(states))
    start, gps, look = states[:3]
    # the start: ShackBox's time from the hand-over, the sun placed at once
    check(start.get("time") == "shackbox", f"start: time {start.get('time')}, not from the hand-over")
    check(start.get("utc", "").startswith("00:00:0"), f"start: utc {start.get('utc')}")
    check(start.get("sun") == "1", "start: no sun (no time)")
    check(start.get("stations") == "7", f"start: stations {start.get('stations')}, not 7")
    # the app's GPS has the time: it takes over
    check(gps.get("time") == "gps", f"after gps on: time {gps.get('time')}")
    check(gps.get("sun") == "1", "after gps on: no sun")
    check(look.get("view") == "lookup", f"lookup: view {look.get('view')}")
    print(f"test_sim_hamclock {checks} checks, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
