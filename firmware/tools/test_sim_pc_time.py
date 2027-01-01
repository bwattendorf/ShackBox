#!/usr/bin/env python3
"""A PC's time where the GPS has none (issue #278, src/rtos/ontime.h), in
the screen simulator (docs/SIMULATOR.md). sim/scripts/pc_time.txt switches
the GPS off, gives a PC's time as tools/ic705_update.py --time does over
the USB cable, and lets two hours pass; sim/scripts/app_sat_pc_time.txt
does the same in SAT.BIN. Checked here:

- the console's answers: no time; the PC's held, then in use with how far
  off it may be; the GPS's time wins when it is back; 119 minutes old the
  PC's is still in use, 121 minutes old it is too old for the slots;
- FT8 decodes nothing without a time, and on the PC's time decodes the
  PC's slots;
- what each page says (the script's "texts"): FT8, WSPR, Scout, POTA and
  its field view, SET > Time Set and SAT name the PC and its time's age,
  in words that are not cut off; and say so when the PC's time is too old;
- "fit" finds no layout fault on FT8 and WSPR with those words.

JS8.BIN's page is not in the simulator: sim/js8_fit.c draws it
(tools/test_label_fit.py).

    make -C src sim && python3 tools/test_sim_pc_time.py [OUT_DIR [SIM_DIR]]

SIM_DIR: where the simulator's programs are (src/build/sim). Without them
it says so and counts a failed check, as a test that did not run is not a
pass. The shots are left in OUT_DIR (default a temporary folder). Prints
"test_sim_pc_time: N checks, M failed" as the host tests do.
"""
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

REPO = pathlib.Path(__file__).resolve().parent.parent
SCRIPT = REPO / "sim/scripts/pc_time.txt"
SAT_SCRIPT = REPO / "sim/scripts/app_sat_pc_time.txt"
SAT_CARD = REPO / "sim/card/IC-705/SAT"
# src/rtos/settings.h's ft8_call and ft8_grid, and a settings file, as tools/test_sim_fit.py makes one
FT8_CALL_AT, FT8_GRID_AT, SETTINGS_SIZE = 133, 145, 972
OLD = "PC time too old: send it again"
checks = failed = 0


def ok(good, what):
    global checks, failed
    checks += 1
    if not good:
        failed += 1
        print("  FAIL", what)


def run(sim, args, script, out):
    """the simulator on @script: its stdout (echo, texts, fit) and its stderr (the log, the console's answers)"""
    r = subprocess.run([str(sim), "-v", *args, "-o", str(out), str(script)], cwd=REPO, stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, text=True, errors="replace", timeout=900)
    ok(r.returncode == 0, "%s runs (exit %d): %s" % (script.name, r.returncode, r.stderr.strip()[-300:]))
    return r.stdout, r.stderr


def blocks(stdout):
    """{name: [lines]}: what the script printed after each "echo == name" """
    found, name = {}, None
    for line in stdout.splitlines():
        if line.startswith("== "):
            name = line[3:]
            found[name] = []
        elif name is not None:
            found[name].append(line)
    return found


def texts(block, whole=True):
    """the page's texts; @whole: only those not cut off"""
    found = []
    for line in block:
        m = re.match(r'text( cut off)?: "(.*)"$', line)
        if m and not (whole and m.group(1)):
            found.append(m.group(2))
    return found


def says(block, pattern, whole=True):
    """one of the page's texts is @pattern (a regular expression for all of it)"""
    return any(re.fullmatch(pattern, t) for t in texts(block, whole))


def names_pc(block):
    return any(re.search(r"\bPC\b", t) for t in texts(block, whole=False))


def cut_pc(block):
    """the page's texts that name the PC and are cut off"""
    return [m.group(1) for m in (re.match(r'text cut off: "(.*)"$', l) for l in block)
            if m and re.search(r"\bPC\b", m.group(1))]


def answers(stderr):
    """the console's answers to "time ..." """
    return [l for l in stderr.splitlines() if l.startswith("time") or l.startswith("  the PC's")]


def decodes(stderr):
    """[(the simulator's seconds, the slot's "HH:MM:SS")] of FT8's decodes in the log"""
    return [(float(m.group(1)), m.group(2)) for m in
            re.finditer(r"^\s*(\d+\.\d+) I ft8\s+FT8 (\d\d:\d\d:\d\d) \d+ decoded", stderr, flags=re.M)]


def pages(sim, out):
    stdout, stderr = run(sim, [], SCRIPT, out)
    b, a, d = blocks(stdout), answers(stderr), decodes(stderr)

    # the console
    ok(len(a) == 12, "twelve answers from the console (%d): %s" % (len(a), a))
    a += [""] * 12
    none = "time: none: no GPS time, and no PC's (tools/ic705_update.py --time, over the USB cable)"
    ok(a[0] == none, "GPS off: no time (%s)" % a[0])
    ok(a[1] == 'time: held, 2026-12-16 14:48:35.000 UTC; "time use MS" puts it to use', "time set: held (%s)" % a[1])
    ok(a[2] == "time use: ok", "time use (%s)" % a[2])
    ok(a[3] == "time: 2026-12-16 14:48:35.010 UTC, from the PC, 0 min old, within 12 ms",
       "in use: half the round trip of 20 ms added, 12 ms off at most (%s)" % a[3])
    ok(re.fullmatch(r"time: 2026-12-16 14:49:15\.0\d\d UTC, from the PC, 0 min old, within 1\d ms", a[4]),
       "40 s on: 40 s later by the PC's time (%s)" % a[4])
    ok(re.fullmatch(r"time: 2026-12-16 14:4\d:\d\d\.\d\d\d UTC, from the GPS", a[5]), "the GPS back: its time wins (%s)" % a[5])
    m = re.fullmatch(r"  the PC's, [01] min old: \+(\d+) ms from the GPS's", a[6])
    ok(m and 58000 < int(m.group(1)) < 62000, "and the PC's beside it, the minute ahead it was given (%s)" % a[6])
    ok(re.fullmatch(r"time: 2026-12-16 14:\d\d:\d\d\.\d\d\d UTC, from the PC, 1 min old, within \d\d ms", a[7]),
       "the GPS off again: the PC's again (%s)" % a[7])
    m = re.fullmatch(r"time: 2026-12-16 16:4\d:\d\d\.\d\d\d UTC, from the PC, 119 min old, within (\d+) ms", a[8])
    ok(m and 700 <= int(m.group(1)) <= 1000, "119 minutes old: in use, within a second (%s)" % a[8])
    ok(a[9] == "time: none: the PC's is 121 min old, too old for the slots (120 min at most): send it again",
       "121 minutes old: too old (%s)" % a[9])
    ok(a[10] == "time: the PC's forgotten", "time clear (%s)" % a[10])
    ok(a[11] == none, "and none again (%s)" % a[11])

    # FT8's slots: none without a time (40 s), then the PC's, a minute ahead of the GPS's here
    ok(not [x for x in d if x[0] < 55], "no time: FT8 decodes nothing (%s)" % d[:2])
    ok([x[1] for x in d if 55 <= x[0] < 90] == ["14:48:45", "14:49:00"],
       "the PC's time: FT8 decodes the PC's slots (%s)" % [x for x in d if x[0] < 90])
    ok("16:47:30" in [x[1] for x in d], "119 minutes old: FT8 still decodes its slots")

    # what the pages say
    for name in ("FT8, no time", "FT8, the PC's time", "WSPR, the PC's time", "Scout, the PC's time",
                 "Scout, the PC's time too old", "POTA, the PC's time",
                 "POTA's field view, the PC's time", "Time Set, the PC's time", "FT8, the PC's time 119 minutes old",
                 "FT8, the PC's time too old", "WSPR, the PC's time too old", "POTA, the PC's time too old",
                 "Time Set, the PC's time too old"):
        ok(name in b and b[name], "the script's \"%s\"" % name)
        b.setdefault(name, [])
    t = b["FT8, no time"]
    ok(says(t, "No UTC time: the GPS on") and not names_pc(t), "FT8 without a time says so, and no PC (%s)" % texts(t)[-8:])
    t = b["FT8, the PC's time"]
    ok(says(t, "PC 0 min") and not says(t, "GPS"), "FT8's slot bar: PC 0 min, not GPS (%s)" % texts(t)[-8:])
    ok(says(t, r"CQ [A-R]{2}\d\d"), "FT8 lists what it decoded on the PC's time")
    t = b["WSPR, the PC's time"]
    ok(says(t, r"Next slot in \d+ s; PC 0 min"), "WSPR's line ends with PC 0 min (%s)" % texts(t)[-6:])
    # Scout, scouting: on its first line (the second lies under the screen's edge with eleven bands listed)
    t = b["Scout, the PC's time"]
    ok(says(t, r"Scouting \d+m .*; PC 0 min"), "Scout's line ends with PC 0 min (%s)" % texts(t, whole=False)[-6:])
    t = b["Scout, the PC's time too old"]
    ok(says(t, r"Scouting \d+m; " + OLD), "Scout at 121 minutes: too old (%s)" % texts(t, whole=False)[-6:])
    t = b["POTA, the PC's time"]
    ok(says(t, r"14:\d\d UTC, PC 0 min"), "POTA's clock: the time, and PC 0 min (%s)" % texts(t)[-8:])
    t = b["POTA's field view, the PC's time"]
    ok(len([x for x in texts(t) if re.fullmatch(r"14:\d\d UTC, PC 0 min", x)]) == 2,
       "POTA's field view says it too (%s)" % texts(t)[-10:])
    t = b["Time Set, the PC's time"]
    ok(says(t, "PC time, 0 min old"), "Time Set: PC time, 0 min old (%s)" % texts(t)[-6:])
    t = b["FT8, the PC's time 119 minutes old"]
    ok(says(t, "PC 119 min"), "FT8 at 119 minutes: PC 119 min (%s)" % texts(t)[-8:])
    t = b["FT8, the PC's time too old"]
    ok(says(t, OLD) and not says(t, r"PC \d+ min"), "FT8 at 121 minutes: too old (%s)" % texts(t)[-8:])
    t = b["WSPR, the PC's time too old"]
    ok(says(t, OLD), "WSPR at 121 minutes: too old (%s)" % texts(t)[-6:])
    t = b["POTA, the PC's time too old"]
    ok(says(t, OLD) and says(t, r"no UTC time \(GPS\)"), "POTA at 121 minutes: no time, the PC's too old (%s)" % texts(t)[-8:])
    t = b["Time Set, the PC's time too old"]
    # the clock shows the younger of the PC's time and the GPS's earlier one: the GPS was on again after the PC gave its time
    ok(says(t, r"runs on, GPS lost \d+ s"), "Time Set at 121 minutes: the GPS's earlier time, the younger (%s)" % texts(t)[-6:])
    for name in sorted(b):
        ok(not cut_pc(b[name]), "%s: no words of the PC's time are cut off (%s)" % (name, cut_pc(b[name])))
    for name in ("FT8, the PC's time", "WSPR, the PC's time", "FT8, the PC's time 119 minutes old",
                 "FT8, the PC's time too old", "WSPR, the PC's time too old"):
        ok("fit: 0 faults" in b[name], "fit: no fault on %s (%s)" % (name, [l for l in b[name] if l.startswith("fit")]))


def sat(sim, out):
    card = pathlib.Path(tempfile.mkdtemp(prefix="sim_pc_time_card_"))
    try:
        s = bytearray(SETTINGS_SIZE)
        s[FT8_CALL_AT:FT8_CALL_AT + 6] = b"N0CALL"
        s[FT8_GRID_AT:FT8_GRID_AT + 4] = b"IO91"           # the place when the GPS has no fix
        shutil.copytree(SAT_CARD, card / "IC-705" / "SAT")
        (card / "IC-705" / "SETTINGS.BIN").write_bytes(
            b"IC705SET" + struct.pack("<HHII", 3, len(s), 1, zlib.crc32(s)) + s)
        stdout, stderr = run(sim, ["-f", "145500000", "FM", "-c", str(card)], SAT_SCRIPT, out)
    finally:
        shutil.rmtree(card, ignore_errors=True)
    b, a = blocks(stdout), answers(stderr)
    for name in ("SAT, the GPS's time", "SAT, no time", "SAT, the PC's time", "SAT, the PC's time too old"):
        ok(name in b and b[name], "the script's \"%s\"" % name)
        b.setdefault(name, [])
    ok(len(a) == 5 and a[-2].endswith("from the PC, 0 min old, within 12 ms") and
       a[-1].startswith("time: none: the PC's is 120 min old, too old"), "SAT.BIN has the console's time (%s)" % a)
    t = b["SAT, the GPS's time"]
    ok(says(t, "SO-50") and not names_pc(t), "SAT on the GPS's time: passes, no PC named (%s)" % texts(t)[-4:])
    t = b["SAT, no time"]
    ok(says(t, "No UTC yet: passes need the GPS's time") and not says(t, "SO-50"), "SAT without a time: no passes (%s)" % texts(t)[-4:])
    t = b["SAT, the PC's time"]
    ok(says(t, "SO-50"), "SAT on the PC's time: passes")
    # the note's two lines reach 3 pixels under the screen's edge, as its "No GPS fix and no grid ..." does: "cut off" to "texts",
    # all of the letters on the screen (the shot)
    ok(says(t, r"Place from the grid \(no GPS fix\): times approximate; PC time, 0 min old", whole=False),
       "SAT's note: the grid's place and PC time, 0 min old (%s)" % texts(t, whole=False)[-4:])
    t = b["SAT, the PC's time too old"]
    ok(says(t, OLD) and not says(t, "SO-50"), "SAT two hours on: too old, no passes (%s)" % texts(t)[-4:])


def main():
    out = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path(tempfile.mkdtemp(prefix="sim_pc_time_"))
    sim_dir = pathlib.Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else REPO / "src/build/sim"
    out.mkdir(parents=True, exist_ok=True)
    for name, part in (("shackbox-sim", pages), ("SAT-sim", sat)):
        if (sim_dir / name).exists():
            part(sim_dir / name, out.resolve())
        else:
            ok(False, "no %s: make -C src sim first" % (sim_dir / name))
    print("test_sim_pc_time: %d checks, %d failed" % (checks, failed))
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
