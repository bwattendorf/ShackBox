#!/usr/bin/env python3
"""SET > Hotspot Passwords (issue #267) in the simulator
(sim/scripts/hotspot_pass.txt): a password typed there is saved in
HOTSPOT.TXT on its server's own line, the file's other lines untouched, and
it is never in the log.

    make -C src sim && python3 tools/test_sim_hotspot_pass.py [OUT_DIR]
"""
import os
import pathlib
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src/build/sim/shackbox-sim"
SCRIPT = REPO / "sim/scripts/hotspot_pass.txt"
BEFORE = b"# my notes\r\nDMR_PASSWORD@tgif.network=made-up-1\r\nNET2=off\r\nlast line"
AFTER = BEFORE + b"\r\nDMR_PASSWORD@3102.master.brandmeister.network=qwert\r\n"
checks = failed = 0


def ok(good, what):
    global checks, failed
    checks += 1
    if not good:
        failed += 1
        print("  FAIL", what)


with tempfile.TemporaryDirectory() as tmp:
    out = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else tmp + "/out")
    out.mkdir(parents=True, exist_ok=True)
    for name, before, after in (("there", BEFORE, AFTER), ("new", None, AFTER[len(BEFORE) + 2:])):
        card = pathlib.Path(tmp) / name
        (card / "SHACKBOX/CONFIG").mkdir(parents=True)
        f = card / "SHACKBOX/CONFIG/HOTSPOT.TXT"
        if before is not None:
            f.write_bytes(before)
        img = pathlib.Path(tmp) / (name + ".img")        # the card as the run left it
        r = subprocess.run([SIM, "-v", "-c", card, "-o", out, SCRIPT], capture_output=True, timeout=120,
                           env={**os.environ, "SIM_CARD_IMG": str(img)})
        log = r.stdout + r.stderr
        ok(r.returncode == 0, "%s: the simulator ran" % name)
        got = subprocess.run(["mtype", "-i", img, "::SHACKBOX/CONFIG/HOTSPOT.TXT"], capture_output=True,
                             env={**os.environ, "MTOOLS_SKIP_CHECK": "1"}).stdout
        ok(got == after, "%s: HOTSPOT.TXT: %r" % (name, got))
        ok(b"a DMR password saved" in log, "%s: the log says it was saved" % name)
        ok(b"qwert" not in log and b"made-up-1" not in log, "%s: no password in the log" % name)
        ok((out / "saved.png").exists() and (out / "used.png").exists(), "%s: the pictures" % name)
print("test_sim_hotspot_pass: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
