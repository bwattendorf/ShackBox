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
  - the return key on the screen is EXIT;
  - an app's own settings (DV GW's SETUP, AllStar's and EchoLink's, BBS' SET
    view) are rows of SET > App Settings: a row opens the page on the very
    view its own key opens, and EXIT, or that view's return key, goes back
    to the list; the same row in MENU > DV > SETTINGS goes back there;
    opened by the page's own key, EXIT closes the view and the page stays;
  - a card app's row starts the app on its settings (the argument
    view=setup) and hands it App Settings to come back to, on its row; its
    tile starts it as ever, back to its folder.

    make -C src sim && python3 tools/test_sim_menu_back.py [OUT_DIR]
"""
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

import test_sim_all_pages as shots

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
    ("9 an app's settings from SET", [
        "none",             # (BBS looked at by its own VIEW key, and left)
        "APP SETTINGS",     # SET's 19th row
        "HOTSPOT",          # its first row, DV GW: on its SETUP
        "APP SETTINGS",     # EXIT: SETUP closed and the page left, one press
        "APP SETTINGS",     # SETUP's own return key: the same
        "NET VOICE",        # EchoLink's SETUP
        "APP SETTINGS",
        "NET VOICE",        # AllStar's
        "APP SETTINGS",
        "BBS",              # its SET view
        "APP SETTINGS",
        "SET", "MENU", "none"]),
    ("10 the same settings from the DV folder, and by the page's own key", [
        "DV SETTINGS",
        "HOTSPOT",          # its fifth row
        "DV SETTINGS",      # EXIT: DV's list, not SET's
        "MENU DV",
        "HOTSPOT",          # from its tile
        "HOTSPOT",          # its SETUP key, EXIT: SETUP closed, the page stays
        "MENU DV",
        "NET VOICE",        # from its tile
        "NET VOICE",        # AllStar, SETUP, EXIT twice: NET VOICE still
        "NET VOICE",        # EchoLink the same
        "MENU DV"]),
    ("11 a card app's settings", [
        "APP SETTINGS",
        "DX CLUSTER",       # its last row: the app's page, the app asked for
        "APP SETTINGS",
        "none",             # the radio starting after the app: its menu is closed
        "APP SETTINGS",     # the app ended: the list again ...
        "DX CLUSTER",       # ... on its row: MULTI pressed starts it again
        "APP SETTINGS",
        "DX CLUSTER",       # from its tile in MAPS
        "MENU MAPS",
        "none",
        "MENU MAPS"]),      # the app ended: its folder
]
# what the simulator says an app was handed at each start (sim/sim_common.c), step 11's three
APP_STARTS = [
    ("APP SETTINGS", ["view=setup"]),       # App Settings' row
    ("APP SETTINGS", ["view=setup"]),       # the row again, back on it
    ("MENU MAPS", []),                      # its tile: no argument
]
# pictures that show the same view: a row's, and the page's own key's
SAME = [
    ("back_09_dvgw_from_set.png", "back_10_dvgw_setup_key.png", "DV GW from App Settings is on the SETUP its own key opens"),
    ("back_10_dvgw_from_dv.png", "back_10_dvgw_setup_key.png", "DV GW from DV's SETTINGS is on the same SETUP"),
    ("back_09_allstar_from_set.png", "back_10_allstar_setup_key.png", "AllStar from App Settings is on AllStar's SETUP"),
    ("back_09_echolink_from_set.png", "back_10_echolink_setup_key.png", "EchoLink from App Settings is on EchoLink's SETUP"),
    ("back_09_bbs_from_set.png", "back_09_bbs_by_view.png", "BBS from App Settings is on the view its VIEW key reaches"),
]
DIFFERENT = [
    ("back_10_dvgw_tile.png", "back_10_dvgw_setup_key.png", "DV GW from its tile is the page, not its SETUP"),
    ("back_09_allstar_from_set.png", "back_09_echolink_from_set.png", "AllStar's SETUP is not EchoLink's"),
]
STATUS_H = 23                           # the status bar (its clock) is not the page's
checks = failed = 0


def ok(good, what):
    global checks, failed
    checks += 1
    if not good:
        failed += 1
        print("  FAIL", what)
    return good


def card(out):
    """the simulator's card with an app on it that can be started: a whole
    DXC.BIN (tools/mkboot.py: the header and checksums apps.c checks; its
    program is not run here) and a BOOT.BIN to load it"""
    c = out / "card"
    if c.exists():
        shutil.rmtree(c)
    shutil.copytree(REPO / "sim/card", c)
    (c / "IC-705/APPS").mkdir(parents=True, exist_ok=True)
    raw = out / "app.raw"
    raw.write_bytes(bytes(1024))
    r = subprocess.run([sys.executable, str(REPO / "tools/mkboot.py"), str(raw), str(c / "IC-705/APPS/DXC.BIN"),
                        "--load", "0x20010400", "--app", "DXC", "--app-version", "1"], capture_output=True, text=True)
    ok(r.returncode == 0, f"the test's DXC.BIN made: {r.stderr.strip()}")
    (c / "IC-705/BOOT.BIN").write_bytes(bytes(1024))
    return c


def page_of(path):
    _, _, rows = shots.png_read(path)
    return [bytes(r) for r in rows[STATUS_H:]]


def main():
    if not SIM.exists():
        print(f"test_sim_menu_back: no {SIM}: make -C src sim first")
        return 1
    out = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path(tempfile.mkdtemp(prefix="sim_back_"))
    out.mkdir(parents=True, exist_ok=True)
    sd = card(out)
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
        r = subprocess.run([str(SIM), "-v", "-c", str(sd), "-o", str(out), str(script)], cwd=REPO, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, text=True, errors="replace", timeout=120)
        ok(r.returncode == 0, f"{name}: the script runs (exit {r.returncode})")
        ok("sim: not understood" not in r.stdout, f"{name}: every line understood")
        pages = re.findall(r"^page (.+?)\s*$", r.stdout, flags=re.M)
        ok(pages == want, f"{name}: the pages {pages}, not {want}")
        if name.startswith("11 "):      # what the app was handed at each of its starts
            asked = re.findall(r"^app DXC\.BIN asked$", r.stdout, flags=re.M)
            back = re.findall(r"^app DXC\.BIN back to (.+?)\s*$", r.stdout, flags=re.M)
            args = re.findall(r"^app DXC\.BIN argument (.+?)\s*$", r.stdout, flags=re.M)
            ok(len(asked) == len(APP_STARTS), f"{name}: the app asked for {len(asked)} times, not {len(APP_STARTS)}")
            ok(back == [b for b, _ in APP_STARTS], f"{name}: it comes back to {back}")
            ok(args == [a for _, aa in APP_STARTS for a in aa], f"{name}: its arguments {args}")
    # the pictures of steps 9 and 10, each from a simulator of its own
    for a, b, what in SAME:
        if ok((out / a).exists() and (out / b).exists(), f"{a} and {b} written"):
            ok(page_of(out / a) == page_of(out / b), f"{what} ({a}, {b})")
    for a, b, what in DIFFERENT:
        if ok((out / a).exists() and (out / b).exists(), f"{a} and {b} written"):
            ok(page_of(out / a) != page_of(out / b), f"{what} ({a}, {b})")
    # the whole script in one simulator too: the steps one after another
    r = subprocess.run([str(SIM), "-v", "-c", str(sd), "-o", str(out), str(SCRIPT)], cwd=REPO, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, text=True, errors="replace", timeout=300)
    ok(r.returncode == 0, f"the whole script runs (exit {r.returncode})")
    pages = re.findall(r"^page (.+?)\s*$", r.stdout, flags=re.M)
    want = [p for _, ps in STEPS for p in ps]
    ok(pages == want, f"one after another: the pages {pages}")
    print(f"test_sim_menu_back: {checks} checks, {failed} failed")
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
