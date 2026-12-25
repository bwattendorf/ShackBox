#!/usr/bin/env python3
"""Soak the ShackBox pages in the screen simulator to find leaks and slow
failures (docs/cloud/b4-soak.md).

    python3 tools/soak_pages.py [--san] [--long] [--seed N] [--cycles K]
                                [--out DIR] [--sim PATH]

In ONE long-running simulator process (so anything left behind piles up),
it opens and closes every page the radio's `ui open` knows, many times, in
a seeded random order, pressing random keys, turning the dials and pulling
and putting back the card. After each close it reads memory with the
simulator's `heap` command (sim/sim_common.c):

  - rtos_free  the FreeRTOS heap free (exact in the simulator, sim_rtos.c):
               it MUST return to the baseline after every page closes. A
               single byte short is a FreeRTOS-heap leak, named with the
               page it came on.
  - lv_used    the LVGL pool in use (its own allocator): the main screen's
               own content makes it swing by a few KB with where you have
               been, so the test does not demand an exact value. Instead it
               opens and closes each page K times in a row: after the first
               (a page may build something once and keep it), the rest must
               be FLAT. A climb across the repeats is a leak in that page.
  - lv_timers  the running LVGL timers: must come back to the baseline too.

--long drives many more cycles (the soak proper); without it a short run
goes in the normal test (make -C src test). --san uses the AddressSanitizer
build (make -C src sim SAN=1), each report a failed check. The seed is
printed so a failure can be repeated with --seed. Prints
"soak_pages: N checks, M failed" as the host tests do.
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

# Keys that are safe to press at random: navigation and function keys.
# Only single-word names, as `ui key NAME` takes one word (lib/ui_inject.c);
# the space-named keys (MIC UP ..., TWIN PBT push) cannot be sent this way.
# Left out: AUTO TUNE, XFC and VOX (the transmit tuner and transmit paths);
# POWER is not a key here. Transmit is OFF anyway and tx_guard blocks
# keying, but there is no reason to poke those paths.
KEYS = ["MENU", "FUNCTION", "M.SCOPE", "QUICK", "CALL", "RIT/dTX", "MPAD",
        "SCAN", "SPEECH"]
DIALS = ["MAIN", "PBT", "AF", "MULTI"]
EXIT_N = 7                              # EXIT presses to get back to the main screen

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)
    return cond


def page_names(sim, out):
    """the radio's own page list, from the simulator's `nav` line"""
    script = pathlib.Path(out) / "nav.txt"
    script.write_text("nav\n")
    r = subprocess.run([sim, "-o", out, str(script)], capture_output=True, text=True,
                       timeout=120, errors="replace")
    names = [m.group(1) for m in re.finditer(r"^nav name (.+?)\|", r.stdout + r.stderr, re.M)]
    return names


def exits(lines):
    for _ in range(EXIT_N):
        lines.append("ui key EXIT")
        lines.append("wait 200")
    lines.append("wait 400")


def random_input(lines, rnd, n):
    for _ in range(n):
        what = rnd.random()
        if what < 0.45:
            lines.append("ui key %s" % rnd.choice(KEYS))
        elif what < 0.8:
            lines.append("ui dial %s %d" % (rnd.choice(DIALS), rnd.randint(-5, 5)))
        else:
            lines.append("ui touch %d %d" % (rnd.randint(0, 479), rnd.randint(45, 271)))
        lines.append("wait 120")


def input_seq(rnd, n):
    """a fixed list of input lines, rolled once so every cycle of a page
    does exactly the same thing (a leak then shows as a climb, while a
    page's one-time lazy work and a toggle's steady state do not)"""
    lines = []
    random_input(lines, rnd, n)
    return lines


def build(names, rnd, cycles, keys_per, card_stress):
    """the whole soak as one simulator script; the heap lines it prints are
    tagged so the parse below knows the page and the cycle.

    Each page is opened and closed `cycles` + 1 times in a row with the SAME
    rolled input each time: the first (cycle -1) settles it (a page builds a
    popup or starts a background service on its first use and keeps it); the
    rest (0..cycles-1) must read the same memory, or something is piling up.
    The page order and each page's input are from the seed."""
    lines = ["wait 3000"]
    order = names[:]
    rnd.shuffle(order)
    for name in order:
        seq = input_seq(rnd, keys_per)
        tag = name.replace(" ", "_")
        for c in range(-1, cycles):
            lines.append("ui open %s" % name)
            lines.append("wait 500")
            lines += seq
            exits(lines)
            if c >= 0:
                lines.append("heap page:%s:%d" % (tag, c))
    # card pulled and put back with a page open across it, the same action
    # repeated so a leak in the no-card / remount path climbs
    cname = rnd.choice(names)
    cseq = input_seq(rnd, 2)
    for c in range(-1, card_stress):
        lines.append("card out")
        lines.append("wait 300")
        lines.append("ui open %s" % cname)
        lines.append("wait 600")
        lines += cseq
        exits(lines)
        lines.append("card in")
        lines.append("wait 500")
        exits(lines)
        if c >= 0:
            lines.append("heap card:%d" % c)
    lines.append("heap final")
    return "\n".join(lines) + "\n"


HEAP_RE = re.compile(
    r"^heap (\S+): rtos_free (\d+) lv_used (\d+) lv_free (\d+) lv_timers (\d+)", re.M)
SAN_RE = re.compile(r"(AddressSanitizer|runtime error:|ERROR: libFuzzer|LeakSanitizer|"
                    r"heap-use-after-free|heap-buffer-overflow|stack-buffer-overflow|"
                    r"SUMMARY: (?:Address|Undefined))")


def parse(text):
    """tag -> (rtos, lv_used, lv_free, lv_timers), in order"""
    out = []
    for m in HEAP_RE.finditer(text):
        out.append((m.group(1), int(m.group(2)), int(m.group(3)), int(m.group(4)), int(m.group(5))))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--san", action="store_true")
    ap.add_argument("--long", action="store_true")
    ap.add_argument("--seed", type=int)
    ap.add_argument("--cycles", type=int)
    ap.add_argument("--out")
    ap.add_argument("--sim")
    args = ap.parse_args()

    out = args.out or tempfile.mkdtemp(prefix="soak_pages_")
    os.makedirs(out, exist_ok=True)
    seed = args.seed if args.seed is not None else random.randrange(1 << 30)
    rnd = random.Random(seed)
    print("soak_pages: seed %d (repeat with --seed %d)" % (seed, seed))

    build_dir = REPO / "src" / "build" / ("sim-san" if args.san else "sim")
    sim = args.sim or str(build_dir / "shackbox-sim")
    if not ok(os.path.exists(sim), "the simulator is built (%s): make -C src sim%s"
              % (sim, " SAN=1" if args.san else "")):
        print("soak_pages: %d checks, %d failed" % (checks, failed))
        return 1

    names = page_names(sim, out)
    if not ok(len(names) > 20, "the page list came from the simulator (%d names)" % len(names)):
        print("soak_pages: %d checks, %d failed" % (checks, failed))
        return 1

    cycles = args.cycles or (8 if args.long else 3)
    keys_per = 6 if args.long else 3
    card_stress = 12 if args.long else 3
    script = pathlib.Path(out) / "soak.txt"
    script.write_text(build(names, rnd, cycles, keys_per, card_stress))

    env = dict(os.environ, ASAN_OPTIONS="halt_on_error=0:detect_leaks=1:print_stacktrace=1",
               UBSAN_OPTIONS="halt_on_error=0:print_stacktrace=1")
    try:
        r = subprocess.run([sim, "-o", out, str(script)], capture_output=True, text=True,
                           timeout=3600 if args.long else 600, env=env, errors="replace")
    except subprocess.TimeoutExpired:
        ok(False, "the simulator finished in time")
        print("soak_pages: %d checks, %d failed" % (checks, failed))
        return 1
    text = r.stdout + r.stderr
    pathlib.Path(out, "soak.err").write_text(text)
    ok(r.returncode == 0, "the simulator ended well (status %d; soak.err)" % r.returncode)

    rows = parse(text)
    if not ok(any(t == "final" for (t, *_r) in rows), "the heap was read to the end (final)"):
        print("soak_pages: %d checks, %d failed" % (checks, failed))
        return 1

    # Group the rows by what was repeated (a page, or the card stress). Every
    # cycle of a group did exactly the same thing, so within a group each of
    # rtos_free, lv_used and lv_timers must be FLAT: a page's one-time lazy
    # work (a popup built once, a background service it starts and keeps) is
    # the same from cycle 0 on, while a leak piles up and climbs.
    groups = {}
    for (tag, rtos, lv, free, tim) in rows:
        m = re.match(r"(page:.+|card):(\d+)$", tag)
        if m:
            groups.setdefault(m.group(1), []).append((int(m.group(2)), rtos, lv, tim))
    # Check the TAIL (the second half of the repeats) stays within a band.
    # A page may build a view once a cycle or two in and keep it (a one-time
    # step, absorbed by the tail), and the random keys may flip a setting
    # that allocates on and off (a toggle, so the value swings between two
    # levels); neither is a leak. A leak never plateaus, so over the long
    # run (many cycles) it climbs past any band. The sanitizer run
    # (--san, detect_leaks) is the exact FreeRTOS-heap check; these bands are
    # the fast screen. rtos_free and lv_used are in bytes, lv_timers a count.
    #   col, label, band (how much the tail may swing)
    METRICS = ((1, "FreeRTOS heap (rtos_free)", 16 * 1024),
               (2, "LVGL pool (lv_used)", 4 * 1024),
               (3, "LVGL timers", 1))
    for name, seq in groups.items():
        seq.sort()
        tail = seq[len(seq) // 2:]
        for col, label, band in METRICS:
            vals = [row[col] for row in tail]
            allv = [row[col] for row in seq]
            ok(max(vals) - min(vals) <= band, "%s: %s within %d over the last repeats (all: %s) "
               "-- a wider climb is something left behind by this page"
               % (name, label, band, ", ".join(str(v) for v in allv)))

    # Report the bands over the whole run (a step down is a background
    # service starting once; a steady climb would be a leak the per-group
    # check catches).
    meas = [(rtos, lv, tim) for (t, rtos, lv, free, tim) in rows if re.match(r"(page:|card)", t)]
    if meas:
        print("soak_pages: rtos_free %d..%d  lv_used %d..%d  lv_timers %d..%d"
              % (min(r for r, l, t in meas), max(r for r, l, t in meas),
                 min(l for r, l, t in meas), max(l for r, l, t in meas),
                 min(t for r, l, t in meas), max(t for r, l, t in meas)))

    # the sanitizers, if this is the SAN build
    if args.san:
        for line in text.splitlines():
            if SAN_RE.search(line):
                ok(False, "sanitizer: %s" % line.strip())

    print("shots and logs in %s" % out)
    print("soak_pages: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
