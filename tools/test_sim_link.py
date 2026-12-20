#!/usr/bin/env python3
"""The screen simulator links (docs/SIMULATOR.md): every function and
variable the app's files use that the simulator does not build from
drivers/ needs a stand-in in sim/ (sim/fake_*.c). A console command that
reads a new driver's state (int16.3's "coldstart": flash_wait_last,
power_rails_were_off, dsp_error, radio_start_times ...) linked in
APP.BIN and left the simulator unbuildable (2026-12-19).

    python3 tools/test_sim_link.py

Builds it (make -C src sim, with SDL2 if there, as build.py --sim) and counts each
undefined symbol as a failed check. Prints "test_sim_link: N checks, M
failed" as the host tests do; exit status 1 on a failure.
"""
import os
import pathlib
import re
import subprocess
import sys

REPO = pathlib.Path(__file__).resolve().parent.parent
jobs = os.environ.get("SIM_JOBS", "2")
r = subprocess.run(["make", "-C", str(REPO / "src"), "-j" + jobs, "sim"],
                   capture_output=True, text=True)
out = r.stdout + r.stderr
missing = sorted(set(re.findall(r"undefined reference to `([^']+)'", out)))
for m in missing:
    print("test_sim_link: undefined in the simulator: %s" % m)
failed = len(missing) + (1 if r.returncode and not missing else 0)
if r.returncode and not missing:
    print("\n".join(out.splitlines()[-20:]))
    print("test_sim_link: the simulator did not build (status %d)" % r.returncode)
checks = max(1, len(missing))
print("test_sim_link: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
