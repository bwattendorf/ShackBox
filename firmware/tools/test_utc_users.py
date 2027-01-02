#!/usr/bin/env python3
"""Who may use a clock chip's time (src/app/utc_clock.h).

    python3 tools/test_utc_users.py [SRC]

utc_clock_get(), utc_clock_unix() and the texts made of them may give the
clock chip's time, which can be wrong (its clock changed in stock firmware)
until the GPS comes. So every file that calls them is listed here with why
that is good enough. What transmits on the UTC clock, checks a certificate
or a version's date, follows a satellite or reports to others must ask the
GPS alone, and is checked to do so: naming utc_clock there fails, and so
does any new caller until it is thought about and listed.

Prints "test_utc_users: N checks, M failed" as the C tests do.
"""
import re
import sys
from pathlib import Path

ALLOWED = {
    "app/utc_clock.c": "it is here",
    "app/main.c": "utc_clock_poll, the gui task's",
    "app/menu_ui.c": "SET > Time Set: shown, with where it is from",
    "app/setup_ui.c": "the setup wizard's clock page: shown",
    "app/world_ui.c": "the world map's clocks and the sun: shown",
    "app/world_draw.c": "the sun on the world map: shown",
    "app/radio_ui.c": "the status bar's clock: shown",
    "app/call_alert_ui.c": "when somebody called us: shown, on this radio's screen only",
    "app/hotspot.c": "when a call was heard: shown",
    "app/hotspot_ui.c": "a list's age in days: shown",
    "app/hs_live_ui.c": "LIVE's clocks: shown",
    "app/hc_feed.c": "the HamClock web page's clock: shown",
    "app/qso_time.c": "a contact's time, source H: 'check time', not uploaded by itself",
    "app/station_feed.c": "the contest's contacts an hour: shown on the station page",
    "app/startup_cw.c": "the start-up Morse's date, the speaker only",
    "app/app_cmd.c": "handed to a card app as ShackBox's time (receive and show; js8 asks the GPS)",
    "app/app_go.c": "handed to a card app, the same",
    "app/apps_ui.c": "handed to a card app, the same",
}

# must not take it: (file, what it asks instead)
GPS_ONLY = [
    ("rtos/ontime.c", r"\bstruct gps_state \*v = &gps;"),           # the one rule: the GPS, else the network's or a PC's, never the chip
    ("app/ft8_rx.c", r"\bontime_day_ms\("),
    ("app/ft8_tx.c", r"\bft8_rx_utc_ms\("),
    ("app/wspr_tx.c", r"\bft8_rx_utc_ms\("),
    ("apps/js8/js8_app.c", r"\bontime_day_ms\("),
    ("app/js8_tx.c", r"\bjs8_utc_ms\("),
    ("apps/weak/jt9_tx.c", r"\bontime_day_ms\("),
    ("app/upd_run.c", r"\btimeset_ok\(&gps"),
    ("apps/sat/sat_trk.c", r"\bontime_unix_ms\("),
    ("app/pskrep_run.c", r"\btimeset_unix\(&gps"),
    ("app/fd_ui.c", r"\btimeset_unix\(&gps"),
    ("app/macro_ui.c", r"\btimeset_unix\(&gps"),
    ("app/timeset.c", r"\btimeset_ok\("),
]
USE = re.compile(r"\butc_clock_(?!poll\b)\w+\s*\(|\"utc_clock\.h\"")

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("test_utc_users: FAIL: " + what)


def main():
    src = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "src"
    users = set()
    for top in ("app", "apps", "drivers", "modes", "remote", "rtos", "ui", "wifi", "lib", "dsp"):
        for f in sorted((src / top).rglob("*.c")):
            if USE.search(f.read_text(encoding="utf-8", errors="replace")):
                users.add(f.relative_to(src).as_posix())
    for f in sorted(users | set(ALLOWED)):
        ok(f in ALLOWED, f + " uses the clock chip's time: is that good enough? (list it here with why)")
        ok(f in users, f + " is listed and does not use utc_clock: take it out")
    for f, asks in GPS_ONLY:
        text = (src / f).read_text(encoding="utf-8", errors="replace")
        ok(f not in ALLOWED and "utc_clock" not in text, f + " must ask the GPS alone")
        ok(re.search(asks, text), f + " no longer asks the GPS as this test knows it: look again")
    ok(USE.search("    if (utc_clock_unix())"), "the checker finds a use")
    ok(not USE.search("    utc_clock_poll();"), "the poll alone is no use of the time")
    print("test_utc_users: %d checks, %d failed" % (checks, failed))
    return failed != 0


sys.exit(main())
