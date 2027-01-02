#!/usr/bin/env python3
"""MENU > DV GW > LIVE in the simulator (sim/scripts/hotspot_live.txt,
sim/fake_hotspot.c: made-up calls and networks): the key RADIO / TERMINAL /
HOTSPOT turns exactly the switches it says, HOTSPOT only by START and only
with nothing missing, and the radio's own frequency comes back; no text is
cut off or covered.

    make -C src sim && python3 tools/test_sim_hotspot_live.py [OUT_DIR]
"""
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src/build/sim/shackbox-sim"
SCRIPT = REPO / "sim/scripts/hotspot_live.txt"
DUP_MINUS = 1                           # duplex.h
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
    card = pathlib.Path(tmp) / "card"
    (card / "SHACKBOX/CONFIG").mkdir(parents=True)
    shutil.copy(REPO / "card/WORLD.MAP", card / "WORLD.MAP")
    (card / "SHACKBOX/CONFIG/HOTSETS.TXT").write_text(
        "Parrot|DMR|master.example.net|62031|9990P|A|2|1|0||\n"
        "World|DMR|master.example.net|62031|91|A|2|1|0||\n"
        "My state|DMR|master.example.net|62031|3100|A|2|1|0||\n")
    r = subprocess.run([SIM, "-v", "-c", card, "-o", out, SCRIPT], capture_output=True, text=True, timeout=180)
    said = r.stdout + r.stderr
    (out / "said.txt").write_text(said)
    ok(r.returncode == 0, "the simulator ran: " + r.stderr[-300:])
    s = [dict(x.split("=") for x in l.split()) for l in re.findall(r"hotlook: (.*)", said)]
    ok(len(s) == 25, "%d states said" % len(s))
    s += [{}] * 25

    def state(i, what, **want):
        got = {k: s[i].get(k) for k in want}
        ok(got == {k: str(v) for k, v in want.items()}, "%s: %s" % (what, got))

    state(0, "START touched with no FREQ and Transmit OFF", link=0, term=0, live=0, relay=0, rf_tx=0, hz=146940000)
    state(1, "a saved setup touched", link=0, term=0, live=0, relay=0, rf_tx=0, hz=146940000)
    state(2, "TERMINAL: RELAY and RF TX off", link=1, term=1, live=0, relay=0, rf_tx=0, hz=146940000)
    state(3, "HOTSPOT touched: only asked", link=1, term=1, live=0, relay=0, rf_tx=0, hz=146940000)
    state(4, "START: on for now, nothing saved", link=1, term=0, live=3, relay=0, rf_tx=0, hz=433650000, mode="DMR")
    state(5, "RADIO: as before", link=0, term=0, live=0, relay=0, rf_tx=0, hz=146940000, mode="FM")
    state(6, "RADIO after the operator tuned", link=0, term=0, live=0, relay=0, rf_tx=0, hz=145500000)
    state(7, "START, on FREQ already: simplex", live=3, hz=433650000, mode="DMR", dup=0)
    state(8, "RADIO: its shift and tone back", live=0, hz=433650000, mode="DMR", dup=DUP_MINUS, tone="1/8")
    state(9, "a tone set by hand meanwhile stays", live=0, hz=433650000, mode="DMR", dup=DUP_MINUS, tone="1/20")
    state(10, "START after POWER was changed: asked again", link=0, live=0, hz=145500000)
    state(11, "a saved setup touched: the question gone", link=0, live=0, hz=145500000)
    state(12, "START with FREQ outside the bands", link=0, live=0, hz=145500000)
    state(13, "LIVE closed", link=0, term=0, live=0, relay=0, rf_tx=0, hz=145500000)
    # SETUP > RF while START's RELAY (1) and RF TX (2) are on: a touch acts
    # on what the row shows, and on that row alone
    state(14, "SETUP opened after START", link=1, live=3, relay=0, rf_tx=0)
    state(15, "RELAY touched: that off, RF TX as it was", link=1, live=2, relay=0, rf_tx=0)
    state(16, "RF TX touched: off, and not saved ON", link=1, live=0, relay=0, rf_tx=0)
    state(17, "RELAY shown OFF, touched: ON", link=1, live=0, relay=1, rf_tx=0)
    state(18, "RF TX's byte of 2, shown OFF, touched: ON", live=0, relay=2, rf_tx=1)
    state(19, "both saved ON too, RF TX touched", live=1, relay=1, rf_tx=0)
    state(20, "and RELAY: all off", live=0, relay=0, rf_tx=0)
    state(21, "TERM on from the console", link=1, term=1, live=0, relay=0, rf_tx=0)

    def rows(name):
        got = re.findall(r'^text: "(.*)"$', said.split("setup %s\n" % name, 1)[-1].split("\ntexts:", 1)[0], re.M)
        return [got[got.index(k) + 1] if k in got else "-" for k in ("RELAY", "RF TX")]

    for name, want in (("started", ["ON", "ON"]), ("relay", ["OFF", "ON"]), ("rftx", ["OFF", "OFF"]), ("two", ["OFF", "OFF"]),
                       ("term", ["OFF", "OFF"])):
        ok(rows(name) == want, "SETUP > RF, %s: RELAY and RF TX show %s" % (name, rows(name)))
    # RF MODE AUTO
    state(22, "AUTO, START on FREQ already", live=3, hz=433650000, dup=0)
    state(23, "RADIO: the shift and the tone back", live=0, link=0, hz=433650000, dup=DUP_MINUS, tone="1/8")
    ok("tuned" in s[22] and s[22]["tuned"] == s[23].get("tuned"), "and nothing asked of AUTO's tuning (%s, %s)" % (s[22].get("tuned"), s[23].get("tuned")))
    # NET VOICE
    air = "RF TX ON: network calls go on the air"
    voice = [said.split("voice %s\n" % k, 1)[-1].split("\ntexts:", 1)[0] for k in ("hotspot", "off")]
    ok('"%s"' % air in voice[0] and "Receive only" not in voice[0], "NET VOICE says that its rooms go on the air: " + voice[0])
    ok(air not in voice[1], "NET VOICE with LINK off: " + voice[1])
    state(24, "LINK off there", link=0, live=0, relay=0, rf_tx=0)
    for i, x in enumerate(s[:25]):
        ok(x.get("asked") == "0" and x.get("keyed") == "-1", "%d: nothing asked for the transmitter (%s)" % (i, x))
    # "fit text": a text cut off or off the screen, or covered by a key. What
    # a page over the whole screen or the question lies over is not looked at
    page, n, lines, under = "", 0, [], set()
    dvgw = '173,66-368,82 "not linked"'         # DV GW's own, under LIVE: cut by design
    for line in r.stdout.splitlines():
        if line.startswith("page "):
            page, lines, under = line[5:], [], {dvgw}
        elif line.startswith("fit:   by ") and lines:
            last = lines.pop()
            if re.search(r"by (0,\d+-479,\d+|20,45-459,224) ", line):
                under.add(last.split(" ", 2)[2])
            else:
                lines.append(last + line[4:])
        elif re.match(r"fit: \d+ faults$", line):
            n += 1
            left = [x for x in lines if x.replace("cut off", "covered").split(" ", 2)[2] not in under]
            ok(not left, "%s: %s" % (page, "\n    ".join(left)))
        elif line.startswith("fit: "):
            lines.append(line)
    ok(n == 11, "%d pages checked for texts" % n)

print("test_sim_hotspot_live: %d checks, %d failed" % (checks, failed))
sys.exit(failed != 0)
