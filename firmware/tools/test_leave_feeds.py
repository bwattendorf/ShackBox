#!/usr/bin/env python3
"""The steps of leaving a program (rtos/remote_task.c leaving, app/main.c and
apps/kit/app_kit.c app_leaving) feed the watchdog often enough: between two
feeds the waits' longest times add up to less than the watchdog's limit, with
a second to spare. On the radio (2026-12-27) they had none, and a Wi-Fi module
slow to stop was called a hang."""
import os, re, sys

SRC = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src")
n = bad = 0


def check(ok, what):
    global n, bad
    n += 1
    if not ok:
        bad += 1
        print("FAIL", what)


def read(p):
    return re.sub(r"/\*.*?\*/", "", open(os.path.join(SRC, p), encoding="utf-8").read(), flags=re.S)


def body(src, name):
    m = re.search(r"\nvoid %s\([^)]*\)\n\{(.*?)\n\}" % name, src.replace("\nstatic void", "\nvoid"), re.S)
    return m.group(1) if m else ""


def longest(code):
    """the most ms of waits between two feeds; and before the first, after the last"""
    parts = [sum(int(t) for f, t in re.findall(r"(\w+_(?:wait|save_all))\((\d+)\)", p) if f != "gps_off_wait")
             for p in code.split("watchdog_feed();")]
    return parts


limit = int(re.search(r"#define WATCHDOG_SECONDS\s+(\d+)", read("rtos/watchdog.h")).group(1)) * 1000 - 1000
for path, name in (("rtos/remote_task.c", "leaving"), ("app/main.c", "app_leaving"), ("apps/kit/app_kit.c", "app_leaving")):
    p = longest(body(read(path), name))
    check(len(p) > 2, "%s %s feeds the watchdog" % (path, name))
    check(max(p) <= limit, "%s %s: %d ms of waits without a feed, %d allowed" % (path, name, max(p), limit))
gps = body(read("drivers/gps.c"), "gps_off_wait")
check(re.search(r"for \(.*ms \* TICKS_PER_MS;\) \{\s*if \(watchdog_feed\)\s*watchdog_feed\(\);", gps), "gps_off_wait feeds as it waits, and ends")
wifi = read("wifi/wifi.c")
check(re.search(r"off_wait\(int how, uint32_t ms\).*?now_ms\(\) - t0 < ms", wifi, re.S), "the Wi-Fi wait has an end")
print("test_leave_feeds: %d checks, %d failed" % (n, bad))
sys.exit(bad != 0)
