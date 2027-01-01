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

An app with a SETUP view (SETUP_KEY) is opened on it by its own key: EXIT
there closes the view and the app stays, as its return key does.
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


# The apps with views of their own, reached by touches: [(view, script
# lines)]. MORSE (src/apps/morse/morse_ui.c): tabs at y 61, x 33 + 67 a tab;
# keys at x 442: START/PLAY y 70, FILE/BOOK y 149. Its BOOK view picks the
# card's third file (sim/card's SAMPLE.TXT) and plays it; GAME runs a while so
# letters fall.
VIEWS = {
    "MORSE": [
        ("GEN", "ui touch 33 61\nwait 300\nui touch 442 70\nwait 2000\n"),
        ("ECHO", "ui touch 100 61\nwait 300\nui touch 442 70\nwait 2000\n"),
        ("KOCH", "ui touch 167 61\nwait 300\n"),
        ("GAME", "ui touch 234 61\nwait 300\nui touch 442 70\nwait 3000\n"),
        ("BOOK", "ui touch 301 61\nwait 300\n" + "ui touch 442 149\nwait 1500\n" * 3 +
         "ui touch 442 70\nwait 4000\n"),
        ("SET", "ui touch 368 61\nwait 300\n"),
    ],
}


# The apps with a SETUP view: the touch on the key that opens it. EXIT there
# closes the view first (WL GW's left the app, 2027-01-01).
SETUP_KEY = {"DXC": "442 209", "MESHCORE": "442 209", "WLGW": "442 209"}


# pictures whose names stand where the stations are, so may touch: only their
# text over text is let pass, nothing off the screen. AIS's radar at 10 km a
# ring: the script's ships are a few pixels apart
CROWDED = {"ais_6_radar_out.png"}


def app_list():
    mk = (REPO / "src" / "apps" / "pages.mk").read_text()
    return [a for line in re.findall(r"^(?:PAGE|TX_PAGE|TEMPLATE)_APPS\s*:=\s*(.*)$", mk, re.M) for a in line.split()]


def run(sim, out, script, args):
    # detect_odr_violation=1 (report only on a size mismatch), as
    # tools/soak_apps.py does: an app simulator links -Wl,-z,muldefs by
    # design (sim/sim.mk), so an app may override a module ShackBox also
    # has -- e.g. the identical dv_voice in apps/kit/kit_voice.c and
    # modes/m17.c (DPMR). The default odr check (2) flags that harmless,
    # deliberate duplicate; level 1 still catches real size-mismatch bugs.
    env = dict(os.environ,
               ASAN_OPTIONS="detect_leaks=0:halt_on_error=0:detect_odr_violation=1",
               UBSAN_OPTIONS="print_stacktrace=1")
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
    # every picture of the script: nothing off the screen, no text over text,
    # no caption too wide for its key (src/sim/fit.c), so a caption the app
    # only shows at run time is caught too. "covered" is not a fault here: a
    # reader, a keyboard or a note opened over the page is what many of them
    # show (the page as it opens is held to it, above)
    lines, want = [], []
    for line in script.read_text().splitlines():
        m = re.match(r"shot (\S+)", line)
        if m:
            lines += ["echo at " + m.group(1), "fit"]
            want.append(m.group(1))
        lines.append(line)
    fitted = pathlib.Path(out) / script.name
    fitted.write_text("\n".join(lines) + "\n")
    rc, text = run(str(sim), out, fitted, script_args(script))
    for n, said in re.findall(r"^at (\S+)$\n((?:(?!at ).*\n)*)", text, re.M):
        what = "off screen|too wide" if n in CROWDED else "off screen|over text|too wide"
        bad = re.findall(r"^fit: (?:" + what + r").*(?:\n^fit:   and .*)?", said, re.M)
        ok(re.search(r"^fit: \d+ faults$", said, re.M) and not bad, "%s: %s laid out: %s" % (app, n, "; ".join(bad)))
    ok(len(re.findall(r"^at \S+$", text, re.M)) == len(want), "%s: each picture's layout looked at" % app)
    pathlib.Path(out, app + "_script.err").write_text(text)
    ok(rc == 0, "%s: its script: status %s (%s_script.err)" % (app, rc, app))
    shots(out, re.findall(r"^shot (\S+)", script.read_text(), re.M), app)
    if san:
        sanitizer(text, app)


def views(app, sims, out, san):
    """each of VIEWS[app] in one run: its shot written and not blank, the app still there"""
    sim = sims / (app + "-sim")
    if not sim.exists():
        return                          # one() said so
    text = "wait 5000\n"
    for v, lines in VIEWS[app]:
        text += lines + "ui page\nshot %s-%s.png\n" % (app, v)
    p = pathlib.Path(out) / (app + "_views.txt")
    p.write_text(text + "ui key EXIT\nwait 11000\n")
    rc, err = run(str(sim), out, p, [])
    pathlib.Path(out, app + "_views.err").write_text(err)
    ok(rc == 0, "%s views: status %s (%s_views.err)" % (app, rc, app))
    ok(len(re.findall(r"^page %s\b" % re.escape(app), err, re.M)) == len(VIEWS[app]), "%s views: `ui page` names it in each" % app)
    ok(len(re.findall(r"^app EXIT:", err, re.M)) == 1, "%s views: EXIT hands back to ShackBox, once" % app)
    shots(out, ["%s-%s.png" % (app, v) for v, _ in VIEWS[app]], app)
    if san:
        sanitizer(err, app)


def run_lines(app, tag, lines, args, sims, out, san):
    """@lines as a script in @app's simulator (its output kept as APP_TAG.err): what it said"""
    p = pathlib.Path(out) / ("%s_%s.txt" % (app, tag))
    p.write_text(lines)
    rc, text = run(str(sims / (app + "-sim")), out, p, args)
    pathlib.Path(out, "%s_%s.err" % (app, tag)).write_text(text)
    ok(rc == 0, "%s %s: status %s (%s_%s.err)" % (app, tag, rc, app, tag))
    if san:
        sanitizer(text, app)
    return text


def exits(text):
    return len(re.findall(r"^app EXIT:", text, re.M))


def setup_exit(app, sims, out, san):
    """@app's SETUP view, opened by its own key: EXIT closes it and the app stays (APP_byhand.png: the view)"""
    if not (sims / (app + "-sim")).exists():
        return                          # one() said so
    text = run_lines(app, "byhand", "wait 5000\nui touch %s\nwait 500\nui page\nshot %s_byhand.png\nui key EXIT\nwait 1500\n"
                     "ui page\n" % (SETUP_KEY[app], app), [], sims, out, san)
    shots(out, [app + "_byhand.png"], app)
    said = re.findall(r"^page (.*)$", text, re.M)
    ok(said == [app + " SETUP", app], "%s: its key opens its SETUP, and EXIT there closes the view: %s" % (app, said))
    ok(exits(text) == 0, "%s: EXIT on its SETUP does not leave the app" % app)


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
            sims = REPO / "src" / "build" / ("sim-san" if args.san else "sim")
            one(app, sims, out, args.san)
            if app in VIEWS:
                views(app, sims, out, args.san)
            if app in SETUP_KEY:
                setup_exit(app, sims, out, args.san)
    ok(set(VIEWS) <= set(apps), "VIEWS names only apps there are: %s" % ", ".join(VIEWS))
    ok(set(SETUP_KEY) <= set(apps), "SETUP_KEY names only apps there are: %s" % ", ".join(SETUP_KEY))
    print("shots and logs in %s" % out)
    print("test_sim_apps: %d checks, %d failed" % (pages.checks, pages.failed))
    return 1 if pages.failed else 0


if __name__ == "__main__":
    sys.exit(main())
