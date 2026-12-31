#!/usr/bin/env python3
"""The main screen's "VFO A" touched, in the simulator
(sim/scripts/vfo_touch.txt): to a memory channel and back to the VFO.

    make -C src sim && python3 tools/test_sim_vfo_touch.py [OUT_DIR]
"""
import pathlib
import re
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src/build/sim/shackbox-sim"
SCRIPT = REPO / "sim/scripts/vfo_touch.txt"
START = 14100000
checks = failed = 0


def ok(good, what):
    global checks, failed
    checks += 1
    if not good:
        failed += 1
        print("  FAIL", what)


def main():
    if not SIM.exists():
        print(f"test_sim_vfo_touch: no {SIM}: make -C src sim first")
        return 1
    out = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path(tempfile.mkdtemp(prefix="sim_vfo_"))
    out.mkdir(parents=True, exist_ok=True)
    card = out / "card"                 # a card with two memory channels
    (card / "SHACKBOX/CONFIG").mkdir(parents=True, exist_ok=True)
    (card / "IC-705").mkdir(exist_ok=True)
    (card / "SHACKBOX/CONFIG/MEMORY.CSV").write_text(
        "CH,FREQUENCY,MODE,NAME\r\n3,7.100000,LSB,FIRST\r\n9,145.500000,FM,SECOND\r\n")
    r = subprocess.run([str(SIM), "-v", "-c", str(card), "-o", str(out), str(SCRIPT)], cwd=REPO,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace", timeout=120)
    ok(r.returncode == 0, f"the script runs (exit {r.returncode})")
    rx = [int(x) for x in re.findall(r"^rx (\d+)$", r.stdout, flags=re.M)]
    ok(len(rx) == 3, f"three readings: {rx}")
    if len(rx) == 3:
        ok(rx[0] == START, f"on the VFO ({rx[0]})")
        ok(rx[1] == 7100000, f"touched: the first stored channel ({rx[1]})")
        ok(rx[2] == START, f"touched again: the VFO's frequency back ({rx[2]})")
    print(f"test_sim_vfo_touch: {checks} checks, {failed} failed")
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
