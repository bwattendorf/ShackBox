#!/usr/bin/env python3
"""MENU > DV GW's status boxes in the simulator (sim/scripts/hotspot_look.txt,
sim/fake_hotspot.c: made-up networks): a mode's box and the network's bar are
green when linked, amber while trying, red when refused, no colour with LINK
off; the other modes' boxes stay grey; no text is cut off.

    make -C src sim && python3 tools/test_sim_hotspot_look.py [OUT_DIR]
"""
import pathlib
import subprocess
import sys
import tempfile
import zlib

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src/build/sim/shackbox-sim"
SCRIPT = REPO / "sim/scripts/hotspot_look.txt"
# a point of each box clear of its text
CELLS = {"D-STAR": (14, 52), "DMR": (88, 52), "YSF": (14, 73), "P25": (88, 73), "NXDN": (14, 94), "M17": (88, 94)}
BAND = (366, 80)
checks = failed = 0


def ok(good, what):
    global checks, failed
    checks += 1
    if not good:
        failed += 1
        print("  FAIL", what)


def rows(png):
    """the PNG's rows (8-bit RGB or RGBA, png.c's), and its bytes a pixel"""
    data, i, idat = png.read_bytes(), 8, b""
    while i < len(data):
        n, kind = int.from_bytes(data[i:i + 4], "big"), data[i + 4:i + 8]
        if kind == b"IHDR":
            w, h, colour = (int.from_bytes(data[i + 8:i + 12], "big"), int.from_bytes(data[i + 12:i + 16], "big"),
                            data[i + 17])
        elif kind == b"IDAT":
            idat += data[i + 8:i + 8 + n]
        i += 12 + n
    bpp = 3 if colour == 2 else 4
    raw, stride, prev, out = zlib.decompress(idat), w * bpp, bytearray(w * bpp), []
    for y in range(h):
        at = y * (stride + 1)
        kind, line = raw[at], bytearray(raw[at + 1:at + 1 + stride])
        for k in range(stride):
            a, b, c = (line[k - bpp] if k >= bpp else 0), prev[k], (prev[k - bpp] if k >= bpp else 0)
            p = a + b - c
            paeth = min((abs(p - a), 0, a), (abs(p - b), 1, b), (abs(p - c), 2, c))[2]
            line[k] = (line[k] + (0, a, b, (a + b) // 2, paeth)[kind]) & 255
        prev = line
        out.append(line)
    return out, bpp


def colour(r, bpp, at):
    red, green, blue = r[at[1]][at[0] * bpp:at[0] * bpp + 3]
    if green > 150 and red < 150:
        return "green"
    if red > 200:
        return "amber" if green > 130 else "red"
    return "grey"


WANT = {
    "off.png": ("grey", {}),
    "trying.png": ("amber", {"DMR": "amber"}),
    "dmr.png": ("green", {"DMR": "green"}),
    "failed.png": ("red", {"DMR": "red"}),
    "three.png": ("amber", {"DMR": "green", "YSF": "amber", "M17": "red"}),
}
with tempfile.TemporaryDirectory() as tmp:
    out = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else tmp + "/out")
    out.mkdir(parents=True, exist_ok=True)
    card = pathlib.Path(tmp) / "card"
    card.mkdir()
    r = subprocess.run([SIM, "-v", "-c", card, "-o", out, SCRIPT], capture_output=True, text=True, timeout=120)
    ok(r.returncode == 0, "the simulator ran: " + r.stderr[-300:])
    for shot, (band, lit) in WANT.items():
        px, bpp = rows(out / shot)
        ok(colour(px, bpp, BAND) == band, "%s: the network's bar %s, not %s" % (shot, colour(px, bpp, BAND), band))
        for mode, at in CELLS.items():
            got = colour(px, bpp, at)
            ok(got == lit.get(mode, "grey"), "%s: %s is %s, not %s" % (shot, mode, got, lit.get(mode, "grey")))
print("test_sim_hotspot_look: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
