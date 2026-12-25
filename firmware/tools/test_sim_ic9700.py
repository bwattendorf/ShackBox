#!/usr/bin/env python3
"""The simulator as an IC-9700 (docs/SIMULATOR.md, "Another radio").

Builds the simulator, drives the second receiver and the IC-9700's keys by
script, and reads back the "rx" lines. Also: a plain run knows none of it.
Not part of make test, which does not build LVGL (as the other
tools/test_sim_*.py)."""
import pathlib
import subprocess
import sys
import tempfile

FW = pathlib.Path(__file__).resolve().parent.parent
SIM = FW / "src/build/sim/shackbox-sim"
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print("test_sim_ic9700.py: " + what)


def run(script, *opts):
    with tempfile.TemporaryDirectory() as d:
        f = pathlib.Path(d) / "s.txt"
        f.write_text(script)
        r = subprocess.run([str(SIM), *opts, "-o", d, str(f)], capture_output=True, text=True, timeout=120)
    return r.returncode, [x[3:] for x in r.stdout.splitlines() if x.startswith("rx ")], r.stderr


def same(script, want):
    """each "rx" of the script, on an IC-9700"""
    code, got, err = run(script, "-r", "ic9700")
    check(code == 0, f"stopped: {err[-200:]}")
    check(got == want, f"{script!r}:\n  got  {got}\n  want {want}")


M, S = "MAIN 144.200.00 USB", "SUB 432.100.00 USB"


def main():
    r = subprocess.run(["make", "-s", "-C", str(FW / "src"), "sim"], capture_output=True, text=True)
    check(r.returncode == 0, "the simulator did not build: " + r.stderr[-400:])
    if r.returncode:
        return done()
    same("wait 200\nrx\n", [f"{M}  TX | {S} | chosen MAIN"])
    # OFF picks SUB, M/S picks MAIN; choosing SUB does not move the transmitter
    same("ui key OFF\nrx\nui key M/S\nrx\n", [f"{M}  TX | {S} | chosen SUB", f"{M}  TX | {S} | chosen MAIN"])
    # pushing the chosen one again changes nothing
    same("ui key M/S\nrx\n", [f"{M}  TX | {S} | chosen MAIN"])
    # held: they change places, whichever is chosen
    same("ui key M/S hold\nrx\nui key OFF\nui key M/S hold\nrx\n",
         ["MAIN 432.100.00 USB  TX | SUB 144.200.00 USB | chosen MAIN", f"{M}  TX | {S} | chosen SUB"])
    # satellite mode: SUB is the uplink, whatever is chosen
    same("rx sat on\nui key OFF\nrx\nrx sat off\n",
         [f"{M} | {S}  TX | chosen MAIN", f"{M} | {S}  TX | chosen SUB", f"{M}  TX | {S} | chosen SUB"])
    # Dualwatch off leaves MAIN; SUB cannot be chosen then, and comes back
    same("ui key OFF\nui key OFF hold\nrx\nui key OFF\nrx\nui key OFF hold\nrx\n",
         [f"{M}  TX | SUB off | chosen MAIN"] * 2 + [f"{M}  TX | {S} | chosen MAIN"])
    # tuning moves the chosen receiver only
    code, got, _ = run("ui key OFF\nui dial MAIN 5\nwait 300\nrx\n", "-r", "ic9700")
    check(code == 0 and got and got[0].startswith(M) and S not in got[0], f"the dial on SUB: {got}")
    # keys: names in any case; TRANSMIT keys nothing; a 705-only name is no key here
    code, _, err = run("ui key transmit\nui key nb\nui key afc/auto_tune\nui key menu\nui key exit\n", "-r", "ic9700")
    check(code == 0 and "TRANSMIT: refused" in err and "NB: no use in ShackBox yet" in err, "keys: " + err[-200:])
    check(run("ui key TWIN_PBT_push\n", "-r", "ic9700")[0] != 0, "the 705's PBT push is a key here")
    # and the IC-705 as it was
    check(run("rx\n")[0] != 0, "a plain run has a second receiver")
    check(run("ui key M/S\n")[0] != 0, "a plain run has M/S")
    check(run("ui key TWIN_PBT_push\nui key MENU\n")[0] == 0, "a plain run lost a key")
    check(run("wait 100\n", "-r", "ic7100")[0] == 2, "an unknown radio was taken")
    return done()


def done():
    print(f"test_sim_ic9700.py: {checks} checks, {failed} failed")
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
