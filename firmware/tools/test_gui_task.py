#!/usr/bin/env python3
"""LVGL belongs to the gui task: what other tasks want on the screen is
asked for and drawn by it (menu_ui_ask, menu_ui_note_ask, qso_entry_ask).
A console command that drew by itself ran 3.7 kB past the remote task's
stack. The sources read: no drawing call in the consoles' files, and the
radio task (main.c's dsp_task) draws no badge."""
import re
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parent.parent / "src"
DRAWS = re.compile(r"\b(lv_(?!async)\w+|menu_ui_(?:note|note_in|show)|qso_offer(?:_from_radio)?|qso_entry_close|"
                   r"ui_popup_(?:push|close|close_all)|radio_ui_toast|dv_send_badge)\s*\(")
checks = failed = 0


def ok(c, what):
    global checks, failed
    checks += 1
    if not c:
        failed += 1
        print("FAIL", what)


def code(p):
    s = re.sub(r"/\*.*?\*/", " ", p.read_text(encoding="utf-8"), flags=re.S)
    return re.sub(r'"(?:\\.|[^"\\\n])*"', '""', re.sub(r"//.*", "", s))


for f in [SRC / "app/ui_cmd.c"] + sorted((SRC / "remote").glob("*.c")) + sorted((SRC / "app").glob("*_cmd.c")):
    if f.name == "ui_cmd.c" and f.parent.name != "app":
        continue
    ok(not DRAWS.findall(code(f)), "%s draws: %s" % (f.name, ", ".join(DRAWS.findall(code(f)))))
m = re.search(r"static void dsp_task\(void \*arg\)\n\{(.*?)\n\}", code(SRC / "app/main.c"), re.S)
ok(m and not DRAWS.findall(m.group(1)), "main.c: dsp_task draws")
upd = code(SRC / "app/menu_ui.c")
ok("qso_entry_poll();" in upd and "note_asked" in upd, "menu_ui_update takes what was asked")
print("test_gui_task: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
