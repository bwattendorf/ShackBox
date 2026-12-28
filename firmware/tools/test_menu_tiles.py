#!/usr/bin/env python3
"""MENU's tiles and SET > Function's rows say what they do, as a test.

    python3 tools/test_menu_tiles.py [SRC]

Reads the sources (SRC, default src/ next to this folder); builds and runs
nothing. The checks (the pages and icons audit, 2026-12-24):

  - SET > Function > Heard Map is greyed "not yet" while heard_run.c's
    fetch is a stub (HEARD_FETCH_WIRED 0): the row is in func_not_yet, and
    its ON/OFF value and its toggle are built only when the fetch is wired,
    so it can never be turned ON to show a map that draws nothing.
  - MENU 1's VOICE tile opens VOICE MEM (the voice memories: REC MIC and
    SEND, stock's TX voice memories' place), not a dimmed "not yet"; and
    every MENU tile either opens something or is dimmed on purpose.
  - Two tiles (MENU 1, 2, 3, the CW tile in VOICE's place, DIGITAL's)
    with the same name (as en.txt shows it) open the same page: KEYER
    SET and KEYER's CW memories are KEY SET and CW MEM.
  - Tiles that open different pages have different pictures (SSTV and
    PICTURE, WL GW and DV GW, DIGITAL and PRESETS were shared), every
    picture a tile uses has its own drawing (a case in draw_icon or
    draw_digi_icon), and every DIGITAL mode has its own case in
    digi_icon, none left to the default.
  - Every app src/Makefile builds (APPS, PAGE_APPS; the template is no
    app of a release) has its place (Bruce, 2026-12-25: "make sure the new
    apps all have icons and are added to the section they pertain to"): one
    line in app_tiles.c, whose page is a tile of a DIGITAL section
    (menu_digi_tiles) with a picture of its own, shared with no other tile;
    a voice app's section is the DV one; and no line without an app. The
    APPS list draws the same picture.

Prints "test_menu_tiles: N checks, M failed" as the C tests do (src/Makefile).
"""
import os
import re
import sys

checks = 0
failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print("FAILED: " + what)


def nocomment(code):
    """@code without its comments"""
    return re.sub(r"/\*.*?\*/", " ", code, flags=re.S)


def read(src, name):
    with open(os.path.join(src, name), encoding="utf-8") as f:
        return f.read()


def block_of(text, start, end):
    """the text from the first @start to the next @end after it, or ''"""
    i = text.find(start)
    if i < 0:
        return ""
    j = text.find(end, i)
    return text[i:j if j >= 0 else len(text)]


def define(text, name):
    m = re.search(r"#define\s+" + re.escape(name) + r"\s+(\S+)", text)
    return m.group(1) if m else None


def guarded_cases(code, case):
    """for each "case @case:" in @code, the #if condition it sits under (the
    innermost open one), or None"""
    out = []
    stack = []
    for line in code.splitlines():
        s = line.strip()
        if s.startswith("#if"):
            stack.append(s)
        elif s.startswith("#endif"):
            if stack:
                stack.pop()
        elif s.startswith("#else"):
            if stack:
                stack[-1] = "#else of " + stack[-1]
        if re.match(r"case\s+" + re.escape(case) + r"\s*:", s):
            out.append(stack[-1] if stack else None)
    return out


def check_heard(src):
    menu = nocomment(read(src, "app/menu_ui.c"))
    heard_h = read(src, "app/heard.h")
    wired = define(heard_h, "HEARD_FETCH_WIRED")
    check(wired is not None, "heard.h defines HEARD_FETCH_WIRED")
    stub = "return 0;" in block_of(nocomment(read(src, "app/heard_run.c")), "static int heard_fetch(", "\n}")
    if stub:
        check(wired == "0", "heard_run.c's fetch is a stub, so HEARD_FETCH_WIRED is 0")
    if wired == "1":
        check("net_get_start(" in nocomment(read(src, "app/heard_run.c")), "heard_run.c fetches, so HEARD_FETCH_WIRED may be 1")
    table = block_of(menu, "func_not_yet[F_N] = {", "};")
    m = re.search(r"#if\s+!HEARD_FETCH_WIRED\s*\n\s*\[F_HEARD\]\s*=\s*STR_MENU_HEARD_MAP", table)
    check(m is not None, "F_HEARD is in func_not_yet under #if !HEARD_FETCH_WIRED (greyed \"not yet\")")
    conds = guarded_cases(menu, "F_HEARD")
    check(len(conds) >= 2, "F_HEARD's row and its toggle are still there (the code kept)")
    for c in conds:
        check(c == "#if HEARD_FETCH_WIRED",
              "case F_HEARD is built only #if HEARD_FETCH_WIRED (found under %r)" % (c,))
    run = nocomment(read(src, "app/heard_run.c"))
    check("heard_on_of(s->heard)" not in run,
          "heard_run.c reads the byte through heard_active (a saved ON acts as OFF until wired)")


TILE = re.compile(r"\{\s*(STR_\w+),\s*(I_\w+),\s*(A_\w+),\s*(\w+)\s*\}")


def menu_tiles(menu):
    """MENU's tiles, page by page: [(name, icon, act, page)], and the CW
    tile in VOICE's place"""
    table = block_of(menu, "menu_tiles[MENU_PAGES][10] = {", "};")
    tiles = TILE.findall(table)
    keyer = TILE.findall(block_of(menu, "keyer_tile = ", ";"))
    return tiles, keyer


def check_voice(src):
    menu = nocomment(read(src, "app/menu_ui.c"))
    tiles, _ = menu_tiles(menu)
    check(len(tiles) == 30, "30 MENU tiles read (%d)" % len(tiles))
    voice = [t for t in tiles if t[0] == "STR_MENU_TILE_VOICE"]
    check(len(voice) == 1, "one VOICE tile")
    if voice:
        check(voice[0][2:] == ("A_OPEN", "P_VMEM"), "VOICE opens VOICE MEM (A_OPEN P_VMEM), not %r" % (voice[0][2:],))
    dim = [t[0] for t in tiles if t[2] == "A_NONE"]
    check(not dim, "no MENU tile left dimmed with nothing behind it: %s" % ", ".join(dim))


def check_own_menu(src):
    """menu_lay.c's table of MENU's pages is menu_tiles', place by place"""
    tiles, _ = menu_tiles(nocomment(read(src, "app/menu_ui.c")))
    special = {"A_SCOPE": "ML_SCOPE", "A_HISTORY": "ML_CD"}
    want = [page if act == "A_OPEN" else special.get(act) or ACT_PAGE.get(act, act) for _, _, act, page in tiles]
    got = re.findall(r"\b(?:P|ML)_\w+", block_of(nocomment(read(src, "app/menu_lay.c")),
                                               "menu_items[ML_MENU_PAGES][MENU_TILES] = {", "};")
                     .split("= {", 1)[-1])
    check(len(got) == 30, "30 places read from menu_lay.c (%d)" % len(got))
    for i, (w, g) in enumerate(zip(want, got)):
        check(w == g, "MENU %d's place %d: menu_ui.c opens %s, menu_lay.c says %s" % (i // 10 + 1, i % 10 + 1, w, g))


def english(src):
    """en.txt's KEY=text, keyed by STR_KEY"""
    out = {}
    for line in read(src, "ui/lang/en.txt").splitlines():
        if line and not line.startswith("#") and "=" in line:
            k, v = line.split("=", 1)
            out["STR_" + k] = v
    return out


ACT_PAGE = {"A_SET": "P_SET", "A_GPS": "P_GPS", "A_MEMORY": "P_MEM", "A_SCAN": "P_SCAN", "A_FT8": "P_FT8",
            "A_DIGI": "P_DIGI", "A_METER": "P_METER", "A_SWR": "P_SWR", "A_MPAD": "P_MPAD",
            "A_AUDIO": "P_AUDIO", "A_RECORD": "P_REC", "A_CS": "P_CS", "A_DVMEM": "P_DVMEM",
            "A_REPLY": "P_REPLY", "A_DTMF": "P_DTMF", "A_PICTURE": "P_PIC", "A_HOTSPOT": "P_HOTSPOT",
            "A_MYST": "P_MYST", "A_KEYSET": "P_KEYSET"}


def all_tiles(src):
    """every tile: [(where, name key, icon, what it opens)]; DIGITAL's
    names by digi_tile_name, icons by digi_icon"""
    menu = nocomment(read(src, "app/menu_ui.c"))
    nav = nocomment(read(src, "app/menu_nav.c"))
    tiles, keyer = menu_tiles(menu)
    out = []
    for i, (name, icon, act, page) in enumerate(tiles + keyer):
        where = "MENU %d" % (i // 10 + 1) if i < len(tiles) else "MENU 1 in CW"
        out.append((where, name, icon, page if act == "A_OPEN" else ACT_PAGE.get(act, act)))
    icons = dict(re.findall(r"case\s+(P_\w+):\s*return\s+(I_\w+);",
                            block_of(menu, "static enum icon digi_icon(", "\n}")))
    names = dict(re.findall(r"p\s*==\s*(P_\w+)\s*\?\s*tr\((STR_\w+)\)",
                            block_of(menu, "digi_tile_name(int r)", "\n}")))
    modes = re.findall(r"\{\s*(STR_\w+),\s*STR_\w+,\s*(P_\w+)\s*\}", block_of(nav, "menu_digi_modes[MENU_DIGI_N] = {", "};"))
    n = int(re.search(r"#define\s+MENU_DIGI_N\s+(\d+)", read(src, "app/menu_nav.h")).group(1))
    check(len(modes) == n, "%d DIGITAL modes read (%d)" % (n, len(modes)))
    for name, page in modes:
        out.append(("DIGITAL", names.get(page, name), icons.get(page, "(default)"), page))
    return out


def check_names(src):
    en = english(src)
    seen = {}
    for where, name, icon, page in all_tiles(src):
        text = en.get(name, name)
        if text in seen and seen[text][1] != page:
            check(False, "%s's %r opens %s, but %s's %r opens %s" % (where, text, page, seen[text][0], text,
                                                                  seen[text][1]))
        else:
            check(True, "")
            seen.setdefault(text, (where, page))


def check_icons(src):
    menu = nocomment(read(src, "app/menu_ui.c"))
    tiles = all_tiles(src)
    seen = {}
    for where, name, icon, page in tiles:
        check(icon != "(default)", "%s's %s has its own case in digi_icon" % (where, page))
        if icon in seen and seen[icon][1] != page:
            check(False, "%s's %s (%s) and %s's %s (%s) share the picture %s"
                  % (where, name, page, seen[icon][0], seen[icon][2], seen[icon][1], icon))
        else:
            check(True, "")
            seen.setdefault(icon, (where, page, name))
    drawn = set(re.findall(r"case\s+(I_\w+)\s*:", menu))
    for icon in sorted(seen):
        if icon != "(default)":
            check(icon in drawn, "the picture %s has its own drawing (a case in draw_icon/draw_digi_icon)" % icon)


VOICE_APPS = ("FREEDV",)                # digital voice: their section is DV's


def built_apps(src):
    """the apps a release carries: src/Makefile's APPS and pages.mk's PAGE_APPS"""
    m = re.search(r"^APPS\s*:=\s*((?:.*\\\n)*.*)$", read(src, "Makefile"), re.M)
    p = re.findall(r"^(?:TX_)?PAGE_APPS\s*:=\s*(.*)$", read(src, "apps/pages.mk"), re.M)
    return re.findall(r"apps/(\w+)\.BIN", m.group(1)) + " ".join(p).split() if m and p else []


def check_apps(src):
    menu = nocomment(read(src, "app/menu_ui.c"))
    nav = nocomment(read(src, "app/menu_nav.c"))
    apps_ui = nocomment(read(src, "app/apps_ui.c"))
    table = re.findall(r"\{\s*(P_\w+),\s*(SDP_APP_\w+),\s*STR_\w+\s*\}",
                       block_of(nocomment(read(src, "app/app_tiles.c")), "struct app_tile tiles[] = {", "};"))
    sdp = dict(re.findall(r'#define\s+(SDP_APP_\w+)\s+"([^"]+)"', read(src, "fs/sd_paths.h")))
    page_of = {}
    for page, name in table:
        f = sdp.get(name, name)
        check(f not in page_of and page not in page_of.values(), "%s and %s: once in app_tiles.c" % (f, page))
        page_of[f] = page
    built = built_apps(src)
    check(len(built) >= 11, "the apps src/Makefile builds read (%d)" % len(built))
    check(len(set(built)) == len(built), "an app is built once")
    sections = [re.findall(r"P_\w+", g) for g in re.findall(r"\{([^{}]*)\}", block_of(
        nav, "menu_digi_tiles[MENU_DIGI_PAGES][MENU_TILES] = {", "};"))]
    dv = int(define(read(src, "app/menu_nav.h"), "MENU_DIGI_DV") or -1)
    tiles = all_tiles(src)
    for a in built:
        page = page_of.get(a + ".BIN")
        check(page is not None, "%s.BIN has a tile (a line in app_tiles.c), not only a row in APPS" % a)
        at = [g for g, s in enumerate(sections) if page in s]
        check(len(at) == 1, "%s.BIN's tile (%s) is in one section of DIGITAL's" % (a, page))
        icons = set(t[2] for t in tiles if t[3] == page)
        check(len(icons) == 1 and "(default)" not in icons, "%s.BIN has a picture of its own (%s)"
              % (a, ", ".join(sorted(icons)) or "no tile"))
        check(not any(t[2] in icons and t[3] != page for t in tiles), "%s.BIN shares its picture with no other tile" % a)
        if a in VOICE_APPS:
            check(at == [dv], "%s.BIN, digital voice, is in the DV section" % a)
    for f in page_of:
        check(f[:-4] in built, "app_tiles.c's %s is an app src/Makefile builds" % f)
    check("menu_ui_app_icon(box, e->file)" in apps_ui and "digi_icon((enum page)t->page) : I_APPS" in
          block_of(menu, "void menu_ui_app_icon(", "\n}"), "the APPS list draws the tile's picture by each row's file")


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(here), "src")
    check_heard(src)
    check_voice(src)
    check_own_menu(src)
    check_names(src)
    check_icons(src)
    check_apps(src)
    print("test_menu_tiles: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
