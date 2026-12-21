#!/usr/bin/env python3
"""Every page the radio's `ui open` knows, opened in the screen simulator
(docs/SIMULATOR.md, "Every page"), each shot as a PNG.

    python3 tools/test_sim_all_pages.py [--san] [--out DIR] [--settle MS]

The page list is the radio's own: the simulator's `nav` line prints, from
app/menu_nav.c (menu_nav_open_name, the table `ui open` takes), each name,
the page it opens and where EXIT goes from it, then every page there is.
Nothing here keeps a list of its own, so a page added to the radio is
opened here at once, and a page `ui open` cannot name fails.

For each name, in a simulator of its own (a cold start):
  - `ui open NAME`, the radio's time run --settle ms (default 5000), `ui
    page` must name the page, a shot (NAME_1.png) must not be blank;
  - `ui open NAME` again, the same checks (NAME_2.png);
  - EXIT: `ui page` must be where menu_nav_back says; then EXIT until the
    radio's screen ("none"), within 8;
  - the simulator must end with status 0 (no crash, no script line refused).
Then all names in one simulator, one after the other (a warm run), the
same page checks and EXIT, to catch a page that breaks the next one.
Then each page with views of its own (VIEWS below: the tabs of a page,
such as MORSE's GEN, ECHO, KOCH, GAME, BOOK and SET), in a simulator of
its own: each view reached by its touches, `ui page` still the page, a
shot (NAME-VIEW.png) not blank; then EXIT must reach the radio's screen.

Blank: below the title bar (y 45..271), fewer than BLANK_MIN_PX pixels
differ from that area's commonest colour, or it has fewer than
BLANK_MIN_COLOURS colours. Every page has its frame, title and return key
there, a list, a text or its keys; a page that drew nothing but its frame
falls under it (the rule is checked on made-up images below).

--san uses the simulator built with AddressSanitizer and UBSan (make -C
src sim SAN=1: src/build/sim-san/); each report on stderr (a memory error,
undefined behaviour) is a failed check, named with the page it came on.
Needs the simulator built first; without it, it says so and counts that as
a failed check (a test that did not run is not a pass). The shots, a
contact sheet (sheet.png, half size) and each run's stderr are left in DIR
(default a temporary folder). Prints "test_sim_all_pages: N checks, M
failed" as the host tests do; exit status 1 on a failure.
"""
import argparse
import os
import pathlib
import re
import struct
import subprocess
import sys
import tempfile
import zlib
from collections import Counter

REPO = pathlib.Path(__file__).resolve().parent.parent
W, H = 480, 272
CONTENT_TOP = 45                # under the status bar (23) and the title bar (22): menu_ui.c TOP, BAR_H
BLANK_MIN_PX = 1500             # about 1.4 % of the 480 x 227 under the title bar
BLANK_MIN_COLOURS = 8
EXIT_MAX = 8

# Pages with views of their own, reached by touches once the page is open:
# the page's `ui open` name -> [(view, script lines)]. MORSE (app/morse_ui.c):
# tabs at y 61, x 33 + 67 a tab; keys at x 442: START/PLAY y 70, FILE/BOOK
# y 149. Its BOOK view picks the card's third file (sim/card's SAMPLE.TXT)
# and plays it; GAME runs a while so letters fall.
VIEWS = {
    "MORSE": [
        ("GEN", "ui touch 33 61\nwait 300\nui touch 442 70\nwait 2000\n"),
        ("ECHO", "ui touch 100 61\nwait 300\nui touch 442 70\nwait 2000\n"),
        ("KOCH", "ui touch 167 61\nwait 300\n"),
        ("GAME", "ui touch 234 61\nwait 300\nui touch 442 70\nwait 3000\n"),
        ("BOOK", "ui touch 301 61\nwait 300\n" + "ui touch 442 149\nwait 1500\n" * 3 +
         "ui touch 442 70\nwait 4000\n"),
        ("SET", "ui touch 368 61\nwait 300\n"),
    ],
}

checks = failed = 0
results = {}                    # name -> list of faults ("" for none)


def ok(cond, what, name=None):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)
        if name is not None:
            results.setdefault(name, []).append(what)
    return cond


def slug(name):
    return re.sub(r"[^A-Za-z0-9-]", "_", name)


# ------------------------------------------------------------ PNG, no library

def png_read(path):
    """(w, h, rows of RGB bytes) from the simulator's PNG (8-bit RGB, any
    deflate; filters 0..4 undone)"""
    b = pathlib.Path(path).read_bytes()
    if b[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    i, idat, w = 8, b"", 0
    while i < len(b):
        n, = struct.unpack(">I", b[i:i + 4])
        t, d = b[i + 4:i + 8], b[i + 8:i + 8 + n]
        i += 12 + n
        if t == b"IHDR":
            w, h, depth, ctype = struct.unpack(">IIBB", d[:10])
            if depth != 8 or ctype != 2:
                raise ValueError("not 8-bit RGB")
        elif t == b"IDAT":
            idat += d
    raw, stride, rows, prev = zlib.decompress(idat), w * 3, [], bytearray(w * 3)
    for y in range(h):
        f, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for x in range(stride):
            a = line[x - 3] if x >= 3 else 0
            c = prev[x - 3] if x >= 3 else 0
            up = prev[x]
            if f == 1:
                line[x] = (line[x] + a) & 255
            elif f == 2:
                line[x] = (line[x] + up) & 255
            elif f == 3:
                line[x] = (line[x] + (a + up) // 2) & 255
            elif f == 4:
                p = a + up - c
                pa, pb, pc = abs(p - a), abs(p - up), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else up if pb <= pc else c)) & 255
            elif f != 0:
                raise ValueError("PNG filter %d" % f)
        rows.append(bytes(line))
        prev = line
    return w, h, rows


def png_write(path, w, h, rows):
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    raw = b"".join(b"\0" + r for r in rows)
    pathlib.Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                                   chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def content(rows, w):
    """(pixels not the commonest colour, colours) below the title bar"""
    c = Counter()
    for r in rows[CONTENT_TOP:]:
        c.update(r[x:x + 3] for x in range(0, w * 3, 3))
    total = sum(c.values())
    return total - c.most_common(1)[0][1], len(c)


def blank(rows, w):
    px, colours = content(rows, w)
    return px < BLANK_MIN_PX or colours < BLANK_MIN_COLOURS


def self_test():
    """the blank rule on made-up screens"""
    bg, fg = b"\x10\x10\x10", b"\xe0\xe0\xe0"
    empty = [bg * W for _ in range(H)]
    ok(blank(empty, W), "blank rule: an empty screen is blank")
    frame = [(fg * W if y < CONTENT_TOP else bg * W) for y in range(H)]
    ok(blank(frame, W), "blank rule: a status and title bar alone is blank")
    key = [r for r in frame]
    for y in range(225, 260):           # a return key, 70 x 35, in one colour
        key[y] = bg * 400 + fg * 70 + bg * 10
    ok(blank(key, W), "blank rule: a frame with only its return key is blank")
    busy = [bytes((x * 7 + y * 3 + k) & 255 for x in range(W) for k in range(3)) for y in range(H)]
    ok(not blank(busy, W), "blank rule: a screen full of drawing is not blank")
    d = tempfile.mkdtemp(prefix="sim_pages_png_")
    png_write(os.path.join(d, "t.png"), W, H, busy)
    ok(png_read(os.path.join(d, "t.png"))[2] == busy, "the PNG reader reads back what was written")


def sheet(out, names, extra=()):
    """the shots at half size, 8 a row, into out/sheet.png (then the views')"""
    cols, tw, th = 8, W // 2, H // 2
    shots = [os.path.join(out, slug(n) + "_1.png") for n in names] + [os.path.join(out, e + ".png") for e in extra]
    shots = [s for s in shots if os.path.exists(s)]
    if not shots:
        return
    nrows = (len(shots) + cols - 1) // cols
    canvas = [bytearray(cols * tw * 3) for _ in range(nrows * th)]
    for i, s in enumerate(shots):
        _, _, rows = png_read(s)
        ox, oy = (i % cols) * tw, (i // cols) * th
        for y in range(th):
            src = rows[y * 2]
            dst = canvas[oy + y]
            for x in range(tw):
                dst[(ox + x) * 3:(ox + x) * 3 + 3] = src[x * 6:x * 6 + 3]
    png_write(os.path.join(out, "sheet.png"), cols * tw, nrows * th, [bytes(r) for r in canvas])


# ------------------------------------------------------------ the simulator

# UBSan's line names the source line itself; ASan's report ends with a
# SUMMARY line that does (its first line has only addresses)
SAN_RE = re.compile(r"runtime error:|^SUMMARY: (Address|Leak)Sanitizer")


def run(sim, out, script_text, tag):
    script = os.path.join(out, tag + ".txt")
    pathlib.Path(script).write_text(script_text)
    env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=0", UBSAN_OPTIONS="print_stacktrace=1")
    try:
        r = subprocess.run([sim, "-v", "-o", out, script], capture_output=True, text=True, timeout=300,
                           env=env, errors="replace")
    except subprocess.TimeoutExpired:
        return None, "", ["timed out (300 s): a task that never waits?"]
    pathlib.Path(os.path.join(out, tag + ".err")).write_text(r.stderr)
    san = [line for line in r.stderr.splitlines() if SAN_RE.search(line)]
    return r.returncode, r.stderr, san


def answers(stderr):
    """the console's `ui page` answers, in order: "MENU 1", "none", "SET, popup" ..."""
    return [m.group(1) for m in re.finditer(r"^page (.+)$", stderr, re.M)]


def nav(sim, out):
    rc, err, _ = run(sim, out, "nav\n", "nav")
    names = [tuple(m.group(1).split("|")) for m in re.finditer(r"^nav name (.+)$", err, re.M)]
    pages = re.findall(r"^nav page (.+)$", err, re.M)
    ok(rc == 0 and names and pages, "the simulator's nav line answered (status %s)" % rc)
    return names, pages


def one_page(sim, out, name, page, back, settle, san):
    s = slug(name)
    text = ("ui open %s\nwait %d\nui page\nshot %s_1.png\n"
            "ui open %s\nwait %d\nui page\nshot %s_2.png\n" % (name, settle, s, name, settle, s))
    text += "ui key EXIT\nwait 500\nui page\n" * EXIT_MAX
    rc, err, rep = run(sim, out, text, "page_" + s)
    if rc is None:
        ok(False, "%s: %s" % (name, rep[0]), name)
        return
    ok(rc == 0, "%s: the simulator ended with status %d (a crash or a refused line; %s.err)" % (name, rc, "page_" + s), name)
    if san:
        for line in rep:
            ok(False, "%s: sanitizer: %s" % (name, line.strip()), name)
    a = answers(err)
    for k in (0, 1):
        got = a[k] if len(a) > k else "(no answer)"
        ok(got == page, "%s: open %d: `ui page` says %r, not %r" % (name, k + 1, got, page), name)
        shot = os.path.join(out, "%s_%d.png" % (s, k + 1))
        if ok(os.path.exists(shot), "%s: shot %d written" % (name, k + 1), name):
            _, _, rows = png_read(shot)
            px, colours = content(rows, W)
            ok(not blank(rows, W), "%s: shot %d blank (%d pixels, %d colours under the title bar)"
               % (name, k + 1, px, colours), name)
    after = a[2:]
    got = after[0] if after else "(no answer)"
    ok(got == back, "%s: EXIT goes to %r, menu_nav_back says %r" % (name, got, back), name)
    ok("none" in after, "%s: EXIT %d times does not reach the radio's screen (%s)" % (name, EXIT_MAX, ", ".join(after)), name)


def views(sim, out, name, settle, san):
    """each of VIEWS[name], in one simulator, shot; then EXIT to the radio's screen"""
    s = slug(name)
    text = "ui open %s\nwait %d\n" % (name, settle)
    for v, lines in VIEWS[name]:
        text += lines + "ui page\nshot %s-%s.png\n" % (s, v)
    text += "ui key EXIT\nwait 500\nui page\n" * EXIT_MAX
    rc, err, rep = run(sim, out, text, "views_" + s)
    if rc is None:
        ok(False, "%s views: %s" % (name, rep[0]), name)
        return []
    ok(rc == 0, "%s views: the simulator ended with status %d (views_%s.err)" % (name, rc, s), name)
    if san:
        for line in rep:
            ok(False, "%s views: sanitizer: %s" % (name, line.strip()), name)
    a = answers(err)
    page = a[0] if a else "(no answer)"
    shots = []
    for i, (v, _) in enumerate(VIEWS[name]):
        got = a[i] if len(a) > i else "(no answer)"
        ok(got == page and got != "none", "%s view %s: `ui page` says %r (the page left?)" % (name, v, got), name)
        shot = os.path.join(out, "%s-%s.png" % (s, v))
        if ok(os.path.exists(shot), "%s view %s: shot written" % (name, v), name):
            _, _, rows = png_read(shot)
            px, colours = content(rows, W)
            ok(not blank(rows, W), "%s view %s: shot blank (%d pixels, %d colours under the title bar)"
               % (name, v, px, colours), name)
            shots.append("%s-%s" % (s, v))
    after = a[len(VIEWS[name]):]
    ok("none" in after, "%s views: EXIT %d times does not reach the radio's screen (%s)"
       % (name, EXIT_MAX, ", ".join(after)), name)
    return shots


def warm(sim, out, names, settle, san):
    text = ""
    for name, _, _ in names:
        text += "ui open %s\nwait %d\nui page\nui key EXIT\nwait 500\nui page\nui main\nwait 300\n" % (name, settle)
    rc, err, rep = run(sim, out, text, "warm")
    if rc is None:
        ok(False, "warm run: " + rep[0])
        return
    ok(rc == 0, "warm run (every page in one simulator): status %d (warm.err)" % rc)
    a = answers(err)
    for i, (name, page, back) in enumerate(names):
        got = a[2 * i] if len(a) > 2 * i else "(no answer)"
        ok(got == page, "warm run: %s: `ui page` says %r, not %r" % (name, got, page), name)
        got = a[2 * i + 1] if len(a) > 2 * i + 1 else "(no answer)"
        ok(got == back, "warm run: %s: EXIT goes to %r, not %r" % (name, got, back), name)
    if san:
        for line in rep:
            ok(False, "warm run: sanitizer: %s" % line.strip())


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--san", action="store_true", help="the AddressSanitizer/UBSan build (make -C src sim SAN=1)")
    ap.add_argument("--out", help="where the shots go (default a temporary folder)")
    ap.add_argument("--settle", type=int, default=5000, help="the radio's ms after each open (default 5000)")
    ap.add_argument("--only", help="only names containing this (case ignored), for a quick look")
    args = ap.parse_args()
    name = "test_sim_all_pages" + (" --san" if args.san else "")
    self_test()
    sim = str(REPO / "src" / "build" / ("sim-san" if args.san else "sim") / "shackbox-sim")
    if not os.path.exists(sim):
        ok(False, "the simulator is not built (%s): make -C src sim%s" % (sim, " SAN=1" if args.san else ""))
        print("%s: %d checks, %d failed" % (name, checks, failed))
        return 1
    out = args.out or tempfile.mkdtemp(prefix="sim_pages_")
    os.makedirs(out, exist_ok=True)
    names, pages = nav(sim, out)
    covered = {p for _, p, _ in names}
    for p in pages:
        ok(p in covered, "page %r has no name `ui open` takes" % p)
    ok(all(p != "none" for _, p, _ in names), "every name opens a page")
    todo = [n for n in names if not args.only or args.only.lower() in n[0].lower()]
    for n, p, b in todo:
        results.setdefault(n, [])
        one_page(sim, out, n, p, b, args.settle, args.san)
    if not args.only:
        warm(sim, out, names, args.settle, args.san)
    extra = []
    for n, _, _ in todo:
        if n in VIEWS:
            extra += views(sim, out, n, args.settle, args.san)
    for n in VIEWS:
        ok(n in [m for m, _, _ in names], "VIEWS names %r, which `ui open` does not know" % n)
    sheet(out, [n for n, _, _ in todo], extra)
    print("")
    for n, p, _ in todo:
        f = results.get(n, [])
        print("%-22s %-22s %s" % (n, p, "ok" if not f else "FAILED (%d)" % len(f)))
    print("shots and logs in %s" % out)
    print("%s: %d checks, %d failed" % (name, checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
