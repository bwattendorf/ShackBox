#!/usr/bin/env python3
"""tools/app_port.py: it finds what an app may not name, passes what it
may, and this tree has no more and no less than tools/app_port_known.txt."""
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import app_port

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("test_app_port: FAILED: " + what)


SRC = app_port.ROOT / "src"
H = app_port.board_headers(SRC)
R = app_port.radio_names(SRC)
ok({"board.h", "radio.h", "dsp.h", "scope_rx.h", "fpga_link.h", "stage_mem.h"} <= H, "the board's headers are known")
ok({"radio_request", "radio_want_hz", "radio_audio_use"} <= R, "the radio's names are known")
ok("gps.h" not in H and "input.h" not in H, "the portable ones are not refused")
for text, want in [
    ('#include "radio.h"\n', "#include radio.h"),
    ('#include <board.h>\n', "#include board.h"),
    ('#include "../drivers/radio.h"\n', "#include radio.h"),
    ("void f(void) { x = radio.hz; }", "radio.hz"),
    ("void f(void) { radio_request(1, 2); }", "radio_request"),
    ("char *p = (char *)0x209E8000;", "0x209E8000"),
    ("char *p = (char *)RAM_LAUNCH;", "RAM_LAUNCH"),
    ("*(int *)0xFCFE3000u = 1;", "0xFCFE3000u"),
    ("void f(void) { settings_set(&s); }", "settings_set"),
    ("void f(void) { tx_guard_set_enabled(1); }", "tx_guard_set_enabled"),
    ("void f(void) { tx_guard_set_max_power(100); }", "tx_guard_set_max_power"),
    ("void f(void) { tx_enable_load(&s); }", "tx_enable_load"),
    ("void f(void) { dsp_start (a, b); }", "dsp_start"),
    ("void f(void) { fpga_word(1); }", "fpga_word"),
    ("void f(void) { wifi_set_on(1); }", "wifi_set_on"),
    ("void f(void) { wifi_file_poll(); }", "wifi_file_poll"),
    ("void f(void) { sl_Start(0, 0, 0); }", "sl_Start"),
    ("void f(void) { netcon_config(1, 0); }", "netcon_config"),
    ("void f(void) { tci_server_config(1, 1); }", "tci_server_config"),
]:
    ok(want in app_port.scan_text(text, H, R), "%r found in %r: %s" % (want, text, app_port.scan_text(text, H, R)))
for text in [
    '#include "app_kit.h"\n#include "kit_radio.h"\n#include "gps.h"\n#include "settings.h"\n#include "tx_guard.h"\n',
    "/* radio.hz and RAM_LAUNCH 0x209E8000 */ int a; // radio_request(1)\n",
    'say("radio.hz radio_request 0x209E8000");',
    "void f(void) { settings_get(&s); tx_guard_refusals(1, &w); kit_rx_tune(0, 518000, KIT_USB); }",
    '#include "errors.h"\n#include "shackbox_navtex.h"\n',
    '#include "kit_wifi.h"\nvoid f(void) { kit_wifi_start(); tcp_stream_open(h, 443, 1, 0); }',
    "static int f(int radio_mode) { return radio_mode; } struct app_def d = { .radio_poll = f };",
    "int scope; int radios; uint32_t h = 0x2000;",
]:
    ok(app_port.scan_text(text, H, R) == [], "%r passes: %s" % (text, app_port.scan_text(text, H, R)))
ok(app_port.problems({("a", "x")}, set()) != [], "a new name fails")
ok(app_port.problems(set(), {("a", "x")}) != [], "an entry no longer true fails")
ok(app_port.problems({("a", "x")}, {("a", "x")}) == [], "a known one passes")

# an app with Wi-Fi: the module's driver and task from the kit's own list
# (KIT_WIFI_SRC), and no server on the network, not one of APP.BIN's
mk = (SRC / "apps" / "pages.mk").read_text()
wifi = set(re.findall(r"\bwifi/\w+\.c\b", mk))
ok(wifi <= {"wifi/nwp.c", "wifi/nwp_pass.c", "wifi/wifi.c", "wifi/wifi_nets.c", "wifi/tcp_stream.c", "wifi/tcp_client.c", "wifi/udp_bcast.c",
            "wifi/wifi_roots.c"},
   "a page app links Wi-Fi's client parts only: %s" % sorted(wifi))
ok(mk.count("wifi/wifi.c") == 1 and mk.count("wifi/nwp.c") == 1, "wifi.c and nwp.c only in KIT_WIFI_SRC")
# each app with Wi-Fi answers the console's "wifi", so the check on a radio
# can ask every one whether it joined the network (#216)
mkl = re.sub(r"\\\n", " ", mk)
wl = re.search(r"^WL_SRC := (.*)$", mkl, re.M).group(1)
n_wifi = 0
for name, src in re.findall(r"^(\w+)_PAGE := (.*)$", mkl, re.M):
    src = src.replace("$(WL_SRC)", wl)
    if "$(KIT_WIFI_SRC)" in src:
        n_wifi += 1
        apps = re.findall(r"apps/\w+/\w+_app\.c", src)
        ok(any('{ "wifi", ' in (SRC / a).read_text() and "kit_wifi_cmd }" in (SRC / a).read_text() for a in apps),
           "%s links Wi-Fi but has no \"wifi\" console command: %s" % (name, apps))
ok(n_wifi >= 6, "the apps with Wi-Fi found: %d" % n_wifi)
kw = app_port.strip((SRC / "apps" / "kit" / "kit_wifi.c").read_text())
for f in ("netcon_config", "netcon_poll", "tci_server_config"):
    ok(re.search(r"^ABSENT \w+ %s\([^)]*\) \{(?: \(void\)\w+;)*(?: return 0;)? \}$" % f, kw, re.M) is not None,
       "kit_wifi.c %s: an empty stand-in" % f)
ok(re.search(r"\bwifi_(set|file_poll|scan)\w*\s*\(", kw) is None, "kit_wifi.c sets nothing and writes no WIFI.TXT")

files = app_port.sources(SRC)
ok(len(files) > 25, "the apps' sources found: %d" % len(files))
ok(not any("apps/kit/" in p.as_posix() for p in files), "the kit is this board's part")
for e in app_port.EXTRA:
    ok((SRC / e).exists(), "%s is there" % e)
# the AF/RF-SQL knob works in every app (#259): from the kit's one place, no app takes it for itself
# a page that tunes round a list of its own gives the radio back (#255)
for a in ("navtex", "wwv"):
    ok(".keep_tune = 0," in (SRC / ("apps/%s/%s_app.c" % (a, a))).read_text(), "%s: ShackBox comes back where it was" % a)
kit = (SRC / "apps/kit/app_kit.c").read_text()
ok(re.search(r"!app_def\.input \|\| !app_def\.input\(&e\)\) \{\s+if \(!kit_knob_input\(&e, &kit_knob_plain\)", kit) is not None,
   "app_kit.c: what an app with its own screen leaves goes to the knob")
ok("if (kit_knob_input(e, &knob_look))" in (SRC / "apps/kit/kit_page.c").read_text(), "kit_page.c: the knob first")
for p in files:
    ok(re.search(r"\bDIAL_AF\b|\bKEY_AF_PUSH\b", (app_port.ROOT / "src" / p).read_text(errors="replace")) is None,
       "%s leaves the AF/RF-SQL knob to the kit" % p)
linked = [p.relative_to(SRC).as_posix() for p in app_port.page_sources(SRC)]
ok("app/dig_ui.c" in linked and all(p in files for p in app_port.page_sources(SRC)), "app/'s part of the page apps too")
for b in app_port.problems(app_port.scan(SRC), app_port.known()):
    ok(False, b)
print("test_app_port: %d of the apps' files, %d names known" % (len(files), len(app_port.known())))
print("test_app_port: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
