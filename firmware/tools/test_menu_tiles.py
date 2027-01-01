#!/usr/bin/env python3
"""MENU's tiles and SET > Function's rows say what they do, as a test.

    python3 tools/test_menu_tiles.py [SRC]

Reads the sources (SRC, default src/ next to this folder); builds and runs
nothing. The checks (the pages and icons audit, 2026-12-24; MENU as
folders, 2027-01-01):

  - SET > Function > Heard Map is greyed "not yet" while heard_run.c's
    fetch is a stub (HEARD_FETCH_WIRED 0): the row is in func_not_yet, and
    its ON/OFF value and its toggle are built only when the fetch is wired,
    so it can never be turned ON to show a map that draws nothing.
  - MENU's own page is its nine folders and SET; every place of every
    tile page (menu_nav.c menu_tiles) holds a page, SCOPE, CD or nothing;
    every tile has a name and a picture (a folder's, menu_ui.c tile_defs',
    or a mode's: menu_modes and digi_icon), so none is left with nothing
    behind it; nothing has two tiles; RADIO's VOICE MEM tile opens the
    voice memories (REC MIC and SEND, stock's TX voice memories' place).
  - The operator's own menu (menu_lay.c) starts from the same table: it
    has none of its own that could differ.
  - Two tiles with the same name (as en.txt shows it) open the same page:
    KEYER SET and KEYER's CW memories are KEY SET and CW MEM.
  - Tiles that open different pages have different pictures (SSTV and
    PICTURE, WL GW and DV GW, DIGITAL and PRESETS were shared; a folder
    and the SET cog and DV's SETTINGS differ too), every picture a tile
    uses has its own drawing (a case in draw_icon or draw_digi_icon), and
    every mode has its own case in digi_icon, none left to the default.
  - Every app src/Makefile builds (APPS, PAGE_APPS; the template is no
    app of a release) has its place (Bruce, 2026-12-25: "make sure the new
    apps all have icons and are added to the section they pertain to"): one
    line in app_tiles.c, whose page is a tile of one folder (menu_tiles)
    with a picture of its own, shared with no other tile; a voice app's
    folder is DV; and no line without an app. The APPS list draws the same
    picture.
  - SET > App Settings (menu_nav.c app_sets) has a row for every app whose
    page has settings in a view of its own (a kit_page with setup, apps/kit/
    kit_page.h), and every row is such an app or a page of ShackBox's that
    menu_ui.c knows how to show on its settings (view_show): "all setting
    pages for any app is also a field in the settings page" (Bruce,
    2027-01-01). A row that nothing can open on its settings, or an app's
    SETUP that SET does not list, fails.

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


ITEM = r"(?:P|MI)_\w+"


def nav_tiles(nav):
    """menu_nav.c's menu_tiles: [(tile page, [item, ...])], MENU's first"""
    table = block_of(nav, "menu_tiles[MENU_TP_N][MENU_TILES] = {", "};")
    return [(tp, re.findall(r"\b" + ITEM + r"\b", items)) for tp, items in
            re.findall(r"\[(TP_\w+)\]\s*=\s*\{([^{}]*)\}", table)]


def tile_defs(menu):
    """menu_ui.c's tile_defs: {item: (name key or "0", icon)}"""
    table = block_of(menu, "tile_defs[] = {", "};")
    return {item: (name, icon) for item, name, icon in
            re.findall(r"\{\s*(" + ITEM + r"),\s*(STR_\w+|0),\s*(I_\w+)\s*\}", table)}


def folders(nav):
    """menu_nav.c's menu_folders: {page: (first tile page, how many, name key)}"""
    table = block_of(nav, "menu_folders[MENU_FOLDERS_N] = {", "};")
    return {page: (tp, int(n), name) for page, tp, n, name in
            re.findall(r"\{\s*(P_F_\w+),\s*(TP_\w+),\s*(\d+),\s*(STR_\w+),\s*STR_\w+\s*\}", table)}


def modes(src, nav):
    """menu_nav.c's menu_modes: [(name key, page)]"""
    out = re.findall(r"\{\s*(STR_\w+),\s*STR_\w+,\s*(P_\w+)\s*\}", block_of(nav, "menu_modes[MENU_MODES_N] = {", "};"))
    n = int(re.search(r"#define\s+MENU_MODES_N\s+(\d+)", read(src, "app/menu_nav.h")).group(1))
    check(len(out) == n, "%d modes read (%d)" % (n, len(out)))
    return out


def pages(src):
    """menu_nav.h's enum page"""
    return set(re.findall(r"\bP_\w+", block_of(nocomment(read(src, "app/menu_nav.h")), "enum page {", "};")))


def check_tiles(src):
    menu = nocomment(read(src, "app/menu_ui.c"))
    nav = nocomment(read(src, "app/menu_nav.c"))
    tiles = nav_tiles(nav)
    defs, fold, known = tile_defs(menu), folders(nav), pages(src)
    mode_pages = set(page for _, page in modes(src, nav))
    check(len(tiles) >= 10 and tiles[0][0] == "TP_MENU", "the tile pages read, MENU's first (%d)" % len(tiles))
    check(all(len(items) == 10 for _, items in tiles), "ten places a tile page")
    if tiles:
        check(tiles[0][1] == sorted(fold, key=lambda f: list(fold).index(f)) + ["P_SET"],
              "MENU's page is its folders and SET: %s" % ", ".join(tiles[0][1]))
    check(len(fold) == 9, "nine folders (%d)" % len(fold))
    seen = {}
    for tp, items in tiles:
        for item in items:
            if item == "P_NONE":
                continue
            check(item in known or item in ("MI_SCOPE", "MI_CD"), "%s: %s is a page, SCOPE or CD" % (tp, item))
            check(item not in seen, "%s has one tile (%s and %s)" % (item, seen.get(item), tp))
            seen[item] = tp
            check(item in fold or item in defs or item in mode_pages,
                  "%s's %s has a name and a picture (a folder, tile_defs, or a mode)" % (tp, item))
    for page, (tp, n, _) in fold.items():
        check(page in defs and defs[page][0] == "0", "folder %s has its picture in tile_defs, its name menu_nav.c's" % page)
        check(tp in [t for t, _ in tiles], "folder %s's tile page %s is in menu_tiles" % (page, tp))
    voice = defs.get("P_VMEM")
    check(voice is not None and seen.get("P_VMEM") == "TP_RADIO",
          "VOICE MEM (P_VMEM, the voice memories) has its tile in RADIO, not a dimmed \"not yet\"")
    check("P_KEYSET" in defs and seen.get("P_KEYSET") == "TP_CW", "KEY SET (the keyer's settings) is a tile of CW")
    check("P_DVSETS" in defs and seen.get("P_DVSETS") in ("TP_DV", "TP_DV2"), "DV's SETTINGS is a tile of DV")


def check_own_menu(src):
    """menu_lay.c starts from menu_nav.c's table: no table of its own"""
    lay = nocomment(read(src, "app/menu_lay.c"))
    check("return menu_tiles[slot / MENU_TILES][slot % MENU_TILES];" in block_of(lay, "int ml_default_at(int slot)", "\n}"),
          "menu_lay.c's built-in menu is menu_nav.c's menu_tiles, place by place")
    check(re.search(r"\[MENU_TILES\]\s*=\s*\{", lay) is None, "menu_lay.c has no table of tiles of its own")
    check("ML_PAGES" in read(src, "app/menu_lay.h") and re.search(r"#define\s+ML_PAGES\s+MENU_TP_N\b", read(src, "app/menu_lay.h"))
          is not None, "the operator's menu has menu_nav.h's tile pages (ML_PAGES is MENU_TP_N)")


def english(src):
    """en.txt's KEY=text, keyed by STR_KEY"""
    out = {}
    for line in read(src, "ui/lang/en.txt").splitlines():
        if line and not line.startswith("#") and "=" in line:
            k, v = line.split("=", 1)
            out["STR_" + k] = v
    return out


def all_tiles(src):
    """every tile: [(where, name key, icon, what it opens)]: a folder's
    name menu_nav.c's, tile_defs' names and pictures, else a mode's name
    (mode_tile_name) and picture (digi_icon)"""
    menu = nocomment(read(src, "app/menu_ui.c"))
    nav = nocomment(read(src, "app/menu_nav.c"))
    defs, fold = tile_defs(menu), folders(nav)
    icons = dict(re.findall(r"case\s+(P_\w+):\s*return\s+(I_\w+);",
                            block_of(menu, "static enum icon digi_icon(", "\n}")))
    short = dict(re.findall(r"p\s*==\s*(P_\w+)\s*\?\s*tr\((STR_\w+)\)",
                            block_of(menu, "mode_tile_name(int r)", "\n}")))
    mode_name = dict((page, name) for name, page in modes(src, nav))
    out = []
    for tp, items in nav_tiles(nav):
        for item in items:
            if item == "P_NONE":
                continue
            if item in fold:
                out.append((tp, fold[item][2], defs.get(item, ("0", "(none)"))[1], item))
            elif item in defs:
                out.append((tp, defs[item][0], defs[item][1], item))
            else:
                out.append((tp, short.get(item, mode_name.get(item, item)), icons.get(item, "(default)"), item))
    return out


def check_names(src):
    en = english(src)
    seen = {}
    for where, name, icon, page in all_tiles(src):
        text = en.get(name, name)
        check(name in en, "%s's %s has a name en.txt shows (%s)" % (where, page, name))
        if text in seen and seen[text][1] != page:
            check(False, "%s's %r opens %s, but %s's %r opens %s" % (where, text, page, seen[text][0], text,
                                                                  seen[text][1]))
        else:
            check(True, "")
            seen.setdefault(text, (where, page))


def check_icons(src):
    menu = nocomment(read(src, "app/menu_ui.c"))
    tiles = all_tiles(src)
    check(len(tiles) >= 80, "the tiles read (%d)" % len(tiles))
    seen = {}
    for where, name, icon, page in tiles:
        check(icon not in ("(default)", "(none)"), "%s's %s has a picture of its own (tile_defs, or a case in digi_icon)"
              % (where, page))
        if icon in seen and seen[icon][1] != page:
            check(False, "%s's %s (%s) and %s's %s (%s) share the picture %s"
                  % (where, name, page, seen[icon][0], seen[icon][2], seen[icon][1], icon))
        else:
            check(True, "")
            seen.setdefault(icon, (where, page, name))
    drawn = set(re.findall(r"case\s+(I_\w+)\s*:", menu))
    for icon in sorted(seen):
        if icon not in ("(default)", "(none)"):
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
    sections = nav_tiles(nav)[1:]       # the folders' tile pages (MENU's own page holds the folders)
    tiles = all_tiles(src)
    for a in built:
        page = page_of.get(a + ".BIN")
        check(page is not None, "%s.BIN has a tile (a line in app_tiles.c), not only a row in APPS" % a)
        at = [tp for tp, items in sections if page in items]
        check(len(at) == 1, "%s.BIN's tile (%s) is in one folder of MENU's" % (a, page))
        icons = set(t[2] for t in tiles if t[3] == page)
        check(len(icons) == 1 and "(default)" not in icons, "%s.BIN has a picture of its own (%s)"
              % (a, ", ".join(sorted(icons)) or "no tile"))
        check(not any(t[2] in icons and t[3] != page for t in tiles), "%s.BIN shares its picture with no other tile" % a)
        if a in VOICE_APPS:
            check(len(at) == 1 and at[0] in ("TP_DV", "TP_DV2"), "%s.BIN, digital voice, is in the DV folder" % a)
    for f in page_of:
        check(f[:-4] in built, "app_tiles.c's %s is an app src/Makefile builds" % f)
    check("menu_ui_app_icon(box, e->file)" in apps_ui and "digi_icon((enum page)t->page) : I_APPS" in
          block_of(menu, "void menu_ui_app_icon(", "\n}"), "the APPS list draws the tile's picture by each row's file")


def link_list(nav, name):
    """menu_nav.c's list of links @name: [(page, view)], its L_* lines read out"""
    lines = dict((n, (page, view)) for n, page, view in
                 re.findall(r"#define\s+(L_\w+)\s+\{\s*(P_\w+)\s*,\s*(\w+)", nav))
    out = []
    body = block_of(nav, "struct link %s[] = {" % name, "};")
    for m in re.finditer(r"\{\s*(P_\w+)\s*,\s*(\w+)\s*,|\b(L_\w+)\b", body):
        if m.group(3):
            page, view = lines.get(m.group(3), (None, None))
        else:
            page, view = m.group(1), m.group(2)
        out.append((page, view))
    return out


def check_app_settings(src):
    nav = nocomment(read(src, "app/menu_nav.c"))
    menu = nocomment(read(src, "app/menu_ui.c"))
    rows = link_list(nav, "app_sets")
    check(len(rows) >= 8 and all(p for p, _ in rows), "SET > App Settings' rows read (%d)" % len(rows))
    check(all(v not in ("0", "MENU_VIEW_NONE") for _, v in rows), "each row opens its page on a view")
    check(len(set(rows)) == len(rows), "no row twice")
    table = re.findall(r"\{\s*(P_\w+),\s*(SDP_APP_\w+),\s*STR_\w+\s*\}",
                       block_of(nocomment(read(src, "app/app_tiles.c")), "struct app_tile tiles[] = {", "};"))
    sdp = dict(re.findall(r'#define\s+(SDP_APP_\w+)\s+"([^"]+)"', read(src, "fs/sd_paths.h")))
    page_of = dict((sdp.get(name, name), page) for page, name in table)
    # the apps: the page of each (its app_def's name is its file's), and whether its kit_page has setup
    has_setup = {}
    apps = os.path.join(src, "apps")
    for d in sorted(os.listdir(apps)):
        for f in sorted(os.listdir(os.path.join(apps, d))) if os.path.isdir(os.path.join(apps, d)) else []:
            if not f.endswith(".c") or d == "kit":
                continue
            code = nocomment(read(src, "apps/%s/%s" % (d, f)))
            page = re.search(r"struct\s+kit_page\s+\w+\s*=\s*\{(.*?)\};", code, re.S)
            name = re.search(r"struct\s+app_def\s+app_def\s*=\s*\{.*?\.name\s*=\s*\"(\w+)\"", code, re.S)
            if page and name:
                has_setup[name.group(1) + ".BIN"] = re.search(r"\.setup\s*=", page.group(1)) is not None
    check(len(has_setup) >= 20, "the page apps read (%d)" % len(has_setup))
    listed = set(p for p, _ in rows)
    for f, setup in sorted(has_setup.items()):
        page = page_of.get(f)
        if setup:
            check(page in listed, "%s has a SETUP of its own (kit_page setup): a row of SET > App Settings (%s)" % (f, page))
    shown = block_of(menu, "static void view_show(", "\n}")
    watched = block_of(menu, "static int view_open(", "\n}")
    for page, view in rows:
        files = [f for f, p in page_of.items() if p == page]
        if files:                       # a card app: its own kit_page shows its settings
            check(has_setup.get(files[0]) is True, "App Settings' %s is %s: its kit_page has setup" % (page, files[0]))
            check(page not in shown, "%s is a card app: app_go.c hands it the view, view_show does not" % page)
        else:                           # a page of ShackBox's: menu_ui.c shows it on them
            check(re.search(r"p\s*==\s*%s\b" % page, shown) is not None,
                  "App Settings' %s (%s): menu_ui.c's view_show opens it on its settings" % (page, view))
    check("view=setup" in nocomment(read(src, "app/app_go.c")) and "\"view\"" in nocomment(read(src, "apps/kit/kit_page.c")),
          "a card app is handed view=setup, and the kit's page reads it")
    # a page whose settings close (a panel over it) is left with them: every page view_open names is shown by view_show
    for page in re.findall(r"p\s*==\s*(P_\w+)", watched):
        check(re.search(r"p\s*==\s*%s\b" % page, shown) is not None, "%s is watched for its settings closing: view_show opens them" % page)
    # DV's SETTINGS: its rows with a view are rows of App Settings too
    for page, view in link_list(nav, "dv_sets"):
        if view not in ("0", "MENU_VIEW_NONE"):
            check((page, view) in rows, "DV's SETTINGS' %s %s is in SET > App Settings too" % (page, view))


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(here), "src")
    check_heard(src)
    check_tiles(src)
    check_own_menu(src)
    check_names(src)
    check_icons(src)
    check_apps(src)
    check_app_settings(src)
    print("test_menu_tiles: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
