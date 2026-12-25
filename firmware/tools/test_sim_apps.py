#!/usr/bin/env python3
"""ShackBox's pages that are card apps (src/apps/pages.mk), each in its own
simulator (docs/SIMULATOR.md "Card apps"), as tools/test_sim_all_pages.py
opens the pages still in ShackBox.

    python3 tools/test_sim_apps.py [--san] [--out DIR] [--only NAME]

For each app: started (its page built, `ui page` its name), a shot that is
not blank, nothing of it off the screen or covered (src/sim/fit.c), EXIT
hands back to ShackBox ("app EXIT") and the simulator goes on; then its own
script, sim/scripts/app_NAME.txt, whose every line must be understood and
whose shots must not be blank. An app with no script fails, as one that is
not built. --san: the AddressSanitizer build (make -C src sim SAN=1), each
report a failed check. Prints "test_sim_apps: N checks, M failed".
"""
import argparse
import os
import pathlib
import re
import subprocess
import sys
import tempfile

import test_sim_all_pages as pages

REPO = pathlib.Path(__file__).resolve().parent.parent
ok = pages.ok


def app_list():
    mk = (REPO / "src" / "apps" / "pages.mk").read_text()
    return [a for line in re.findall(r"^(?:PAGE|TX_PAGE|TEMPLATE)_APPS\s*:=\s*(.*)$", mk, re.M) for a in line.split()]


def run(sim, out, script, args):
    env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=0", UBSAN_OPTIONS="print_stacktrace=1")
    try:
        r = subprocess.run([sim, "-v", "-o", out, *args, str(script)], capture_output=True, text=True, timeout=300,
                           env=env, errors="replace")
    except subprocess.TimeoutExpired:
        return None, ""
    return r.returncode, r.stdout + r.stderr


def script_args(path):
    """what the script's own command line has before -o ("-f HZ MODE", "-a K=V")"""
    m = re.search(r"-sim ((?:-[fa] .*?)?)\s*-o OUT", path.read_text())
    return m.group(1).split() if m else []


def shots(out, names, app):
    for n in names:
        p = os.path.join(out, n)
        if ok(os.path.exists(p), "%s: %s written" % (app, n)):
            _, _, rows = pages.png_read(p)
            ok(not pages.blank(rows, pages.W), "%s: %s is blank" % (app, n))


def sanitizer(text, app):
    for line in text.splitlines():
        if pages.SAN_RE.search(line):
            ok(False, "%s: sanitizer: %s" % (app, line.strip()))


def one(app, sims, out, san):
    sim = sims / (app + "-sim")
    if not ok(sim.exists(), "%s: its simulator is not built (%s): make -C src sim" % (app, sim)):
        return
    first = pathlib.Path(out) / (app + "_open.txt")
    first.write_text("wait 5000\nui page\nfit\nshot %s_open.png\nui key EXIT\nwait 1000\nui key EXIT\nwait 11000\n" % app)
    rc, text = run(str(sim), out, first, [])
    pathlib.Path(out, app + "_open.err").write_text(text)
    ok(rc == 0, "%s: opened: status %s (%s_open.err)" % (app, rc, app))
    ok(re.search(r"^page %s\b" % re.escape(app), text, re.M), "%s: `ui page` names it" % app)
    ok(re.search(r"^fit: 0 faults$", text, re.M), "%s: laid out: %s" % (app, "; ".join(re.findall(r"^fit: .*", text, re.M))))
    ok(len(re.findall(r"^app EXIT:", text, re.M)) == 1, "%s: EXIT hands back to ShackBox, once" % app)
    shots(out, [app + "_open.png"], app)
    if san:
        sanitizer(text, app)
    script = REPO / "sim" / "scripts" / ("app_%s.txt" % app.lower())
    if not ok(script.exists(), "%s: has a script (%s)" % (app, script.name)):
        return
    rc, text = run(str(sim), out, script, script_args(script))
    pathlib.Path(out, app + "_script.err").write_text(text)
    ok(rc == 0, "%s: its script: status %s (%s_script.err)" % (app, rc, app))
    shots(out, re.findall(r"^shot (\S+)", script.read_text(), re.M), app)
    if san:
        sanitizer(text, app)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--san", action="store_true")
    ap.add_argument("--out")
    ap.add_argument("--only")
    args = ap.parse_args()
    out = args.out or tempfile.mkdtemp(prefix="sim_apps_")
    os.makedirs(out, exist_ok=True)
    apps = app_list()
    ok(apps, "src/apps/pages.mk names the page apps")
    for app in apps:
        if not args.only or args.only.upper() == app:
            one(app, REPO / "src" / "build" / ("sim-san" if args.san else "sim"), out, args.san)
    print("shots and logs in %s" % out)
    print("test_sim_apps: %d checks, %d failed" % (pages.checks, pages.failed))
    return 1 if pages.failed else 0


if __name__ == "__main__":
    sys.exit(main())
