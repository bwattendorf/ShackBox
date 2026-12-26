#!/usr/bin/env python3
"""The one-touch entry card in the simulator (sim/scripts/qso_entry.txt):
opened from the console, drawn, read, closed. It crashed once when two
branches gave one name (qso_needed_line) to two functions: each passed its
own tests, and nothing opened the card in the merged program.

Needs the simulator built first (make -C src sim)."""
import pathlib
import re
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src" / "build" / "sim" / "shackbox-sim"
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print("test_sim_qso:", what)


if not SIM.exists():
    check(False, "%s not built (make -C src sim)" % SIM)
else:
    with tempfile.TemporaryDirectory() as d:
        r = subprocess.run([str(SIM), "-v", "-o", d, str(REPO / "sim/scripts/qso_entry.txt")], cwd=REPO,
                           capture_output=True, text=True, timeout=120)
        out = r.stdout + r.stderr
        check(r.returncode == 0, "the simulator ended with %d" % r.returncode)
        check('qso: open="1"' in out, "the card did not open:\n" + out[-800:])
        check('qso: call="K1ABC"' in out, "the call is not on the card")
        check(out.count('qso: open="0"') == 1, "the card did not close")
        check((pathlib.Path(d) / "qso_entry.png").exists(), "no picture")
        # the main screen's LOG key: FUNCTION > LOG opens the card from the radio
        r = subprocess.run([str(SIM), "-v", "-o", d, str(REPO / "sim/scripts/qso_funckey.txt")], cwd=REPO,
                           capture_output=True, text=True, timeout=120)
        out = r.stdout + r.stderr
        check(r.returncode == 0, "FUNCTION > LOG: the simulator ended with %d" % r.returncode)
        check('qso: open="1"' in out, "FUNCTION > LOG did not open the card:\n" + out[-800:])
        check('mode="FM"' in out, "FUNCTION > LOG: the card is not the radio's mode")
        check((pathlib.Path(d) / "qso_funckey.png").exists(), "no FUNCTION > LOG picture")
        # the RX HISTORY LOG key: a received call into the card
        r = subprocess.run([str(SIM), "-v", "-o", d, str(REPO / "sim/scripts/qso_history.txt")], cwd=REPO,
                           capture_output=True, text=True, timeout=120)
        out = r.stdout + r.stderr
        check(r.returncode == 0, "RX HISTORY LOG: the simulator ended with %d" % r.returncode)
        check('qso: open="1"' in out, "RX HISTORY LOG did not open the card:\n" + out[-800:])
        check('qso: call="K1ABC"' in out, "RX HISTORY LOG: the call is not on the card")
        check('submode="DSTAR"' in out, "RX HISTORY LOG: the DV kind is not the submode")
        check((pathlib.Path(d) / "qso_history.png").exists(), "no RX HISTORY LOG picture")
        check('path="Direct"' in out, "RX HISTORY LOG: a call on a simplex channel is not direct")
        r = subprocess.run([str(SIM), "-v", "-o", d, str(REPO / "sim/scripts/qso_history_rpt.txt")], cwd=REPO,
                           capture_output=True, text=True, timeout=120)
        out = r.stdout + r.stderr
        check('qso: call="K1ABC"' in out, "RX HISTORY LOG, a repeater's: the call is not on the card")
        check('path="Repeater"' in out, "RX HISTORY LOG: a call through a repeater is not logged so")
        # a long call with its needed mark is not cut in the list
        r = subprocess.run([str(SIM), "-v", "-o", d, str(REPO / "sim/scripts/history_long.txt")], cwd=REPO,
                           capture_output=True, text=True, timeout=120)
        out = r.stdout + r.stderr
        check("dots: 0 texts cut" in out, "RX HISTORY: a long call is cut:\n" +
              "\n".join(re.findall(r"dots: .*", out)))
        # the FT8 LOG at 73: a finished contact offered on the card, mode FT8
        r = subprocess.run([str(SIM), "-v", "-o", d, str(REPO / "sim/scripts/qso_ft8.txt")], cwd=REPO,
                           capture_output=True, text=True, timeout=120)
        out = r.stdout + r.stderr
        check(r.returncode == 0, "FT8 LOG: the simulator ended with %d" % r.returncode)
        check('qso: open="1"' in out, "FT8 LOG did not open the card:\n" + out[-800:])
        check('qso: call="K1ABC"' in out, "FT8 LOG: the call is not on the card")
        check('mode="FT8"' in out, "FT8 LOG: the ADIF mode is not FT8")
        check('rst="-06/+02"' in out, "FT8 LOG: the reports are not from the contact")
        check('grid="FN31"' in out, "FT8 LOG: the grid is not from the contact")
        check((pathlib.Path(d) / "qso_ft8.png").exists(), "no FT8 LOG picture")
        # the needed alert (ft8_ui.c): heard, once a slot, not for old decodes
        r = subprocess.run([str(SIM), "-v", "-o", d, str(REPO / "sim/scripts/needed_sound.txt")], cwd=REPO,
                           capture_output=True, text=True, timeout=120)
        n = [int(x) for x in re.findall(r"sim: needed sound (\d+)", r.stdout + r.stderr)]
        check(len(n) == 4 and n[1] == n[0], "needed sound: a sound as the page opened: %s" % n)
        check(len(n) == 4 and 1 <= n[2] - n[1] <= 2, "needed sound: not one a slot in two slots: %s" % n)
        check(len(n) == 4 and n[3] == n[2], "needed sound: old decodes sounded: %s" % n)
print("test_sim_qso: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
