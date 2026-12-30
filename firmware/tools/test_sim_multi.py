#!/usr/bin/env python3
"""The MULTI knob on the pages, in the simulator (sim/scripts/multi_knob.txt):
turned it moves the choice, pressed it opens it, held 1 s it goes back.

    make -C src sim && python3 tools/test_sim_multi.py [OUT_DIR]
"""
import pathlib
import re
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src/build/sim/shackbox-sim"
SCRIPT = REPO / "sim/scripts/multi_knob.txt"
# the script's "ui page" answers, in its order
PAGES = ["MENU 1",      # held on the main screen
         "MENU 2",      # turned past MENU 1's last tile
         "PICTURE",     # its tile pressed
         "MENU 2",      # held
         "DIGITAL",     # its tile pressed
         "MENU 2",      # held
         "QSO/RX LOG",  # SET's sixth row pressed
         "SET",         # held
         "none"]        # EXIT twice
checks = failed = 0


def ok(good, what):
    global checks, failed
    checks += 1
    if not good:
        failed += 1
        print("  FAIL", what)


def main():
    if not SIM.exists():
        print(f"test_sim_multi: no {SIM}: make -C src sim first")
        return 1
    out = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path(tempfile.mkdtemp(prefix="sim_multi_"))
    out.mkdir(parents=True, exist_ok=True)
    r = subprocess.run([str(SIM), "-v", "-o", str(out), str(SCRIPT)], cwd=REPO, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, text=True, errors="replace", timeout=120)
    ok(r.returncode == 0, f"the script runs (exit {r.returncode})")
    pages = [re.sub(r", popup$", "", x) for x in re.findall(r"^page (.+?)\s*$", r.stdout, flags=re.M)]
    ok(pages == PAGES, f"the pages: {pages}")

    def shot(name):
        p = out / (name + ".png")
        return p.read_bytes() if p.exists() else name.encode()

    ok(shot("multi01_menu") != shot("multi02_sixth"), "a turn moves the mark")
    print(f"test_sim_multi: {checks} checks, {failed} failed")
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
