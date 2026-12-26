#!/usr/bin/env python3
"""Call alert in the screen simulator (docs/CALL_ALERT.md).

    python3 tools/test_sim_call_alert.py [OUTDIR]

Runs sim/scripts/call_alert.txt (made-up calls to a made-up station) on
src/build/sim/shackbox-sim (make -C src sim) and reads what the console's
"call" says after each step: who was taken as calling us, how often, what
was looked at; a talk group call, a network's room and OFF give nothing;
"fit text" finds nothing cut off or covered; the note is on the screen over
a page opened after it, and not while the radio sends. The shots stay in
OUTDIR (default a temporary folder).
"""
import pathlib
import re
import subprocess
import sys
import tempfile
import zlib

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src" / "build" / "sim" / "shackbox-sim"
SCRIPT = REPO / "sim" / "scripts" / "call_alert.txt"

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def pixel(png, x, y):
    """the (r, g, b) at @x, @y of an 8-bit RGB or RGBA PNG (png.c's)"""
    data, i, idat = png.read_bytes(), 8, b""
    while i < len(data):
        n, kind = int.from_bytes(data[i:i + 4], "big"), data[i + 4:i + 8]
        if kind == b"IHDR":
            w, depth, colour = int.from_bytes(data[i + 8:i + 12], "big"), data[i + 16], data[i + 17]
        elif kind == b"IDAT":
            idat += data[i + 8:i + 8 + n]
        i += 12 + n
    assert depth == 8 and colour in (2, 6), "an 8-bit RGB PNG"
    bpp = 3 if colour == 2 else 4
    raw, stride, prev = zlib.decompress(idat), w * bpp, bytearray(w * bpp)
    for row in range(y + 1):
        at = row * (stride + 1)
        kind, line = raw[at], bytearray(raw[at + 1:at + 1 + stride])
        for k in range(stride):
            a = line[k - bpp] if k >= bpp else 0
            b, c = prev[k], prev[k - bpp] if k >= bpp else 0
            p = a + b - c
            paeth = min((abs(p - a), 0, a), (abs(p - b), 1, b), (abs(p - c), 2, c))[2]
            line[k] = (line[k] + (0, a, b, (a + b) // 2, paeth)[kind]) & 255
        prev = line
    return tuple(prev[x * bpp:x * bpp + 3])


def note_on(png):
    """the note's amber upper edge is there"""
    r, g, b = pixel(png, 240, 27)
    return r > 200 and 130 < g < 220 and b < 120


def main():
    if not SIM.exists():
        print(f"test_sim_call_alert: no {SIM}: make -C src sim first")
        return 1
    out = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path(tempfile.mkdtemp(prefix="sim_call_"))
    out.mkdir(parents=True, exist_ok=True)
    r = subprocess.run([str(SIM), "-v", "-o", str(out), str(SCRIPT)], cwd=REPO, stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, text=True, errors="replace", timeout=120)
    ok(r.returncode == 0, f"the script runs (exit {r.returncode})")
    # the console's answers are on stderr, one block for each "call"; the script
    # says which step each one is in
    said, step, steps = {}, "", []
    for line in SCRIPT.read_text().splitlines():
        if line.startswith("echo == "):
            step = line[8:]
        elif line == "call":
            steps.append(step)
    blocks = re.split(r"^(?=call alert )", r.stderr, flags=re.M)[1:]
    ok(len(blocks) == len(steps), f"{len(steps)} answers: {len(blocks)}")
    for step, block in zip(steps, blocks):
        said.setdefault(step, []).extend(block.splitlines())

    def told(name, nth=0):
        """(callers, not seen, the setting) of the step's nth "call" """
        m = [re.match(r"call alert (.+); to us: (\d+) callers, (\d+) not seen", x) for x in said.get(name, [])]
        m = [x for x in m if x]
        return (int(m[nth][2]), int(m[nth][3]), m[nth][1]) if len(m) > nth else None

    def has(name, text):
        return any(text in x for x in said.get(name, []))

    ok(told("a talk group") == (0, 0, "on"), "a talk group call is not a call to us")
    ok(told("dmr") == (1, 1, "on"), "a DMR private call to our ID is")
    ok(has("dmr", "DMR from 1234567,"), "... from its caller")
    ok(told("the same caller again") == (1, 1, "on"), "the same caller: still one")
    ok(has("the same caller again", ", x2"), "... counted twice")
    ok(told("the others") == (6, 6, "on"), "D-STAR, P25, NXDN, M17 and YSF calls to us")
    for who in ("D-STAR from Q0ABC", "NXDN from 1002", "M17 from Q0LONG/P", "YSF from Q0XYZ"):
        ok(has("the others", who), who)
    ok(any("P25 from 7654321" in x and "encrypted" in x for x in said.get("the others", [])),
       "P25 from 7654321, said to be encrypted")
    ok(told("a room, not a call") == (6, 6, "on"), "an M17 reflector's room is not our call")
    ok(told("the list, a caller's station page", 0) == (6, 5, "on"), "one looked at: its station page")
    ok(told("the list, a caller's station page", 1) == (6, 0, "on"), "the list closed: all looked at")
    ok(has("while sending", "DMR from 7777,"), "a call while sending is kept")
    ok(told("no beep, then off", 0) is not None and told("no beep, then off", 0)[2] == "no beep", "the list's key: NO BEEP")
    ok(told("no beep, then off", 1) is not None and told("no beep, then off", 1)[2] == "off", "... then OFF")
    ok(not has("no beep, then off", "from 8888"), "OFF: no call is taken")
    faults = re.findall(r"^fit: (\d+) faults", r.stdout, re.M)
    ok(len(faults) == 3 and all(f == "0" for f in faults), f"nothing cut off or covered: {faults}")
    for png, on in (("call_note", 1), ("call_note_page", 1), ("call_mark", 0), ("call_sending", 0), ("call_after", 1)):
        f = out / (png + ".png")
        ok(f.exists() and bool(note_on(f)) == bool(on), f"{png}.png: the note is {'' if on else 'not '}there")
    ok(pixel(out / "call_menu.png", 10, 35)[2] > 150,
       "MENU pressed on the list, then EXIT once: the main screen (its blue mode key)")
    print(f"test_sim_call_alert: {checks} checks, {failed} failed")
    return failed != 0


sys.exit(main())
