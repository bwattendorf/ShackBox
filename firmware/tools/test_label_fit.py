#!/usr/bin/env python3
"""Every card app's button captions and help lines measured with the real
LVGL fonts, so a caption that does not fit its key, or a help line that
wraps down over what follows, is caught on the PC (src/sim/fit.c "too wide",
"covered", "over text", "off screen").

    python3 tools/test_label_fit.py [--out DIR]

Two parts, both on the host (no radio, no window):

  the card apps the simulator builds (src/apps/pages.mk: NAVTEX, SSTV,
  WEATHER and the rest): each opened in its own <APP>-sim, its layout
  checked by `fit`. A caption too wide for its key (NAVTEX/SSTV "AUTOSAVE"
  before the fix, SSTV's "TX locked / bench first") is a "too wide" fault;

  the receive-only apps whose decoder is the Rust library, which the
  simulator cannot build (CWSKIM.BIN, WEFAX.BIN): a small render harness
  per app (src/sim/label_fit.c, built by sim/sim.mk as <APP>-fit) draws the
  app's screen with the real LVGL and fonts, the library stood in for, and
  checks it with fit.c's full-screen walk plus the captions the app shows
  only at run time ("SLANT OFF"/"SLANT ON", "LPM 240", "PAUSE"/"RESUME").

Prints "test_label_fit: N checks, M failed" as the host tests do; exit
status 1 on a failure. Needs the simulator built; it builds it (make -C src
sim SDL=0). A fit line of "off screen", "over text", "too wide" or "covered"
is a failure; so is "labels: N over" with N not zero.
"""
import argparse
import os
import pathlib
import re
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parent.parent
SRC = REPO / "src"
SIM = SRC / "build" / "sim"
BAD = ("off screen", "over text", "too wide", "covered")

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)
    return cond


def card_apps():
    """PAGE_APPS + TX_PAGE_APPS + TEMPLATE_APPS from src/apps/pages.mk"""
    mk = (SRC / "apps" / "pages.mk").read_text()
    return [a for line in re.findall(r"^(?:PAGE|TX_PAGE|TEMPLATE)_APPS\s*:=\s*(.*)$", mk, re.M)
            for a in line.split()]


def build():
    r = subprocess.run(["make", "-C", str(SRC), "sim", "SDL=0"], capture_output=True, text=True)
    return ok(r.returncode == 0, "the simulator built (make -C src sim SDL=0):\n" + r.stderr[-2000:])


def run_sim(binpath, out, script_text, args=()):
    p = pathlib.Path(out) / "script.txt"
    p.write_text(script_text)
    try:
        r = subprocess.run([str(binpath), "-o", out, *args, str(p)], capture_output=True, text=True, timeout=120)
    except subprocess.TimeoutExpired:
        return None, ""
    return r.returncode, r.stdout + r.stderr


def fit_faults(text):
    """the fit lines that are faults, each with its '  by'/'  and' mate"""
    return re.findall(r"^fit: (?:%s).*(?:\n^fit:   (?:by|and) .*)?" % "|".join(BAD), text, re.M)


def check_page_apps(out):
    for app in card_apps():
        sim = SIM / (app + "-sim")
        if not ok(sim.exists(), "%s: its simulator is built" % app):
            continue
        rc, text = run_sim(sim, out, "wait 4000\nui page\nfit\n")
        pathlib.Path(out, app + "_fit.txt").write_text(text or "")
        if not ok(rc == 0, "%s: opened (status %s)" % (app, rc)):
            continue
        bad = fit_faults(text)
        ok(re.search(r"^fit: \d+ faults$", text, re.M) and not bad,
           "%s: its captions and help lines fit: %s" % (app, "; ".join(bad)))


def check_rx_apps(out):
    for app in ("CWSKIM", "WEFAX", "ALE"):
        binp = SIM / (app + "-fit")
        if not ok(binp.exists(), "%s: its label-fit harness is built (%s-fit)" % (app, app)):
            continue
        try:
            r = subprocess.run([str(binp)], capture_output=True, text=True, timeout=60)
        except subprocess.TimeoutExpired:
            ok(False, "%s: the harness ran" % app)
            continue
        text = r.stdout + r.stderr
        pathlib.Path(out, app + "_fit.txt").write_text(text)
        ok(r.returncode == 0, "%s: the harness ran (status %s)" % (app, r.returncode))
        bad = fit_faults(text)
        ok(len(re.findall(r"^fit: \d+ faults$", text, re.M)) == (2 if app == "WEFAX" else 1) and not bad,
           "%s: its screen fits: %s" % (app, "; ".join(bad)))
        m = re.search(r"^labels: (\d+) over$", text, re.M)
        over = re.findall(r"^wide: .*$", text, re.M)
        ok(m and m.group(1) == "0", "%s: every run-time caption fits a key: %s" % (app, "; ".join(over)))


def check_js8(out):
    """JS8.BIN's page (sim/js8_fit.c): each speed, each state of its dictionary, whose time (the GPS's,
    the PC's, the PC's too old), the LOG key, INBOX"""
    binp = SIM / "JS8-fit"
    if not ok(binp.exists(), "JS8: its label-fit harness is built (JS8-fit)"):
        return
    try:
        r = subprocess.run([str(binp)], capture_output=True, text=True, timeout=60)
    except subprocess.TimeoutExpired:
        ok(False, "JS8: the harness ran")
        return
    text = r.stdout + r.stderr
    pathlib.Path(out, "JS8_fit.txt").write_text(text)
    ok(r.returncode == 0, "JS8: the harness ran (status %s)" % r.returncode)
    bad = fit_faults(text)
    ok(not bad, "JS8: its screens fit: %s" % "; ".join(sorted(set(bad))))
    said = re.findall(r"^(?:wrong|cut|wide): .*$", text, re.M)
    ok(re.search(r"^js8: 118 screens, 0 wrong$", text, re.M) and not said,
       "JS8: its lines are whole and the LOG key clear: %s" % "; ".join(sorted(set(said))[:8]))



def check_jt9(out):
    """JT9.BIN's page (sim/jt9_fit.c): each state at its longest, and what its keys do"""
    binp = SIM / "JT9-fit"
    if not ok(binp.exists(), "JT9: its label-fit harness is built (JT9-fit)"):
        return
    try:
        r = subprocess.run([str(binp)], capture_output=True, text=True, timeout=60)
    except subprocess.TimeoutExpired:
        ok(False, "JT9: the harness ran")
        return
    text = r.stdout + r.stderr
    pathlib.Path(out, "JT9_fit.txt").write_text(text)
    ok(r.returncode == 0, "JT9: the harness ran (status %s)" % r.returncode)
    bad = fit_faults(text)
    ok(not bad, "JT9: its screens fit: %s" % "; ".join(sorted(set(bad))))
    said = re.findall(r"^(?:wrong|cut): .*$", text, re.M)
    ok(re.search(r"^jt9: 23 screens, 0 wrong$", text, re.M) and not said,
       "JT9: its lines are whole and its keys do what they say: %s" % "; ".join(sorted(set(said))[:8]))


def check_qso_card():
    """the LOG card every card app shares (sim/qso_card.c): never over a page's STOP key"""
    binp = SIM / "QSO-card"
    if not ok(binp.exists(), "the LOG card's harness is built (QSO-card)"):
        return
    try:
        r = subprocess.run([str(binp)], capture_output=True, text=True, timeout=60)
    except subprocess.TimeoutExpired:
        ok(False, "the LOG card's harness ran")
        return
    ok(r.returncode == 0, "the LOG card's harness ran (status %s)" % r.returncode)
    said = re.findall(r"^wrong: .*$", r.stdout, re.M)
    ok(re.search(r"^qso card: 79 checks, 0 wrong$", r.stdout, re.M) and not said,
       "the LOG card stays off STOP: %s" % "; ".join(sorted(set(said))[:8]))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--out")
    args = ap.parse_args()
    out = args.out or tempfile.mkdtemp(prefix="label_fit_")
    os.makedirs(out, exist_ok=True)
    if build():
        check_page_apps(out)
        check_rx_apps(out)
        check_js8(out)
        check_jt9(out)
        check_qso_card()
    print("fit reports in %s" % out)
    print("test_label_fit: %d checks, %d failed" % (checks, failed))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
