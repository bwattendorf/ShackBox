#!/usr/bin/env python3
"""What must be on time asks one rule (src/rtos/ontime.h): the GPS's time,
else the network's while it is fresh and right enough, else a PC's given over
the USB cable while it is fresh, else none.
The rule itself is tests/test_ontime.c's; this reads the sources of those
who use it and checks, for each:

- its time function is the rule's, with no reading of the GPS of its own;
- no file of its family reads the GPS's clock, the clock chip's time or
  the GPS's earlier time (utc_clock.h), or the logbook's rule, for a slot;
- its page says when the time is the network's or the PC's, and when the PC's
  is too old.

And for all of them: the transmit guard and the transmit engine read no
clock at all, so a wrong time can choose a wrong moment but never a
transmission the guard would refuse.

    python3 tools/test_ontime_users.py [--root FIRMWARE]

Prints "test_ontime_users: N checks, M failed" as the other tests do.
"""
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if len(sys.argv) == 3 and sys.argv[1] == "--root":
    ROOT = sys.argv[2]
SRC = os.path.join(ROOT, "src")

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def read(path):
    try:
        with open(os.path.join(SRC, path), encoding="utf-8") as f:
            return f.read()
    except OSError:
        return None


def code(text):
    """@text without its comments and strings' contents"""
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    return re.sub(r'"(?:\\.|[^"\\])*"', '""', text)


def body(text, head):
    """the body of the function whose first line is @head; None: not there"""
    at = text.find("\n" + head + "\n{\n")
    if at < 0:
        return None
    end = text.find("\n}\n", at)
    return text[at + len(head) + 3:end]


# a time taken from the GPS directly, from the clock chip or the GPS's
# earlier time, or from the logbook's rule (the GPS's place, gps.fix and
# gps.lat_e6, is not a time)
CLOCK = re.compile(r"\bgps\.(hh|mm|ss|rmc_ms|time_ok|year|month|day)\b|\btimeset_(ok|unix)\s*\(|"
                   r"\bgps_utc_minutes\s*\(|\butc_clock_(get|unix)\s*\(|\bqso_time_now\s*\(")

# each user: its name; the file and first line of its time function and
# the rule's call in it; its family of files; in them, the calls of the
# logbook's rule that stamp a logged contact and are no slot's time; its
# page, and what shows that the page says whose time it is
USERS = [
    ("FT8, FT4, JT65, WSPR and Scout", "app/ft8_rx.c", "int32_t ft8_rx_utc_ms(void)", "ontime_day_ms()",
     ["app/ft8_*.c", "app/wspr_*.c", "app/scout*.c"], {"app/ft8_ui.c": 1},
     [("app/ft8_ui.c", ["ontime_pc_words(", "ontime_old_words("]),
      ("app/wspr_ui.c", ["ontime_pc_words(", "ontime_old_words("]),
      ("app/scout_ui.c", ["ontime_pc_words(", "ontime_old_words("])]),
    # JS8.BIN, a card app: its page has its texts in the file (sim/js8_fit.c draws them)
    ("JS8", "apps/js8/js8_app.c", "int32_t js8_utc_ms(void)", "ontime_day_ms()",
     ["app/js8_*.c", "apps/js8/*.c"], {},
     [("app/js8_ui.c", ["ontime_get(", "ONTIME_PC", "ONTIME_NET", "pc_old"])]),
    # JT9.BIN's minutes to send in, as JS8's (what it receives may run on the hand-over's time, rx_clock.h)
    ("JT9", "apps/weak/jt9_tx.c", "static int32_t utc_now(void)", "ontime_day_ms()",
     ["apps/weak/*.c"], {},
     [("apps/weak/weak_app.c", ["ontime_get(", "ONTIME_PC", "ONTIME_NET", "RX_T_PC_OLD"])]),
    ("the satellites", "apps/sat/sat_trk.c", "static int64_t utc_now(void)", "ontime_unix_ms()",
     ["apps/sat/*.c"], {},
     [("apps/sat/sat_ui.c", ["ontime_pc_words(", "ontime_old_words("])]),
    ("POTA", "app/pota_ui.c", "static int utc_now(uint32_t *date, uint32_t *time, unsigned *pc_min)", "ontime_get(",
     ["app/pota*.c"], {},
     [("app/pota_ui.c", ["ONTIME_PC", "STR_MENU_CLOCK_PC_SHORT", "ONTIME_NET", "ntp_words(", "ontime_old_words("])]),
]


def users():
    for name, path, head, call, family, logged, pages in USERS:
        text = read(path)
        fn = body(text, head) if text else None
        ok(fn is not None, "%s: %s has %s" % (name, path, head))
        if fn is not None:
            fn = code(fn)
            ok(call in fn, "%s: %s asks the rule (%s)" % (name, head, call))
            ok(not re.search(r"\bgps\b|\btimeset_|\butc_clock_|\bqso_time_", fn),
               "%s: %s reads no other clock" % (name, head))
        files = sorted(f for pat in family for f in glob.glob(os.path.join(SRC, pat)))
        ok(len(files) >= 2, "%s: its files are there (%d)" % (name, len(files)))
        for f in files:
            rel = os.path.relpath(f, SRC).replace(os.sep, "/")
            found = [m.group(0) for m in CLOCK.finditer(code(read(rel)))]
            allowed = logged.get(rel, 0)
            stamps = [x for x in found if x.startswith("qso_time_now")]
            ok(len(found) == len(stamps) and len(stamps) <= allowed,
               "%s: %s takes no time but the rule's (found %s)" % (name, rel, ", ".join(found) or "none"))
        for page, marks in pages:
            text = read(page)
            for mark in marks:
                ok(text is not None and mark in code(text), "%s: the page %s says whose time (%s)" % (name, page, mark))


def words():
    h = read("app/ontime_ui.h") or ""
    en = read("ui/lang/en.txt") or ""
    for key, text in (("MENU_CLOCK_PC", "PC time, %u min old"), ("MENU_CLOCK_PC_SHORT", "PC %u min"),
                      ("MENU_CLOCK_PC_OLD", "PC time too old: send it again")):
        ok("\n%s=%s\n" % (key, text) in en, "the text %s is \"%s\"" % (key, text))
        ok("STR_" + key + ")" in h, "app/ontime_ui.h uses %s" % key)
    ok("ontime_get(" in h and "ONTIME_PC" in h and "pc_old" in h, "app/ontime_ui.h asks the rule")
    ok("ONTIME_NET" in h and "ntp_words(" in h, "app/ontime_ui.h says the network's")
    ok("\nNTP_TEXTS=Network time, %u min old\\nNET %u min\\n" in en, "the network's words")


def network():
    """the network's time: who gives it, who may not, and what it must not touch"""
    givers = set()
    for top in ("app", "apps", "drivers", "modes", "remote", "rtos", "ui", "wifi", "lib", "dsp"):
        for f in glob.glob(os.path.join(SRC, top, "**", "*.c"), recursive=True):
            if re.search(r"\bontime_net_(give|clear)\s*\(", code(read(os.path.relpath(f, SRC)) or "")):
                givers.add(os.path.relpath(f, SRC).replace(os.sep, "/"))
    ok(givers == {"rtos/ontime.c", "app/qso_ntp.c"}, "only app/qso_ntp.c gives the network's time (%s)" % sorted(givers))
    for path in ("app/qso_ntp.c", "wifi/udp_ntp.c", "app/ntp_ui.c"):
        text = code(read(path) or "x tx_guard")
        ok(not re.search(r"tx_guard|gen_tx|radio_tx|radio_set|\bptt", text), "%s keys and tunes nothing" % path)
    ui = code(read("app/ntp_ui.c") or "")
    ok("ui_entry_web_enter_ok" not in ui, "a server's name is not entered from the web page")
    for top in ("remote", "wifi"):
        for f in glob.glob(os.path.join(SRC, top, "*.c")):
            ok("qso_ntp_set" not in code(read(os.path.relpath(f, SRC)) or ""), "%s does not set NTP" % os.path.basename(f))


def guard():
    """no clock in what decides and makes a transmission"""
    for path in ("drivers/tx_guard.c", "app/gen_tx.c"):
        text = read(path)
        ok(text is not None, "%s is there" % path)
        found = sorted(set(re.findall(r"gps|utc|timeset|ontime|rmc|rtc", text or "", flags=re.I)))
        ok(text is not None and not found, "%s reads no clock (found %s)" % (path, ", ".join(found) or "none"))
    rule = code(read("rtos/ontime.c") or "x tx_guard")
    ok(not re.search(r"tx_guard|gen_tx|radio_tx|\bkey", rule), "rtos/ontime.c keys, arms and refuses nothing")


def passed_on():
    """the PC's time goes along to a card app and back, and no other way (#278)"""
    r = code(read("remote/restart.c") or "")
    fn = body(r, "static void boot_again(const char *why, uint32_t magic)") or ""
    at = fn.find("ontime_pass_on(magic == REMOTE_APP_MAGIC ? ONTIME_TO_APP : ONTIME_TO_SHACKBOX)")
    ok(at > 0, "remote/restart.c passes the PC's time on")
    ok("if (ontime_pass_on && (magic == REMOTE_APP_MAGIC || magic == REMOTE_HOME_MAGIC))" in fn,
       "... to an app and back only: not at a restart or after a crash")
    ok(0 < fn.find("cpsid if") < at or 0 < fn.find("__asm__ volatile(") < at, "... with interrupts off")
    ok(at < fn.find("mmu_off()"), "... before the caches are written out")
    for path, to in (("app/main.c", "ONTIME_TO_SHACKBOX"), ("apps/kit/app_kit.c", "ONTIME_TO_APP")):
        fn = body(code(read(path) or ""), "static void card_ready(void)") or ""
        ok("ontime_arrive(%s);" % to in fn, "%s takes it" % path)


def main():
    users()
    passed_on()
    words()
    network()
    guard()
    print("test_ontime_users: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
