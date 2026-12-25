#!/usr/bin/env python3
"""Soak each ShackBox card app in its own simulator to find leaks and slow
failures (docs/cloud/b4-soak.md).

    python3 tools/soak_apps.py [--san] [--long] [--seed N] [--blocks K]
                               [--out DIR] [--only NAME]

A card app runs on the radio as its own program that BOOT.BIN loads afresh
each time it is opened and tears all the way down on EXIT, so "memory back
to where it was after it closes" is the process starting over. The screen
simulator runs ONE app per process and cannot relaunch it, so this does
the other half: it drives each app hard WHILE IT IS OPEN -- the same rolled
random input (touches and the dials) replayed many times, plus the app's
own script (sim/scripts/app_NAME.txt) -- and after each replay reads memory
with the `heap` command (sim/sim_common.c). Within one app session nothing
it does should pile up: rtos_free and lv_timers must stay put, lv_used
within a small band. Then it presses EXIT and lets the process end under
the AddressSanitizer with leak detection on, so anything the app's teardown
(app_def.leaving) forgot to free is reported.

Keys are not pressed (EXIT would leave the app); only touches in the
content area and the dials, so the app stays open through the replays.

--long drives more blocks; --san uses the sanitizer build (make -C src sim
SAN=1), each report a failed check; the leak check (detect_leaks) is on in
both builds, but only the sanitizer build can name the stack. The seed is
printed. Prints "soak_apps: N checks, M failed".
"""
import argparse
import os
import pathlib
import random
import re
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parent.parent
SAN_RE = re.compile(r"(AddressSanitizer|runtime error:|LeakSanitizer|detected memory leaks|"
                    r"heap-use-after-free|heap-buffer-overflow|stack-buffer-overflow|"
                    r"SUMMARY: (?:Address|Undefined))")
HEAP_RE = re.compile(
    r"^heap (\S+): rtos_free (\d+) lv_used (\d+) lv_free (\d+) lv_timers (\d+)", re.M)
DIALS = ["MAIN", "PBT", "AF", "MULTI"]
LV_BAND = 4 * 1024

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)
    return cond


def app_list():
    mk = (REPO / "src" / "apps" / "pages.mk").read_text()
    return [a for line in re.findall(r"^(?:PAGE|TX_PAGE|TEMPLATE)_APPS\s*:=\s*(.*)$", mk, re.M)
            for a in line.split()]


def input_seq(rnd, n):
    lines = []
    for _ in range(n):
        if rnd.random() < 0.5:
            lines.append("ui touch %d %d" % (rnd.randint(5, 475), rnd.randint(50, 265)))
        else:
            lines.append("ui dial %s %d" % (rnd.choice(DIALS), rnd.randint(-5, 5)))
        lines.append("wait 150")
    return lines


def script_args(path):
    m = re.search(r"-sim ((?:-[fa] .*?)?)\s*-o OUT", path.read_text())
    return m.group(1).split() if m else []


def build(app, rnd, blocks, per):
    seq = input_seq(rnd, per)
    lines = ["wait 5000", "heap settle0"]
    lines += seq
    lines += ["wait 300", "heap settle1"]       # a second time to settle one-time work
    for c in range(blocks):
        lines += seq
        lines += ["wait 200", "heap block:%d" % c]
    # the app's own script too, for coverage (its command-line args handled
    # by the caller); then EXIT so the teardown runs before the leak check
    own = REPO / "sim" / "scripts" / ("app_%s.txt" % app.lower())
    if own.exists():
        for line in own.read_text().splitlines():
            if not re.match(r"\s*shot\b", line):    # shots need no checking here
                lines.append(line)
    # several EXITs: the first ones may close a sub-view the app opened (a
    # message, a filter), the last leaves the app. leave() runs at most once
    # (sim/sim_app.c gates it on !gone), so this gives exactly one app EXIT.
    lines.append("heap preexit")
    for _ in range(5):
        lines += ["ui key EXIT", "wait 400"]
    lines += ["wait 2000", "heap postexit"]
    return "\n".join(lines) + "\n", (script_args(own) if own.exists() else [])


def one(app, sims, out, san, rnd, blocks, per):
    sim = sims / (app + "-sim")
    if not ok(sim.exists(), "%s: its simulator is built (%s)" % (app, sim)):
        return
    script, args = build(app, rnd, blocks, per)
    sp = pathlib.Path(out) / (app + "_soak.txt")
    sp.write_text(script)
    # detect_odr_violation=1 (report only when the sizes differ): the app
    # simulator links with -Wl,-z,muldefs by design, so an app can override
    # a module ShackBox also has (sim/sim.mk), which makes a global such as
    # dv_voice -- the same function pointer in apps/kit/kit_voice.c and
    # modes/m17.c -- a deliberate, identical duplicate; the default odr
    # check (2) flags it although it is harmless. Real size-mismatch ODR
    # bugs are still caught.
    env = dict(os.environ,
               ASAN_OPTIONS="halt_on_error=0:detect_leaks=1:detect_odr_violation=1:print_stacktrace=1",
               UBSAN_OPTIONS="halt_on_error=0:print_stacktrace=1")
    try:
        r = subprocess.run([str(sim), "-o", out, *args, str(sp)], capture_output=True, text=True,
                           timeout=600, env=env, errors="replace")
    except subprocess.TimeoutExpired:
        ok(False, "%s: finished in time" % app)
        return
    text = r.stdout + r.stderr
    pathlib.Path(out, app + "_soak.err").write_text(text)
    ok(r.returncode == 0, "%s: ended well (status %d; %s_soak.err)" % (app, r.returncode, app))
    ok(len(re.findall(r"^app EXIT:", text, re.M)) == 1, "%s: EXIT hands back once" % app)

    rows = [(m.group(1), int(m.group(2)), int(m.group(3)), int(m.group(5)))
            for m in HEAP_RE.finditer(text)]
    blk = [(rtos, lv, tim) for (tag, rtos, lv, tim) in rows if tag.startswith("block:")]
    if len(blk) >= 2:
        # Check the TAIL (the second half of the repeats) stays within a
        # band. An app may build a heavy view or grid once a few
        # interactions in and keep it (a one-time step), and the random
        # input may flip a setting on and off (a toggle, two levels); neither
        # is a leak. A leak never plateaus, so over the long run it climbs
        # past any band. The sanitizer build's leak check (detect_leaks) is
        # the exact FreeRTOS-heap authority. rtos/lv are bytes, tim a count.
        tail = blk[len(blk) // 2:]
        for idx, label, band in ((0, "FreeRTOS heap", 16 * 1024), (1, "LVGL pool", LV_BAND),
                                 (2, "LVGL timers", 1)):
            vals = [b[idx] for b in tail]
            allv = ", ".join(str(b[idx]) for b in blk)
            ok(max(vals) - min(vals) <= band, "%s: %s within %d over the last repeats (%s) "
               "-- a wider climb is a leak" % (app, label, band, allv))
    # the leak check and sanitizers: every build has detect_leaks on
    for line in text.splitlines():
        if SAN_RE.search(line):
            ok(False, "%s: sanitizer/leak: %s" % (app, line.strip()))
    # footprint, for the report (the app's own heap and LVGL use while open)
    base = next((r for (t, r, l, tm) in rows if t == "settle1"), None)
    opened = next((l for (t, r, l, tm) in rows if t == "settle1"), None)
    print("  %-10s rtos_free %s  lv_used %s" % (app, base, opened))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--san", action="store_true")
    ap.add_argument("--long", action="store_true")
    ap.add_argument("--seed", type=int)
    ap.add_argument("--blocks", type=int)
    ap.add_argument("--out")
    ap.add_argument("--only")
    args = ap.parse_args()
    out = args.out or tempfile.mkdtemp(prefix="soak_apps_")
    os.makedirs(out, exist_ok=True)
    seed = args.seed if args.seed is not None else random.randrange(1 << 30)
    print("soak_apps: seed %d (repeat with --seed %d)" % (seed, seed))
    sims = REPO / "src" / "build" / ("sim-san" if args.san else "sim")
    blocks = args.blocks or (12 if args.long else 4)
    per = 8 if args.long else 5
    apps = app_list()
    ok(apps, "src/apps/pages.mk names the apps")
    for app in apps:
        if not args.only or args.only.upper() == app:
            one(app, sims, out, args.san, random.Random(seed ^ hash(app) & 0xffffffff), blocks, per)
    print("logs in %s" % out)
    print("soak_apps: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
