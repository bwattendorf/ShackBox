#!/usr/bin/env python3
"""SAT's dial (issue #208), in the simulator (sim/scripts/app_sat_dial.txt):
with TRACK on, MAIN and MULTI turned move the receiver on top of the Doppler
correction, MULTI pushed goes back; without TRACK the dial does nothing.

    make -C src sim && python3 tools/test_sim_sat_dial.py [OUT_DIR]
"""
import pathlib
import re
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src/build/sim/SAT-sim"
SCRIPT = REPO / "sim/scripts/app_sat_dial.txt"
START, NEAR = 145500000, 300            # Hz: Doppler goes on while the script runs
checks = failed = 0


def ok(good, what):
    global checks, failed
    checks += 1
    if not good:
        failed += 1
        print("  FAIL", what)


def main():
    if not SIM.exists():
        print(f"test_sim_sat_dial: no {SIM}: make -C src sim first")
        return 1
    out = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path(tempfile.mkdtemp(prefix="sim_sat_"))
    out.mkdir(parents=True, exist_ok=True)
    r = subprocess.run([str(SIM), "-v", "-f", str(START), "FM", "-o", str(out), str(SCRIPT)], cwd=REPO,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace", timeout=120)
    ok(r.returncode == 0, f"the script runs (exit {r.returncode})")
    rx = [int(x) for x in re.findall(r"^rx (\d+)$", r.stdout, flags=re.M)]
    ok(len(rx) == 5, f"five readings: {rx}")
    if len(rx) == 5:
        ok(rx[0] == START, f"TRACK off: the dial does nothing ({rx[0]})")
        ok(abs(rx[1] - 436795000) < 12000, f"TRACK: on SO-50's downlink ({rx[1]})")
        ok(abs(rx[2] - rx[1] - 5000) < NEAR, f"MULTI 5 steps: 5 kHz up ({rx[2] - rx[1]})")
        ok(rx[3] < rx[2] - 500, f"MAIN back: lower ({rx[3] - rx[2]})")
        ok(abs(rx[4] - rx[1]) < NEAR, f"MULTI pushed: the centre again ({rx[4] - rx[1]})")
    said = re.split(r"^texts: \d+$", r.stdout, flags=re.M)
    ok(len(said) == 3, f"the page's words, twice ({len(said) - 1})")
    if len(said) == 3:
        ok("Press TRACK: the dial tunes only then" in said[0], "TRACK off, the dial turned: the page says what to press")
        ok("Press TRACK" not in said[1], "TRACK on: no longer")
    print(f"test_sim_sat_dial: {checks} checks, {failed} failed")
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
