#!/usr/bin/env python3
"""While transmitting the main screen shows the transmit frequency, in red
(issue #262), in the simulator (sim/scripts/tx_freq.txt): the large digits
and the one line over the enlarged scope, and both white again after.

    make -C src sim && python3 tools/test_sim_tx_freq.py [OUT_DIR]
"""
import pathlib
import subprocess
import sys
import tempfile
import zlib

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src/build/sim/shackbox-sim"
SCRIPT = REPO / "sim/scripts/tx_freq.txt"
LARGE, LINE = (60, 58, 384, 104), (170, 56, 384, 88)    # the digits: x0, y0, x1, y1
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


def look(png, box):
    """in @box: how many pixels are red, how many white, and where the
    figures are (the shape, whatever its colour)"""
    r, bpp = rows(png)
    red = white = 0
    shape = set()
    for y in range(box[1], box[3]):
        for x in range(box[0], box[2]):
            c = r[y][x * bpp:x * bpp + 3]
            red += c[0] > 200 and c[1] < 120 and c[2] < 120
            white += min(c) > 200
            if c[0] > 200:
                shape.add((x, y))
    return red, white, shape


def main():
    if not SIM.exists():
        print(f"test_sim_tx_freq: no {SIM}: make -C src sim first")
        return 1
    out = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path(tempfile.mkdtemp(prefix="sim_txf_"))
    out.mkdir(parents=True, exist_ok=True)
    r = subprocess.run([str(SIM), "-o", str(out), str(SCRIPT)], cwd=REPO, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, text=True, errors="replace", timeout=120)
    ok(r.returncode == 0, f"the script runs (exit {r.returncode}): {r.stdout[-300:]}")
    for name, pre, box in (("large digits", "", LARGE), ("one line", "line_", LINE)):
        rx, tx, back = (look(out / f"{pre}{n}.png", box) for n in ("rx", "tx", "back"))
        ok(rx[1] > 300 and rx[0] == 0, f"{name}: white in receive ({rx[:2]})")
        ok(tx[0] > 300 and tx[1] < 60, f"{name}: red while transmitting ({tx[:2]})")
        ok(len(tx[2] ^ rx[2]) > 60, f"{name}: another frequency while transmitting")
        ok(back[:2] == rx[:2] and back[2] == rx[2], f"{name}: as before afterwards ({back[:2]})")
    print(f"test_sim_tx_freq: {checks} checks, {failed} failed")
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
