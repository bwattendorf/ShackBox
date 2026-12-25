#!/usr/bin/env python3
"""The HamClock app's screen in the simulator: runs sim/scripts/hamclock.txt
and checks the "hamclock state" lines it prints (hc_ui_state): the clock
from ShackBox's hand-over at the start (the app's own GPS has no time yet),
then the GPS's; the sun and moon placed; the stations on the map; the
views; the land from the card's WORLD.MAP drawn, and without it a note.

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
    states = [{k: (q if q else v) for k, v, q in re.findall(r'(\w+)=(?:"([^"]*)"|(\S+))', l)}
              for l in out.splitlines() if l.startswith("hamclock: ")]
    check(len(states) == 8, f"{len(states)} state lines, not 8:\n{out[-2000:]}")
    states += [{}] * (8 - len(states))
    start, gps, nocall, look, big, idle0, idle1, nomap = states[:8]
    # the start: ShackBox's time from the hand-over, the sun placed at once
    check(start.get("time") == "handover", f"start: time {start.get('time')}, not from the hand-over")
    check(start.get("utc", "").startswith("00:00:0"), f"start: utc {start.get('utc')}")
    check(start.get("sun") == "1", "start: no sun (no time)")
    check(start.get("stations") == "7", f"start: stations {start.get('stations')}, not 7")
    # the panel at the right edge: the widest of its texts fits (cut off on the radio, 2026-12-25)
    check(start.get("too_wide") == "0", f"start: {start.get('too_wide')} of the panel's texts are too wide")
    # the app's GPS has the time: it takes over
    check(gps.get("time") == "gps", f"after gps on: time {gps.get('time')}")
    check(gps.get("sun") == "1", "after gps on: no sun")
    # LOOKUP before any station was tapped: no call, empty lines, says how
    check(nocall.get("view") == "lookup", f"lookup: view {nocall.get('view')}")
    check(nocall.get("call") == "-", f"lookup: call {nocall.get('call')} before any tap")
    check(nocall.get("line0") == "" and nocall.get("line1") == "",
          f"lookup with no call shows lines {nocall.get('line0')!r} {nocall.get('line1')!r}")
    check("tap a station" in nocall.get("note", ""), f"lookup with no call: note {nocall.get('note')!r}")
    # a tap on a station on the map: its station page over the map, then back
    said = [l for l in out.splitlines() if l.startswith("station: call=")]
    check(len(said) == 2, f"tap: {len(said)} station pages said, not 2")
    check(said[:1] and 'call="K1ABC"' in said[0], f"tap: the station page {said[:1]}")
    check(said[1:] and 'call="-"' in said[1], f"tap: the page still open after EXIT {said[1:]}")
    # and its call looked up in the card's cache, LOOKUP's
    check(look.get("view") == "lookup", f"tap: view {look.get('view')}")
    check(look.get("call") == "K1ABC", f"tap: call {look.get('call')}")
    check("Example Ham" in look.get("line0", ""), f"tap: line0 {look.get('line0')!r}")
    # the record's age from the UTC clock (it was fetched 2 h before the start)
    check("2 h" in look.get("line1", ""), f"tap: line1 {look.get('line1')!r} gives no 2 h age")
    # STATIONS.CSV too big: no stations, and the screen says why
    check(big.get("stations") == "0", f"too big: stations {big.get('stations')}")
    check("9000 bytes, too big" in big.get("file", ""), f"too big: file note {big.get('file')!r}")
    check(start.get("file") == "", f"start: file note {start.get('file')!r} for a good file")
    # nothing new for 3 s (30 of the app's 100 ms ticks): the map is asked
    # to redraw about once a second, not every tick, and STATIONS.CSV is
    # not parsed again
    def num(st, k):
        try:
            return int(st.get(k, "-1"))
        except ValueError:
            return -1
    redraws = num(idle1, "redraws") - num(idle0, "redraws")
    loads = num(idle1, "loads") - num(idle0, "loads")
    check(0 < redraws <= 4, f"idle 3 s: {redraws} map redraws (about 3 wanted, not every tick)")
    check(loads == 0, f"idle 3 s: STATIONS.CSV parsed {loads} more times")
    check(num(big, "loads") > num(look, "loads"), "a new STATIONS.CSV (too big: none) not taken")
    # the land outline: the card's WORLD.MAP drawn (pixels that differ
    # from the sea as drawn), no note over the map; the world's land is
    # about a third of an equirectangular map, so far more than a sliver
    # and far less than all of it
    land = num(start, "land")
    check(0.15 * 360 * 180 < land < 0.6 * 360 * 180, f"start: {land} land pixels drawn")
    check(start.get("map_note") == "", f"start: note over the map {start.get('map_note')!r}")
    # no WORLD.MAP: no land, the map still drawn, and why
    check(num(nomap, "land") == 0, f"no map: {nomap.get('land')} land pixels")
    check(nomap.get("map_note") == "WORLD map file missing", f"no map: note {nomap.get('map_note')!r}")
    check(num(nomap, "redraws") > num(idle1, "redraws"), "no map: the map not drawn again")
    print(f"test_sim_hamclock {checks} checks, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
