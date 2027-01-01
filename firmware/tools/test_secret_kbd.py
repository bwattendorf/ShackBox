#!/usr/bin/env python3
"""The password's keys (ui/secret_kbd.c) are for the radio's own screen
alone, and so are the PIN's (ui/entry.c's secret ones). While they are open the console gives no picture of the screen
(ui_private(), remote/transfer.c), but ShackBox's web page has its own ways
to it: the screen's mirror (wifi/web.c) and the browser's keyboard, which
types into an lv_keyboard (app/web_kbd_lv.c). So web.c and
the screen capture ask ui_private() first since AllStar's page (app/as_ui.c)
and EchoLink's (app/el_ui.c) open them in ShackBox itself; a card app that opens them links neither.

    python3 tools/test_secret_kbd.py

Reads the sources and the page apps' lists (apps/pages.mk). Prints
"test_secret_kbd N checks, M failed".
"""
import pathlib
import re
import sys

SRC = pathlib.Path(__file__).resolve().parent.parent / "src"
WEB = ("wifi/web.c", "app/web_kbd_lv.c", "wifi/netcon.c")
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print(f"test_secret_kbd: {what}")


def code(path):
    """@path's C without its comments"""
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", path.read_text(errors="replace"), flags=re.S)


def lists():
    """apps/pages.mk's variables, continued lines joined"""
    text = (SRC / "apps" / "pages.mk").read_text().replace("\\\n", " ")
    return dict(re.findall(r"^(\w+)\s*:?=\s*(.*)$", text, re.M))


def files(v, text, deep=0):
    """the words of @text, its variables' too"""
    if deep > 5:
        return []
    out = []
    for w in re.findall(r"\$\(\w+\)|[\w/.-]+", text):
        m = re.fullmatch(r"\$\((\w+)\)", w)
        out += files(v, v.get(m[1], ""), deep + 1) if m else [w]
    return out


def main():
    users = [p.relative_to(SRC).as_posix() for d in ("app", "apps", "ui", "gui", "wifi", "remote", "rtos", "lib")
             for p in sorted((SRC / d).rglob("*.c")) if re.search(r"ui_secret_kbd_open|ui_entry_open_secret", code(p))]
    users.remove("ui/secret_kbd.c")
    users.remove("ui/entry.c")
    check(users, "nobody opens the password's keys: is this test looking for the right name?")
    v = lists()
    v.update(dict(re.findall(r"^(KIT_WIFI_SRC|PAGE_KIT|KIT_SRC)\s*:?=\s*(.*)$",
                             (SRC / "Makefile").read_text().replace("\\\n", " "), re.M)))
    pages = {n[:-5]: files(v, t) for n, t in v.items() if n.endswith("_PAGE")}
    # ShackBox's own: AllStar's node password, EchoLink's, the hotspot networks'
    own = ("app/as_ui.c", "app/el_ui.c", "app/hsp_ui.c")
    for u in users:
        if u in own:
            continue
        check(u.startswith("apps/"), f"{u} opens the password's keys: ShackBox's web page would show them")
        by = [n for n, f in pages.items() if u in f]
        check(by, f"{u}: in no page app's list")
        for n in by:
            check("ui/secret_kbd.c" in pages[n], f"{n} asks for a secret without ui/secret_kbd.c: its ui_private() is always 0")
            for w in WEB:
                check(w not in pages[n], f"{n} links {w} and opens the password's keys")
    # ShackBox itself opens them (AllStar, EchoLink, Hotspot Passwords): its web page and its captures ask first
    web = code(SRC / "wifi" / "web.c")
    for f in ("changed_tiles", "fill_screen"):
        body = re.search(r"static \w+ " + f + r"\(struct conn \*c\)\s*\{(.*?)\n\}", web, re.S)
        check(body and re.search(r"if \(ui_private\(\)\)", body[1]), f"web.c's {f}() sends the screen without asking ui_private()")
        check(body and body[1].index("ui_private()") < re.search(r"tiles_take\(|encode_tile\(", body[1]).start(),
              f"web.c's {f}() asks ui_private() too late")
    check(len(re.findall(r"\(const (?:void|uint8_t) \*\)\(?FB", web)) == 2, "web.c reads the frame buffer in a new place: does it ask?")
    check(re.search(r"static int save\(void\)\s*\{.{0,400}?if \(ui_private\(\)\)", code(SRC / "app" / "capture.c"), re.S),
          "capture.c saves a picture without asking ui_private()")
    check("ui/secret_kbd.c" in (SRC / "Makefile").read_text() or "wildcard ui/*.c" in (SRC / "Makefile").read_text(),
          "ShackBox links no ui/secret_kbd.c")
    for f in own:
        ui = code(SRC / f)
        check(f in users, f"{f} no longer opens the password's keys")
        check(not re.search(r"\b(LOG[IWE]|say|log_write)\s*\(", ui), f"{f} logs")
        check(not re.search(r"\b(?:lv_\w*set_text\w*|text)\([^;]*cfg\.pw(?!\[0\] \?)", ui), f"{f} shows the password")
    # Hotspot Passwords: a server's password is only asked for (stars or "none"), the one typed only handed to the card
    hsp = code(SRC / "app" / "hsp_ui.c")
    check('p && p[0] ? "********"' in hsp, "hsp_ui.c: a password's row is no longer stars")
    done = re.search(r"static void pass_done\(const char \*t\)\s*\{(.*?)\n\}", hsp, re.S)
    check(done and not re.search(r"(?:set_text\w*|snprintf|text|note|put)\([^;]*\bt\b", done[1].replace("hs_card_pass_put(", "card(")),
          "hsp_ui.c shows or copies the password typed")
    # what makes them private, and what asks
    kbd = code(SRC / "ui" / "secret_kbd.c")
    check(not re.search(r"lv_(keyboard|textarea)_", kbd), "secret_kbd.c has an lv_keyboard: the web's finds it")
    check(not re.search(r"\b(LOG[IWE]|say|log_write)\s*\(", kbd), "secret_kbd.c logs")
    check(re.search(r"int ui_private\(void\)\s*\{[^}]*ui_entry_private\(\)", kbd),
          "ui_private() leaves out the PIN's keys (ui/entry.c)")
    check("lv_label_set_text(field" not in kbd, "the field's text copied to LVGL's heap")
    shot = code(SRC / "remote" / "transfer.c")
    check(len(re.findall(r"\bui_private\(\)", shot)) >= 2, "transfer.c gives a picture without asking ui_private()")
    print(f"test_secret_kbd {checks} checks, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
