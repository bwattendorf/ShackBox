#!/usr/bin/env python3
"""The console's "ui open NAME" only navigates, as a test.

    python3 tools/test_ui_open.py [SRC]

Reads the sources (SRC, default src/ next to this folder); builds and runs
nothing. tests/test_menu_nav.c checks the names (menu_nav_find): every
page by its name, nothing a touch could not open, a word that would send
or start anything refused. This checks the code between the console and
the page, so that "ui open" can never reach a transmit action, press a
key or a touch on a page, or change a setting:

  - cmd_ui's "open" branch calls cmd_open only;
  - cmd_open and say_page_names call the name lookup, menu_ui_ask, say
    and the text helpers only (no inject_put: no touch, key or dial);
  - menu_ui_ask only stores the page asked;
  - open_asked (the gui task's side) closes popups and a question over
    the page, sets the folder's tile page asked for, and asks for the
    page with want_top(), which only notes the page and that it was
    opened from nowhere (EXIT on it goes where menu_nav.c's table says):
    the same as a touch on its tile, nothing pressed on it;
  - menu_ui_update takes the page asked to open_asked only;
  - menu_ui_back_from_app (the radio starting again after a card app:
    main.c) looks up the page the app was started from and asks for it the
    same way, through menu_ui_ask; the list's row it notes is only picked.

Prints "test_ui_open: N checks, M failed" as the C tests do (src/Makefile).
"""
import os
import re
import sys

checks = 0
failed = 0

KEYWORDS = {"if", "for", "while", "switch", "return", "sizeof"}


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print("FAILED: " + what)


def body(text, name):
    """the body of C function @name (from its definition's '{' to the
    matching '}'), or None"""
    m = re.search(r"^[a-z][^\n;]*\b" + re.escape(name) + r"\([^;{]*\)\s*\{", text, re.M)
    if not m:
        return None
    i, depth = m.end(), 1
    while i < len(text) and depth:
        depth += {"{": 1, "}": -1}.get(text[i], 0)
        i += 1
    return text[m.end():i - 1]


def nocomment(code):
    """@code without its comments and with its strings emptied"""
    code = re.sub(r"/\*.*?\*/", " ", code, flags=re.S)
    return re.sub(r'"(\\.|[^"\\])*"', '""', code)


def calls(code):
    """the names called in @code, comments and strings left out"""
    code = re.sub(r"/\*.*?\*/", " ", code, flags=re.S)
    code = re.sub(r'"(\\.|[^"\\])*"', '""', code)
    return {c for c in re.findall(r"\b([A-Za-z_]\w*)\s*\(", code) if c not in KEYWORDS}


def only(code, allowed, what):
    if code is None:
        check(False, what + ": not found")
        return
    extra = calls(code) - set(allowed)
    check(not extra, "%s calls only %s; also: %s" % (what, ", ".join(sorted(allowed)), ", ".join(sorted(extra))))


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src")
    ui_cmd = open(os.path.join(src, "app", "ui_cmd.c"), encoding="utf-8").read()
    menu_ui = open(os.path.join(src, "app", "menu_ui.c"), encoding="utf-8").read()

    # the console's side (the remote task)
    cmd_ui = body(ui_cmd, "cmd_ui")
    check(cmd_ui is not None, "cmd_ui found")
    m = re.search(r'if \(same_text\(argv\[0\], "open"\)\)\s*(?:/\*.*?\*/)?\s*return (\w+)\(argc, argv\);', cmd_ui or "")
    check(m is not None and m.group(1) == "cmd_open", 'cmd_ui: "open" goes to cmd_open alone')
    only(body(ui_cmd, "cmd_open"), {"say_page_names", "format", "menu_nav_find", "menu_ui_ask", "say"}, "cmd_open")
    only(body(ui_cmd, "say_page_names"), {"menu_nav_open_name", "strlen", "say", "format"}, "say_page_names")
    check("inject_put" not in (body(ui_cmd, "cmd_open") or "x") + (body(ui_cmd, "say_page_names") or "x"),
          "ui open makes no touch, key or dial")

    # the gui task's side
    ask = body(menu_ui, "menu_ui_ask")
    only(ask, set(), "menu_ui_ask")
    check(ask is not None and re.search(r"\basked\s*=", ask) is not None, "menu_ui_ask stores the page asked")
    only(body(menu_ui, "open_asked"), {"ui_popup_close_all", "ask_close", "want_top"}, "open_asked")
    only(body(menu_ui, "want_top"), set(), "want_top")
    wt = nocomment(body(menu_ui, "want_top") or "")
    check(re.sub(r"\s+", " ", wt).strip() == "pg.want = p; pg.nav = NAV_TOP;", "want_top only notes the page and how it is come to")
    oa = body(menu_ui, "open_asked") or ""
    check(re.search(r"\bemg_by_key\s*=\s*0;", oa) is not None, "open_asked: EMERGENCY on its confirm screen")
    upd = body(menu_ui, "menu_ui_update") or ""
    uses = [ln.strip() for ln in nocomment(upd).splitlines() if re.search(r"\basked\b|\bif \(a\)|open_asked\(", ln)]
    check(any(ln.startswith("open_asked(") for ln in uses), "menu_ui_update takes the page asked to open_asked")
    check(all(re.fullmatch(r"int a = asked;|if \(a\) \{|asked = 0;|open_asked\(.*\);", ln) for ln in uses),
          "menu_ui_update does nothing else with it: " + " | ".join(uses))
    word = r"\basked\b"
    check(len(re.findall(word, nocomment(menu_ui))) == len(re.findall(word, nocomment((ask or "") + upd))) + 1,
          "asked is read and written in menu_ui_ask and menu_ui_update only")
    # back from a card app: the page looked up, and asked for as `ui open` asks
    only(body(menu_ui, "menu_ui_back_from_app"), {"app_tile_back", "app_tile_back_row", "menu_ui_ask"},
         "menu_ui_back_from_app")

    # the setup wizard at a power-up (app/setup_ui.c setup_ui_poll): it only
    # asks for its page, as `ui open` does (menu_ui_ask(P_SETUP, 0)), after
    # reading what it needs to decide; and the gui task polls it, after the
    # region's poll (the plan it shows is decided)
    setup_ui = open(os.path.join(src, "app", "setup_ui.c"), encoding="utf-8").read()
    main_c = open(os.path.join(src, "app", "main.c"), encoding="utf-8").read()
    poll = body(setup_ui, "setup_ui_poll")
    only(poll, {"settings_ready", "radio_region_get", "menu_ui_is_open", "SETTINGS_FIELD", "setup_wiz_at_start",
                "apps_back", "LOGI", "menu_ui_ask"}, "setup_ui_poll")
    check(poll is not None and re.findall(r"\bmenu_ui_ask\(([^)]*)\)", poll) == ["P_SETUP, 0"],
          "setup_ui_poll asks for the wizard's page alone, as ui open does")
    gui = nocomment(body(main_c, "gui_task") or "")
    i_region, i_setup = gui.find("radio_region_poll("), gui.find("setup_ui_poll(")
    check(0 <= i_region < i_setup, "gui_task polls the setup wizard, after the region")

    print("test_ui_open: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
