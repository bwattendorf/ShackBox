#!/usr/bin/env python3
"""The theme's tile style in the screen simulator (docs/THEMES.md "Tile
style"): Classic still draws as before, a bad tile style falls back to
Classic's, and the Tiles example draws differently.

Three runs of one script (SET > Display > Theme stepped four times from
Classic: Night, High contrast, Phosphor, then the card's one theme; shots
of the main screen, MENU, MENU > DIGITAL and SET > Display), each on its
own copy of sim/card:

  classic  no card theme: the fourth step comes back round to Classic
  bad      one card theme, CLSBAD.THM: Classic's colours with every tile
           style line bad (tile_radius=40, tile_shape=round,
           list_style=grid): the style must fall back to Classic's, so
           every shot must be the same, pixel for pixel, as classic's
  tiles    sim/card/IC-705/TILES.THM: the menus must differ from classic's

Needs the simulator built first (python3 build.py --sim, or make -C src
sim). Usage: python3 tools/test_sim_theme_style.py [OUT]; the shots are
left in OUT (default a temporary folder). Prints "test_sim_theme_style N
checks, M failed" as the host tests do; exit status 1 on a failure.
"""
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src" / "build" / "sim" / "shackbox-sim"
CARD = REPO / "sim" / "card"
TILES = CARD / "IC-705" / "TILES.THM"

SCRIPT = """\
utc 2026-12-16 16:49:00
radio 7072400 USB
scope 1000 FIX
wait 1000
ui key MENU
wait 300
ui touch 425 180
wait 300
ui dial MAIN 28
wait 300
ui key MULTI_push
wait 500
ui touch 384 194
wait 500
ui touch 384 194
wait 500
ui touch 384 194
wait 500
ui touch 384 194
wait 1500
shot s1_display.png
ui key EXIT
wait 300
ui key EXIT
wait 300
ui key EXIT
wait 1000
shot s2_main.png
ui key MENU
wait 300
shot s3_menu.png
ui touch 287 247
wait 300
ui touch 331 180
wait 300
shot s4_digital.png
"""
SHOTS = ["s1_display.png", "s2_main.png", "s3_menu.png", "s4_digital.png"]
# bad and classic the same, pixel for pixel: all but SET > Display, which
# names the card theme and shows its bad lines (as it should)
SAME = ["s2_main.png", "s3_menu.png", "s4_digital.png"]
# the menus: what list_style and the tiles' shape change
DIFFER = ["s3_menu.png", "s4_digital.png"]

CLASSIC_COLOURS_BAD_STYLE = """\
# Classic's colours (theme_set.c), every tile style line bad
text=#ECF0F5
background=#06090E
tile_radius=40
tile_shape=round
list_style=grid
"""


def card_copy(dst, theme_name=None, theme_text=None):
    """sim/card without its themes, plus the one theme given"""
    shutil.copytree(CARD, dst)
    for f in list(dst.rglob("*.THM")) + list(dst.rglob("*.thm")):
        f.unlink()
    if theme_name:
        (dst / "IC-705" / theme_name).write_text(theme_text, newline="\r\n")


def main():
    checks = failed = 0

    def check(ok, what):
        nonlocal checks, failed
        checks += 1
        if not ok:
            failed += 1
            print(f"test_sim_theme_style: {what}")

    if not SIM.exists():
        print(f"test_sim_theme_style: {SIM} not built (python3 build.py --sim)")
        print("test_sim_theme_style 1 checks, 1 failed")
        return 1
    tmp = pathlib.Path(tempfile.mkdtemp(prefix="theme_style_"))
    out = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else tmp / "out"
    try:
        (tmp / "script.txt").write_text(SCRIPT)
        runs = {
            "classic": (None, None),
            "bad": ("CLSBAD.THM", CLASSIC_COLOURS_BAD_STYLE),
            "tiles": ("TILES.THM", TILES.read_text()),
        }
        shots = {}
        for name, (fname, text) in runs.items():
            card = tmp / ("card_" + name)
            card_copy(card, fname, text)
            o = out / name
            if o.exists():
                shutil.rmtree(o)
            o.mkdir(parents=True)
            r = subprocess.run([str(SIM), "-v", "-c", str(card), "-o", str(o), str(tmp / "script.txt")],
                               cwd=REPO, capture_output=True, text=True, timeout=600)
            check(r.returncode == 0, f"{name}: simulator exit status {r.returncode}")
            log = r.stdout + r.stderr
            if name == "bad":
                # the file was read: its colours used, its style lines bad
                check("CLSBAD.THM: 3 bad lines" in log, "bad: the three bad style lines not reported")
            if name == "tiles":
                check(re.search(r"TILES\.THM: \d+ roles", log) is not None, "tiles: TILES.THM not read")
                check(not re.search(r"TILES\.THM: (\d+ bad lines|too little contrast)", log),
                      "tiles: TILES.THM has bad lines or was mended")
            shots[name] = {s: (o / s).read_bytes() if (o / s).exists() else None for s in SHOTS}
            for s in SHOTS:
                check(shots[name][s] is not None, f"{name}: {s} not written")
        for s in SAME:
            check(shots["bad"][s] == shots["classic"][s],
                  f"{s}: a bad tile style did not draw as Classic")
        for s in DIFFER:
            check(shots["tiles"][s] != shots["classic"][s], f"{s}: the Tiles theme drew as Classic")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print(f"test_sim_theme_style {checks} checks, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
