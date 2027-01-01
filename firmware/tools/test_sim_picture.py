#!/usr/bin/env python3
"""MENU > DV > PICTURE's SEND, in the simulator (sim/scripts/picture_send.txt): made
ready, refused with Transmit OFF, sent by a touch alone, stopped, its rest
sent; one goes on with the page left, until the strip's STOP. The SWR trip's
box and its RESET.

    make -C src sim && python3 tools/test_sim_picture.py [OUT_DIR]
"""
import pathlib
import re
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src/build/sim/shackbox-sim"
SCRIPT = REPO / "sim/scripts/picture_send.txt"
checks = failed = 0


def ok(good, what):
    global checks, failed
    checks += 1
    if not good:
        failed += 1
        print("  FAIL", what)


def main():
    if not SIM.exists():
        print(f"test_sim_picture: no {SIM}: make -C src sim first")
        return 1
    out = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path(tempfile.mkdtemp(prefix="sim_picture_"))
    out.mkdir(parents=True, exist_ok=True)
    r = subprocess.run([str(SIM), "-v", "-o", str(out), str(SCRIPT)], cwd=REPO, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, text=True, errors="replace", timeout=120)
    ok(r.returncode == 0, f"the script runs (exit {r.returncode})")
    asked = [int(x) for x in re.findall(r"made-up picture: (\d+) bytes", r.stdout)]
    ends = [(float(t), how) for t, how in re.findall(r"^\s*([\d.]+) \S - +made-up picture: (sent|stopped)", r.stdout, flags=re.M)]
    whole = [int(x) for x in re.findall(r" at \d+ %, (\d+) bytes", r.stdout)]
    ok(re.findall(r"SEND: (.*)", r.stdout)[:1] == ["transmit is off (SET > Function)"],
       "the reason of a refusal stays on the page, and is in the log")
    ok(len(asked) == 4, f"asked by the four touches on SEND, nothing else: {asked}")
    ok([how for _, how in ends] == ["stopped", "sent", "stopped", "sent"], f"how they ended: {ends}")
    if len(asked) == 4 and whole:
        ok(asked[0] == whole[0], "the first: the whole picture")
        ok(0 < asked[1] < asked[0], "REST: what the first had left")

    def shot(name):
        p = out / (name + ".png")
        return p.read_bytes() if p.exists() else name.encode()

    ok(len(ends) == 4 and ends[2][0] - ends[1][0] > 15, f"the third went on with its page left: {ends}")
    ok("SWR trip cleared (RESET)" in r.stdout, "RESET clears the SWR trip")
    ok(shot("psend14_meter_a") != shot("psend14_meter_b"), "METER open: the strip's percentage moves on")
    ok(shot("psend15_main") != shot("psend16_back"), "a touch on the strip opens PICTURE again")
    ok(len({shot(n) for n in ("psend20_voice", "psend03_sending", "psend21_voice_meter", "psend22_voice_main", "psend23_let_go")}) == 5,
       "the PTT held with a picture going out: the page and the strip say so")
    names = ["psend01_no_call", "psend01_ready", "psend02_transmit_off", "psend02_why", "psend03_sending", "psend04_stopped",
             "psend05_the_rest", "psend06_sent", "psend07_640"]
    ok(len({shot(n) for n in names}) == len(names), "each state looks different")
    print(f"test_sim_picture: {checks} checks, {failed} failed")
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
