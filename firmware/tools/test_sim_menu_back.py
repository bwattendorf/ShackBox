#!/usr/bin/env python3
"""EXIT goes back to the page this one was opened from, in the simulator
(sim/scripts/menu_back.txt; docs/MENUS.md "Back"):

  - a settings page opened from MENU > DV > SETTINGS goes back to that
    list, the same page opened from SET goes back to SET, each on the row
    it was left on (MULTI pressed opens that row again);
  - a folder's second page of tiles is come back to, not its first;
  - a page opened by a key on the radio's screen (SCAN, QUICK) goes back to
    the radio's screen;
  - a page opened from nowhere (the console's "ui open") goes where
    menu_nav.c's table says: its folder, or SET on its row;
  - CLOCK always goes back to the radio's screen;
  - the MENU key is MENU from any page and closes it on MENU; EXIT on MENU
    is the radio's screen;
  - the return key on the screen is EXIT.

    make -C src sim && python3 tools/test_sim_menu_back.py [OUT_DIR]
"""
import pathlib
import re
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src/build/sim/shackbox-sim"
SCRIPT = REPO / "sim/scripts/menu_back.txt"
# the script's "ui page" answers, step by step
STEPS = [
    ("1 from the DV folder", [
        "MENU", "MENU DV", "DV SETTINGS",
        "DV MODES",         # its second row opened
        "DV SETTINGS",      # EXIT: the list it was opened from
        "DV MODES",         # MULTI pressed: the row was still picked
        "MENU DV",          # EXIT twice: the folder the list was opened from
        "MENU", "none"]),
    ("2 the same page from SET", [
        "SET",
        "DV MODES",         # SET's 15th row
        "SET",              # EXIT: SET, not DV's list
        "DV MODES",         # MULTI pressed: the 15th row was still picked
        "MENU",             # EXIT twice
        "none"]),
    ("3 a folder's second page", [
        "MENU DV 2", "CODE PLUG",
        "MENU DV 2",        # EXIT: the page of tiles it is on
        "MENU", "none"]),
    ("4 a key on the radio's screen", [
        "SCAN", "none", "QUICK MENU", "none"]),
    ("5 opened from nowhere", [
        "FT8", "MENU DIGITAL", "MENU", "none",
        "DV SET",
        "SET",              # EXIT: a settings page's home
        "DV SET",           # MULTI pressed: SET was on DV Set's row
        "none"]),           # EXIT three times
    ("6 CLOCK", [
        "MENU MAPS", "CLOCK", "none"]),
    ("7 the MENU key", [
        "MENU",             # from FT8
        "none",             # again: closed
        "CS",               # MENU > DV > CS
        "MENU",             # the MENU key
        "none"]),           # EXIT: the radio's screen, not CS
    ("8 the return key on the screen", [
        "MENU DV", "MENU", "none"]),
]
checks = failed = 0


def ok(good, what):
    global checks, failed
    checks += 1
    if not good:
        failed += 1
        print("  FAIL", what)


def main():
    if not SIM.exists():
        print(f"test_sim_menu_back: no {SIM}: make -C src sim first")
        return 1
    out = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path(tempfile.mkdtemp(prefix="sim_back_"))
    out.mkdir(parents=True, exist_ok=True)
    text = SCRIPT.read_text()
    named = re.findall(r"^echo == (.+)$", text, flags=re.M)
    ok(named == [name for name, _ in STEPS], f"the script's steps are the test's: {named}")
    # a step at a time, each in a simulator of its own: what a step leaves
    # open cannot help the next one
    head = text[:text.index("echo == ")]
    parts = re.split(r"^echo == .+$", text, flags=re.M)[1:]
    for (name, want), part in zip(STEPS, parts):
        script = out / ("step_%s.txt" % name.split()[0])
        script.write_text(head + part)
        r = subprocess.run([str(SIM), "-v", "-o", str(out), str(script)], cwd=REPO, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, text=True, errors="replace", timeout=120)
        ok(r.returncode == 0, f"{name}: the script runs (exit {r.returncode})")
        pages = re.findall(r"^page (.+?)\s*$", r.stdout, flags=re.M)
        ok(pages == want, f"{name}: the pages {pages}, not {want}")
    # the whole script in one simulator too: the steps one after another
    r = subprocess.run([str(SIM), "-v", "-o", str(out), str(SCRIPT)], cwd=REPO, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, text=True, errors="replace", timeout=300)
    ok(r.returncode == 0, f"the whole script runs (exit {r.returncode})")
    pages = re.findall(r"^page (.+?)\s*$", r.stdout, flags=re.M)
    want = [p for _, ps in STEPS for p in ps]
    ok(pages == want, f"one after another: the pages {pages}")
    print(f"test_sim_menu_back: {checks} checks, {failed} failed")
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
