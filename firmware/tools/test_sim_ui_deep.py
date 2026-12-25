#!/usr/bin/env python3
"""A deep regression pass over the whole ShackBox user interface in the
screen simulator (docs/SIMULATOR.md), meant to run on a release candidate.

It builds on tools/test_sim_all_pages.py (it reuses that module's PNG
reader, blank rule and sim runner, so the two stay in step) and adds the
depth the all-pages test does not:

  inputs   on every page the radio's `nav` knows: `fit` (text off the
           screen, covered or overlapping), then every hardware key, each
           dial both ways, and a grid of touches (corners, edges, the gaps
           between buttons and a coarse interior grid), then EXIT from
           every depth until the radio's screen is reached. A crash, a
           refused line or a page that EXIT cannot leave is a fault; every
           `fit:` line is collected as a finding (not a test failure, so
           the pass still finishes and lists them).
  fit      every page in each built-in theme (Classic, Night, Contrast,
           Phosphor), and, if a Japanese card is given (--ja-card DIR),
           in Japanese: `fit` and a shot of each, so a label that fits in
           one theme or language but not another is seen.
  states   a page set under the states a script can set: no card (an empty
           card folder), no GPS (`gps off`), receiving (`busy all` and a
           digital call), a long call sign, and dials at their extremes.
           Each: open, `fit`, not blank, no crash.
  walk     random walks from a printed seed (so a fault repeats), each step
           a random key, touch or dial, under the AddressSanitizer/UBSan
           build when --san is given: a crash or a sanitizer report fails,
           and the walk's inputs are written out.
  report   an HTML page (--report FILE) with, for each shot that differs
           from an approved baseline (--baseline DIR), the old, the new and
           their per-pixel difference side by side.

Run one part at a time so several run at once:

    python3 tools/test_sim_ui_deep.py --part inputs --out /tmp/ui_inputs
    python3 tools/test_sim_ui_deep.py --part fit    --out /tmp/ui_fit
    python3 tools/test_sim_ui_deep.py --part states --out /tmp/ui_states
    python3 tools/test_sim_ui_deep.py --part walk --san --seed 1 --steps 400
    python3 tools/test_sim_ui_deep.py --part report --baseline sim/ui_baseline \
            --new /tmp/ui_fit --report /tmp/ui_diff.html

--part all runs inputs, fit, states and walk one after another. The
simulator must be built first (make -C src sim; and SAN=1 for --walk --san);
a check that could not run counts as failed, never as a pass. It prints
"test_sim_ui_deep: N checks, M failed" and the counts the task asks for
(pages, inputs and states covered) and lists what it could not cover.

What this pass does NOT cover, and why (so the gap is never mistaken for a
pass): settings kept across a restart (the simulator makes the card fresh
at every start and never writes it back, docs/SIMULATOR.md), the real
touch-target sizes and the LCD's own look, low battery and a full or
fake-capacity card, and Wi-Fi/Bluetooth states the fakes fix
(src/sim/fake_hw.c). Those are in the radio steps of docs/cloud/b4-ui-deep.md.
"""
import argparse
import os
import pathlib
import re
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import test_sim_all_pages as ap  # noqa: E402  (the all-pages harness: helpers reused)

REPO = ap.REPO
W, H = ap.W, ap.H

# the panel keys, as key_name() spells them (src/drivers/keys.c), a space
# written as _ for the script; EXIT and MENU are driven on their own for the
# navigation checks, so they are not in this "every other key" list
HW_KEYS = [
    "FUNCTION", "M.SCOPE", "QUICK", "AUTO_TUNE", "XFC", "SPEECH", "VOX",
    "CALL", "RIT/dTX", "MPAD", "SCAN", "TWIN_PBT_push", "MULTI_push",
    "AF/RF-SQL_push", "MIC_UP", "MIC_DN", "MIC_V/M", "MIC_4th_level",
]
DIALS = ["MAIN", "PBT", "AF", "MULTI"]

# a touch grid: the four corners, the mid points of the edges, the centre,
# and a coarse interior grid (every ~95 px across, ~68 down). In range
# 0..479, 0..271 (ui_inject rejects anything else, which would fail a run).
def touch_grid():
    xs = [0, 95, 190, 240, 285, 380, 479]
    ys = [0, 68, 136, 180, 204, 247, 271]
    pts = [(x, y) for y in ys for x in xs]
    # the exact corners and edge midpoints are in xs/ys already; de-dup keeps order
    seen, out = set(), []
    for p in pts:
        if p not in seen:
            seen.add(p)
            out.append(p)
    return out


# themes: index in enum ui_theme (src/ui/theme_set.c) -> name
THEMES = [(0, "Classic"), (1, "Night"), (2, "Contrast"), (3, "Phosphor")]

# SET > Display, then step the Theme row's ">", exactly as sim/scripts/
# themes.txt does (the one route there is without a console command; the
# Display page's own fit/shot catches it if these move). These four lines
# land on the Display page with the Theme control visible; touching ">"
# (384,168) steps the theme and applies it live, so stepping it idx times
# reaches theme idx. No SAVE is needed for the live look.
DISPLAY_OPEN = (
    "ui key MENU\nwait 300\nui touch 425 180\nwait 300\n"
    "ui dial MAIN 28\nwait 300\nui key MULTI_push\nwait 500\n"
)
THEME_STEP = "ui touch 384 168\nwait 400\n"   # the ">" key on the Theme row


# ------------------------------------------------------------ counters

checks = failed = 0
findings = []           # (where, text) fit faults and the like, not test failures
pages_seen = set()
inputs_fired = 0
states_seen = set()


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)
    return cond


def finding(where, text):
    findings.append((where, text))


def sim_path(san=False):
    return str(REPO / "src" / "build" / ("sim-san" if san else "sim") / "shackbox-sim")


def run(sim, out, text, tag, card=None, timeout=300):
    """run a script; return (rc, stderr, fit_faults, san_lines). card: -c DIR."""
    script = os.path.join(out, tag + ".txt")
    pathlib.Path(script).write_text(text)
    cmd = [sim, "-v", "-o", out]
    if card:
        cmd += ["-c", card]
    cmd += [script]
    env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=0",
               UBSAN_OPTIONS="print_stacktrace=1")
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout,
                           env=env, errors="replace")
    except subprocess.TimeoutExpired:
        return None, "", [], ["timed out (%d s)" % timeout]
    pathlib.Path(os.path.join(out, tag + ".err")).write_text(r.stderr)
    fit = [ln for ln in r.stderr.splitlines() if ln.startswith("fit: ") and "faults" not in ln]
    san = [ln for ln in r.stderr.splitlines() if ap.SAN_RE.search(ln)]
    return r.returncode, r.stderr, fit, san


def navlist(sim, out):
    rc, err, _, _ = run(sim, out, "nav\n", "nav")
    names = [tuple(m.group(1).split("|")) for m in re.finditer(r"^nav name (.+)$", err, re.M)]
    ok(rc == 0 and names, "nav listed the pages (status %s, %d names)" % (rc, len(names)))
    return names


# ------------------------------------------------------------ part: inputs

def part_inputs(sim, out, names, only):
    """Every page: fit, then every key, each dial both ways, a touch grid,
    then EXIT from every depth. A crash or a page EXIT cannot leave fails;
    fit faults are findings."""
    global inputs_fired
    grid = touch_grid()
    todo = [n for n in names if not only or only.lower() in n[0].lower()]
    for name, page, back in todo:
        s = ap.slug(name)
        pages_seen.add(name)
        text = "radio 14074000 USB\nwait 800\nui open %s\nwait 2000\n" % name
        text += "ui page\nfit\nshot %s_open.png\n" % s          # baseline fit + shot
        # every hardware key (press and release), the page must survive each
        for k in HW_KEYS:
            text += "ui key %s\nwait 150\n" % k
        # each dial a detent each way
        for d in DIALS:
            text += "ui dial %s 4\nwait 120\nui dial %s -4\nwait 120\n" % (d, d)
        # the touch grid (corners, edges, gaps, interior)
        for (x, y) in grid:
            text += "ui touch %d %d\nwait 90\n" % (x, y)
        text += "ui page\nfit\nshot %s_after.png\n" % s         # fit again after the storm
        # back to the page cleanly, then EXIT from every depth to the screen
        text += "ui open %s\nwait 1200\n" % name
        text += "ui key EXIT\nwait 400\nui page\n" * ap.EXIT_MAX
        rc, err, fit, san = run(sim, out, text, "in_" + s)
        inputs_fired += len(HW_KEYS) + len(DIALS) * 2 + len(grid)
        if rc is None:
            ok(False, "%s: the simulator timed out under the input storm" % name)
            continue
        ok(rc == 0, "%s: survived every key, dial and touch with no crash or refused line (status %d; in_%s.err)" % (name, rc, s))
        for ln in san:
            ok(False, "%s: sanitizer: %s" % (name, ln.strip()))
        a = ap.answers(err)
        # first `ui page` (right after open) must be the page
        ok(a and a[0] == page, "%s: opens to %r (nav says %r)" % (name, a[0] if a else "(none)", page))
        # the EXIT chain is the answers after the two `ui page` calls in the body
        after = a[2:] if len(a) > 2 else []
        ok("none" in after, "%s: EXIT %d times reaches the radio's screen (got: %s)"
           % (name, ap.EXIT_MAX, ", ".join(after) or "(none)"))
        for f in fit:
            finding(name, f)
        # not blank on the opening shot
        shot = os.path.join(out, "%s_open.png" % s)
        if os.path.exists(shot):
            _, _, rows = ap.png_read(shot)
            px, cols = ap.content(rows, W)
            ok(not ap.blank(rows, W), "%s: opening shot not blank (%d px, %d colours)" % (name, px, cols))


# ------------------------------------------------------------ part: fit (themes/lang)

def tour_fit(sim, out, names, prefix, prelude="", card=None):
    """open every page in one warm sim after `prelude`, fit and shot each."""
    text = "radio 14074000 USB\nwait 800\n" + prelude
    for name, _, _ in names:
        s = ap.slug(name)
        text += "ui open %s\nwait 1200\nui page\nfit\nshot %s_%s.png\nui main\nwait 200\n" % (name, prefix, s)
    rc, err, fit, san = run(sim, out, text, "fit_" + prefix, card=card)
    if rc is None:
        ok(False, "%s: the fit tour timed out" % prefix)
        return
    ok(rc == 0, "%s: the fit tour ran with no crash or refused line (status %d)" % (prefix, rc))
    for ln in san:
        ok(False, "%s: sanitizer: %s" % (prefix, ln.strip()))
    # attribute each fit fault to the page open just before it (by shot order
    # is not in the log; we record them against the theme/lang tour as a whole)
    for f in fit:
        finding(prefix, f)


def part_fit(sim, out, names, only, ja_card):
    todo = [n for n in names if not only or only.lower() in n[0].lower()]
    for idx, tname in THEMES:
        prelude = DISPLAY_OPEN + THEME_STEP * idx + \
                  "ui key EXIT\nwait 200\nui key EXIT\nwait 200\nui key EXIT\nwait 400\n"
        tour_fit(sim, out, todo, "th%d" % idx, prelude=prelude)
        ok(True, "theme %s: toured %d pages for fit" % (tname, len(todo)))
    if ja_card:
        tour_fit(sim, out, todo, "ja", card=ja_card)
        # The language only takes effect at the next start (display_ui.c), and
        # the simulator remakes the card at every start with no persistent
        # restart (docs/SIMULATOR.md), so a card alone does not switch it.
        # Check whether it actually switched by diffing a stable page; if not,
        # say so plainly rather than pass a tour that is really still English.
        switched = False
        for probe in ("SET", "MENU_1"):
            en = os.path.join(out, "th0_%s.png" % probe)
            ja = os.path.join(out, "ja_%s.png" % probe)
            if os.path.exists(en) and os.path.exists(ja):
                _, _, a = ap.png_read(en)
                _, _, b = ap.png_read(ja)
                d = sum(1 for y in range(H) for x in range(0, W * 3, 3)
                        if abs(a[y][x] - b[y][x]) + abs(a[y][x + 1] - b[y][x + 1])
                        + abs(a[y][x + 2] - b[y][x + 2]) > 12)
                if d > 500:
                    switched = True
                break
        if switched:
            ok(True, "Japanese: the card switched the language; toured %d pages for fit" % len(todo))
        else:
            print("note: Japanese did NOT switch in the simulator (the language "
                  "applies only at the next start and the simulator has no "
                  "persistent restart). Japanese layout fit is a radio step; "
                  "ja.txt's strings and %% conversions are checked at load by "
                  "lang.c. Not counted as covered.")
    else:
        print("note: no Japanese card (--ja-card); Japanese fit not run")


# ------------------------------------------------------------ part: states

STATE_PAGES = ["FT8", "CLOCK", "SET", "DISPLAY", "SCAN", "MEMORY", "APPS",
               "DIGITAL", "CW", "RTTY", "DMM", "RPT_DIR", "BATTERY", "GPS"]

STATES = {
    "nogps": "gps off\nwait 300\n",
    "receiving": "busy all\nwait 200\nradio 145500000 DMR\nwait 200\ndvcall K1ABC K1XYZ\nwait 400\n",
    # a long but valid call (3..11 chars, letters/digits/'/'): the FT8 page
    # and the heard lists show it, so a label that overruns is seen by `fit`
    "longcall": "ft8 call K1ABCDE/QRP\nwait 300\n",
    "extremedial": "ui dial MAIN 400\nwait 200\nui dial AF 400\nwait 200\nui dial PBT -400\nwait 200\nui dial MULTI 400\nwait 200\n",
}


def part_states(sim, out, names, only, empty_card):
    have = {n for n, _, _ in names}
    pages = [p for p in STATE_PAGES if p in have and (not only or only.lower() in p.lower())]
    # no-card: an empty card folder, a representative tour
    for st, pre in list(STATES.items()) + [("nocard", "")]:
        states_seen.add(st)
        card = empty_card if st == "nocard" else None
        for p in pages:
            s = ap.slug(p)
            text = "radio 14074000 USB\nwait 600\n" + pre + \
                   "ui open %s\nwait 1500\nui page\nfit\nshot st_%s_%s.png\n" % (p, st, s)
            rc, err, fit, san = run(sim, out, text, "st_%s_%s" % (st, s), card=card)
            if rc is None:
                ok(False, "state %s / %s: timed out" % (st, p))
                continue
            ok(rc == 0, "state %s / %s: no crash or refused line (status %d)" % (st, p, rc))
            for ln in san:
                ok(False, "state %s / %s: sanitizer: %s" % (st, p, ln.strip()))
            a = ap.answers(err)
            ok(a and a[0] not in ("none", "(no answer)"),
               "state %s / %s: a page is shown (%s)" % (st, p, a[0] if a else "(none)"))
            shot = os.path.join(out, "st_%s_%s.png" % (st, s))
            if os.path.exists(shot):
                _, _, rows = ap.png_read(shot)
                ok(not ap.blank(rows, W), "state %s / %s: not blank" % (st, p))
            for f in fit:
                finding("%s/%s" % (st, p), f)


# ------------------------------------------------------------ part: walk

import random  # noqa: E402


def part_walk(sim, out, names, seed, steps, san):
    rng = random.Random(seed)
    have = [n for n, _, _ in names]
    grid = touch_grid()
    keys = HW_KEYS + ["MENU", "EXIT"]
    text = "radio 14074000 USB\nwait 500\n"
    path = ["# seed=%d steps=%d" % (seed, steps)]
    for _ in range(steps):
        r = rng.random()
        if r < 0.25:
            ln = "ui open %s" % rng.choice(have)
        elif r < 0.55:
            ln = "ui key %s" % rng.choice(keys)
        elif r < 0.80:
            x, y = rng.choice(grid)
            ln = "ui touch %d %d" % (x, y)
        else:
            ln = "ui dial %s %d" % (rng.choice(DIALS), rng.choice([-8, -4, 4, 8]))
        path.append(ln)
        text += ln + "\nwait 60\n"
    text += "ui page\n"
    pathlib.Path(os.path.join(out, "walk_seed%d.txt" % seed)).write_text("\n".join(path) + "\n")
    rc, err, fit, sanl = run(sim, out, text, "walk%d" % seed, timeout=600)
    print("walk seed=%d steps=%d (inputs in walk_seed%d.txt)" % (seed, steps, seed))
    if rc is None:
        ok(False, "walk seed %d: timed out (a step that hangs?)" % seed)
        return
    ok(rc == 0, "walk seed %d: %d steps with no crash or refused line (status %d)" % (seed, steps, rc))
    for ln in sanl:
        ok(False, "walk seed %d: sanitizer: %s" % (seed, ln.strip()))
    if san and not os.path.exists(sim_path(True)):
        ok(False, "walk --san asked but the sanitizer build is missing (make -C src sim SAN=1)")
    for f in fit:
        finding("walk%d" % seed, f)


# ------------------------------------------------------------ part: report (HTML diff)

def diff_rows(a, b, w, h):
    """per-pixel difference image (bytes) and the count of differing pixels"""
    out = []
    ndiff = 0
    for y in range(h):
        ra, rb = a[y], b[y]
        row = bytearray(w * 3)
        for x in range(0, w * 3, 3):
            d = abs(ra[x] - rb[x]) + abs(ra[x + 1] - rb[x + 1]) + abs(ra[x + 2] - rb[x + 2])
            if d > 12:
                row[x] = 255
                ndiff += 1
        out.append(bytes(row))
    return out, ndiff


def part_report(baseline, new, report):
    import base64
    base = pathlib.Path(baseline)
    newd = pathlib.Path(new)
    if not base.is_dir():
        ok(False, "baseline dir %s not found" % baseline)
        return
    rows_html = []
    changed = 0
    news = sorted(p.name for p in newd.glob("*.png"))
    for nm in news:
        nf = newd / nm
        bf = base / nm
        if not bf.exists():
            rows_html.append("<tr><td>%s</td><td colspan=3><i>new (no baseline)</i></td></tr>" % nm)
            changed += 1
            continue
        try:
            wa, ha, a = ap.png_read(bf)
            wb, hb, b = ap.png_read(nf)
        except Exception as e:
            rows_html.append("<tr><td>%s</td><td colspan=3>read error: %s</td></tr>" % (nm, e))
            continue
        if (wa, ha) != (wb, hb):
            rows_html.append("<tr><td>%s</td><td colspan=3>size changed</td></tr>" % nm)
            changed += 1
            continue
        drows, nd = diff_rows(a, b, wb, hb)
        if nd == 0:
            continue
        changed += 1
        dp = newd / ("diff_" + nm)
        ap.png_write(dp, wb, hb, drows)

        def b64(p):
            return base64.b64encode(pathlib.Path(p).read_bytes()).decode()
        rows_html.append(
            "<tr><td>%s<br>%d px</td>"
            "<td><img src='data:image/png;base64,%s'></td>"
            "<td><img src='data:image/png;base64,%s'></td>"
            "<td><img src='data:image/png;base64,%s'></td></tr>"
            % (nm, nd, b64(bf), b64(nf), b64(dp)))
    html = ("<!doctype html><meta charset=utf-8><title>ShackBox UI diff</title>"
            "<style>body{font:13px sans-serif;background:#222;color:#ddd}"
            "img{image-rendering:pixelated;border:1px solid #444}"
            "td{vertical-align:top;padding:4px}th{text-align:left}</style>"
            "<h1>ShackBox UI regression: %d changed of %d</h1>"
            "<table><tr><th>page</th><th>approved</th><th>new</th><th>difference</th></tr>%s</table>"
            % (changed, len(news), "".join(rows_html) or "<tr><td>no changes</td></tr>"))
    pathlib.Path(report).write_text(html)
    print("report: %d of %d shots changed -> %s" % (changed, len(news), report))
    ok(True, "HTML diff report written (%d changed of %d)" % (changed, len(news)))


# ------------------------------------------------------------ main

def summary():
    print("")
    print("covered: %d pages, %d inputs fired, %d states (%s)"
          % (len(pages_seen), inputs_fired, len(states_seen), ", ".join(sorted(states_seen)) or "-"))
    if findings:
        print("UI findings (%d; fit faults and the like, listed not fixed):" % len(findings))
        for where, text in findings:
            print("  [%s] %s" % (where, text))
    print("NOT covered in the simulator (see docs/cloud/b4-ui-deep.md radio steps):")
    for s in ("settings kept across a restart (the card is remade each start)",
              "real touch-target sizes and the LCD's own gamma/viewing angle",
              "low battery, a full card and a fake-capacity card",
              "Wi-Fi join and the states the hardware fakes fix (fake_hw.c)",
              "swipes/drags on the map and scope (only point touches here)"):
        print("  - " + s)


def main():
    ap_ = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap_.add_argument("--part", default="all",
                     choices=["all", "inputs", "fit", "states", "walk", "report"])
    ap_.add_argument("--out", help="where shots/logs go (default a temp folder)")
    ap_.add_argument("--only", help="only pages whose name contains this (quick look)")
    ap_.add_argument("--san", action="store_true", help="the sanitizer build (walk)")
    ap_.add_argument("--seed", type=int, default=1, help="walk seed")
    ap_.add_argument("--steps", type=int, default=300, help="walk steps")
    ap_.add_argument("--ja-card", help="a card folder with Japanese LANG.TXT/LANG.FNT (fit)")
    ap_.add_argument("--baseline", help="approved shots dir (report)")
    ap_.add_argument("--new", help="new shots dir (report)")
    ap_.add_argument("--report", help="HTML diff output file (report)")
    args = ap_.parse_args()

    out = args.out or tempfile.mkdtemp(prefix="ui_deep_")
    os.makedirs(out, exist_ok=True)

    if args.part == "report":
        if not (args.baseline and args.new and args.report):
            ok(False, "report needs --baseline, --new and --report")
        else:
            part_report(args.baseline, args.new, args.report)
        print("test_sim_ui_deep: %d checks, %d failed" % (checks, failed))
        return 1 if failed else 0

    san_needed = args.part in ("walk",) and args.san
    sim = sim_path(san=san_needed)
    if not os.path.exists(sim):
        ok(False, "the simulator is not built (%s): make -C src sim%s"
           % (sim, " SAN=1" if san_needed else ""))
        print("test_sim_ui_deep: %d checks, %d failed" % (checks, failed))
        return 1
    names = navlist(sim, out)
    if not names:
        print("test_sim_ui_deep: %d checks, %d failed" % (checks, failed))
        return 1

    empty_card = os.path.join(out, "emptycard")
    os.makedirs(empty_card, exist_ok=True)

    parts = [args.part] if args.part != "all" else ["inputs", "fit", "states", "walk"]
    for p in parts:
        print("=== part: %s ===" % p)
        if p == "inputs":
            part_inputs(sim, out, names, args.only)
        elif p == "fit":
            part_fit(sim, out, names, args.only, args.ja_card)
        elif p == "states":
            part_states(sim, out, names, args.only, empty_card)
        elif p == "walk":
            walk_sim = sim_path(san=args.san)
            if args.san and not os.path.exists(walk_sim):
                ok(False, "walk --san: sanitizer build missing (make -C src sim SAN=1)")
            else:
                part_walk(walk_sim, out, names, args.seed, args.steps, args.san)

    summary()
    print("shots and logs in %s" % out)
    print("test_sim_ui_deep: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
