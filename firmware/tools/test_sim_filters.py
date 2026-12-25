#!/usr/bin/env python3
"""The FILTER popup in the screen simulator: runs sim/scripts/filters.txt
(touches on the popup's tiles, the PBT dial) and checks what the console's
"filter" command says after each step: the FIL widths a preset gives, the
SHAPE tile's setting, PBT and what the settings keep.

Needs the simulator built first (python3 build.py --sim, or make -C src
sim). Usage: python3 tools/test_sim_filters.py; prints "test_sim_filters
N checks, M failed" as the host tests do; exit status 1 on a failure.
"""
import pathlib
import subprocess
import sys

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src" / "build" / "sim" / "shackbox-sim"
SCRIPT = REPO / "sim" / "scripts" / "filters.txt"

# the "filter" lines, in the script's order
EXPECT = [
    # USB at the start: FIL4 of five (5.0k and 4.0k for eSSB, issue #31, then
    # the stock widths, so FIL4 and FIL5 are stock's FIL2 and FIL3), SHARP, no shift, nothing kept
    "USB FIL4: 5.0k 4.0k 3.0k 2.4k 1.8k | SHARP | PBT 0 | kept 0 0 0 0",
    # FIL5 touched, then the 4.5k preset: preset 7 (index 6 + 1) kept
    "USB FIL5: 5.0k 4.0k 3.0k 2.4k 4.5k* | SHARP | PBT 0 | kept 0 0 7 0",
    # SHAPE touched: SOFT
    "USB FIL5: 5.0k 4.0k 3.0k 2.4k 4.5k* | SOFT | PBT 0 | kept 0 0 7 0",
    # 1.8k, FIL5's stock width: kept as 0
    "USB FIL5: 5.0k 4.0k 3.0k 2.4k 1.8k | SOFT | PBT 0 | kept 0 0 0 0",
    # SHAPE back to SHARP, popup closed, PBT three clicks: +150 Hz, 3 steps kept
    "USB FIL5: 5.0k 4.0k 3.0k 2.4k 1.8k | SHARP | PBT +150 | kept 0 0 0 +3",
    # PBT pushed: back to 0, kept
    "USB FIL5: 5.0k 4.0k 3.0k 2.4k 1.8k | SHARP | PBT 0 | kept 0 0 0 0",
    # AM: SHAPE dim (no change), +-6 kHz on FIL2 (preset 5)
    "AM FIL2: 9.0k 12.0k* 3.0k | - | PBT 0 | kept 0 5 0 0",
    # FM: no presets
    "FM FIL1: 15.0k 10.0k 7.0k | - | PBT 0",
]


def main():
    checks = failed = 0

    def check(ok, what):
        nonlocal checks, failed
        checks += 1
        if not ok:
            failed += 1
            print(f"test_sim_filters: {what}")

    if not SIM.exists():
        print(f"test_sim_filters: {SIM} not built (python3 build.py --sim)")
        print("test_sim_filters 1 checks, 1 failed")
        return 1
    for old in (REPO / "sim" / "out").glob("filters_0*.png"):
        old.unlink()                    # this run's shots only
    r = subprocess.run([str(SIM), "-v", str(SCRIPT)], cwd=REPO, capture_output=True, text=True,
                       timeout=600)
    check(r.returncode == 0, f"simulator exit status {r.returncode}")
    out = r.stdout + r.stderr           # the console's answers and the log
    lines = [l for l in out.splitlines() if " FIL" in l and "|" in l]
    check(len(lines) == len(EXPECT), f"{len(lines)} filter lines, not {len(EXPECT)}")
    for got, want in zip(lines, EXPECT):
        check(got == want, f"got  {got!r}\n                  want {want!r}")
    for i in range(1, 6):
        check(any((REPO / "sim" / "out").glob(f"filters_0{i}_*.png")), f"shot filters_0{i} missing")
    print(f"test_sim_filters {checks} checks, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
