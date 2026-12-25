#!/usr/bin/env python3
"""Every card app (src/apps/pages.mk) run in its simulator under SD-card
faults, to prove that a missing, pulled, full or damaged card gives a plain
message and never a hang or a crash (docs/SIMULATOR.md, "Card faults").

    python3 tools/test_sim_card_faults.py [--san] [--out DIR] [--only NAME]
                                          [--scenario NAME]

For each app and each scenario it builds a script of: open the app, inject
the fault, then the app's own script (tools/test_sim_apps.py, so the same
touches that read and write the card), then EXIT. It checks the run did not
hang (a timeout) or crash (a non-zero status, or a sanitizer report with
--san), that every shot is written and not blank (a plain message, never an
empty screen), and that the app handed back to ShackBox. The scenarios:

  nocard    -c none: no card from boot, so the first read meets it
  out       the card pulled out while the app runs (every read and write fails)
  writefail a full, write-protected or dying card: every write fails
  readfail  a card gone bad: every read fails
  badcard   -c a card whose data files are empty, huge or damaged (made here)

The card faults are injected by sim/sim_common.c's "card" command and the
"-c none" boot, on tests/host/host.c's write/read failure hooks; no firmware
behaviour is faked. Prints "test_sim_card_faults: N checks, M failed".
"""
import argparse
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

import test_sim_all_pages as pages
import test_sim_apps as apps

REPO = pathlib.Path(__file__).resolve().parent.parent
ok = pages.ok

SCENARIOS = ["nocard", "out", "writefail", "readfail", "badcard"]

# How each card file is damaged for the "badcard" scenario, spreading the
# empty / huge / damaged cases over the files the apps read. The card still
# mounts: only data files change, never the FAT or a boot file. "huge" is
# 8 MB (it fits the ~33 MB image and is bigger than any app's read buffer),
# "empty" is 0 bytes, "damaged" is random bytes (non-UTF-8 included) with a
# truncated tail.
DAMAGE = {
    "IC-705/SAT/TLE.TXT": "huge",
    "IC-705/SAT/SATS.TXT": "empty",
    "IC-705/MORSE/CALLS.TXT": "damaged",
    "IC-705/MORSE/SAMPLE.TXT": "empty",
    "IC-705/REPEATER.CSV": "empty",
    "IC-705/RPT.CSV": "damaged",
    "IC-705/HOME.CSV": "damaged",
    "IC-705/EMNETS.CSV": "damaged",
    "IC-705/EMBATT.CSV": "empty",
    "IC-705/POTA/PARKS.CSV": "damaged",
    "IC-705/POTA/POTASPOT.JSN": "damaged",
    "IC-705/POTA/SOTASPOT.JSN": "empty",
    "IC-705/TILES.THM": "damaged",
    "IC-705/SUNSET.THM": "empty",
    "SHACKBOX/CONFIG/PRESETS.TXT": "huge",
    "SHACKBOX/CONFIG/SCANNER.CSV": "damaged",
    "SHACKBOX/CONFIG/MEMORY.CSV": "damaged",
    "SHACKBOX/CONFIG/CHIRP.CSV": "empty",
    "SHACKBOX/CONFIG/DVDIR.BIN": "damaged",
    "SHACKBOX/CONFIG/WEATHER.BIN": "damaged",
}


def make_bad_card(dst):
    """A copy of sim/card with its data files empty, huge or damaged."""
    src = REPO / "sim" / "card"
    if os.path.exists(dst):
        shutil.rmtree(dst)
    shutil.copytree(src, dst)
    rnd = __import__("random").Random(1)
    for rel, how in DAMAGE.items():
        p = pathlib.Path(dst) / rel
        if not p.exists():
            continue
        if how == "empty":
            p.write_bytes(b"")
        elif how == "huge":
            with open(p, "wb") as f:
                line = (b"X" * 200 + b"\n")
                for _ in range(8 * 1024 * 1024 // len(line)):
                    f.write(line)
        else:                           # damaged: random bytes, a short tail
            p.write_bytes(bytes(rnd.getrandbits(8) for _ in range(rnd.randint(1, 300))))


def app_script_body(app):
    """the app's own script (tools/test_sim_apps.py) as lines and its args,
    without the comment header; its shots keep their names"""
    script = REPO / "sim" / "scripts" / ("app_%s.txt" % app.lower())
    if not script.exists():
        return None, []
    return script.read_text(), apps.script_args(script)


def run(sim, out, script, args):
    # detect_odr_violation=0: the per-app simulators link the mode files with
    # -Wl,-z,muldefs (sim/sim.mk), merging their tentative "dv_voice" globals
    # as the ARM build's common symbols do; that merge is not a bug, but ASan
    # reports it as an odr-violation at start-up, so turn its detector off.
    env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=0:detect_odr_violation=0",
               UBSAN_OPTIONS="print_stacktrace=1")
    try:
        r = subprocess.run([sim, "-v", "-o", out, *args, str(script)], capture_output=True,
                           text=True, timeout=180, env=env, errors="replace")
    except subprocess.TimeoutExpired:
        return None, "TIMEOUT"
    return r.returncode, r.stdout + r.stderr


def one(app, scenario, sims, out, badcard, san):
    sim = sims / (app + "-sim")
    if not ok(sim.exists(), "%s: its simulator is not built: make -C src sim" % app):
        return
    body, sargs = app_script_body(app)
    if not ok(body is not None, "%s: has a script (app_%s.txt)" % (app, app.lower())):
        return
    tag = "%s_%s" % (app, scenario)
    lines = ["wait 5000", "ui page", "fit", "shot %s_open.png" % tag]
    args = list(sargs)
    if scenario == "nocard":
        args = ["-c", "none"] + args
    elif scenario == "badcard":
        args = ["-c", str(badcard)] + args
    elif scenario in ("out", "writefail", "readfail"):
        lines.append("card " + scenario)
    # the app's own touches (its own EXIT dropped: we add ours at the end, so
    # the app stays alive for the final shot). Each shot renamed so scenarios
    # do not clash, with "echo at NAME"/"fit" before it to read the layout.
    want = []
    for ln in body.splitlines():
        if re.match(r"\s*ui\s+key\s+EXIT\b", ln, re.I):
            continue
        m = re.match(r"shot (\S+)", ln)
        if m:
            n = "%s_%s" % (tag, m.group(1))
            lines += ["echo at %s" % n, "fit", "shot %s" % n]
            want.append(n)
        else:
            lines.append(ln)
    end = "%s_end.png" % tag
    lines += ["echo at %s" % end, "fit", "shot %s" % end]
    # hand back: with the app script's own EXITs dropped above, an app may be
    # several modal views deep (MESSAGES: an editor with its on-screen
    # keyboard and a CHECK note), so press EXIT enough times to unwind it.
    # Once the app has handed back (one "app EXIT:") the surplus presses go
    # to ShackBox and add no more, so the "handed back once" check still holds.
    for _ in range(10):
        lines += ["ui key EXIT", "wait 500"]
    lines.append("wait 11000")
    want.append(end)
    script = pathlib.Path(out) / (tag + ".txt")
    script.write_text("\n".join(lines) + "\n")
    rc, text = run(str(sim), out, script, args)
    pathlib.Path(out, tag + ".err").write_text(text if text else "")
    if not ok(rc is not None, "%s/%s: did not hang (no timeout)" % (app, scenario)):
        return
    ok(rc == 0, "%s/%s: no crash: status %s (%s.err)" % (app, scenario, rc, tag))
    ok(len(re.findall(r"^app EXIT:", text, re.M)) == 1,
       "%s/%s: EXIT hands back to ShackBox, once" % (app, scenario))
    # per shot: off-screen is always a fault; over-text only where the baseline
    # does not tolerate it (tools/test_sim_apps.py CROWDED: the AIS radar ring)
    for n, said in re.findall(r"^at (\S+)$\n((?:(?!^at ).*\n)*)", text, re.M):
        what = "off screen" if any(n.endswith(c) for c in apps.CROWDED) else "off screen|over text"
        faults = re.findall(r"^fit: (?:" + what + r").*", said, re.M)
        ok(not faults, "%s/%s: %s laid out: %s" % (app, scenario, n, "; ".join(faults)))
    # every shot the script asked for: written and not blank
    for n in want:
        p = os.path.join(out, n)
        if ok(os.path.exists(p), "%s/%s: %s written" % (app, scenario, n)):
            _, _, rows = pages.png_read(p)
            ok(not pages.blank(rows, pages.W), "%s/%s: %s not blank" % (app, scenario, n))
    if san:
        for line in text.splitlines():
            if pages.SAN_RE.search(line):
                ok(False, "%s/%s: sanitizer: %s" % (app, scenario, line.strip()))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--san", action="store_true")
    ap.add_argument("--out")
    ap.add_argument("--only")
    ap.add_argument("--scenario", choices=SCENARIOS)
    args = ap.parse_args()
    out = args.out or tempfile.mkdtemp(prefix="sim_faults_")
    os.makedirs(out, exist_ok=True)
    badcard = pathlib.Path(out) / "badcard"
    make_bad_card(str(badcard))
    sims = REPO / "src" / "build" / ("sim-san" if args.san else "sim")
    scns = [args.scenario] if args.scenario else SCENARIOS
    app_names = apps.app_list()
    ok(app_names, "src/apps/pages.mk names the page apps")
    for app in app_names:
        if args.only and args.only.upper() != app:
            continue
        for sc in scns:
            one(app, sc, sims, out, badcard, args.san)
    print("shots and logs in %s" % out)
    print("test_sim_card_faults: %d checks, %d failed" % (pages.checks, pages.failed))
    return 1 if pages.failed else 0


if __name__ == "__main__":
    sys.exit(main())
