#!/usr/bin/env python3
"""Extra screen checks for pages and views added since 2026-12-20, over the
radio console's `ui` commands (docs/NIGHTLY.md).

    python3 tools/ui_checks_new.py                 # the simulator
    python3 tools/ui_checks_new.py --port PORT      # a radio over USB
    python3 tools/ui_checks_new.py --host IP        # a radio over Wi-Fi

The nightly UI self-test walks every page the radio's `ui open` knows
(tools/test_sim_all_pages.py does the same in the simulator). These are
EXTRA checks for the pages and sub-views that were added or changed since
2026-12-20 and that the all-pages walk does not reach on its own: the
SCANNER view inside SCAN, the SETUP view inside HOTSPOT, the MULTI dial
popup, and the pages that carry the "not yet" rows and the call-sign and
console notes (VOICE MODES, CONNECTORS, DISPLAY, WLAN SET, MY STATION,
DV MY STATION).

Each check opens the page or view, confirms with `ui page` that the right
screen is up, takes a screenshot and confirms it drew something (not a
blank frame), then presses EXIT until the radio's own screen is back, so
the next check starts clean. A sub-view check also confirms the view's
screenshot differs from the page it came from, so a touch that drew
nothing or missed its key is caught.

RECEIVE ONLY. The checks use `ui open`, `ui touch`, `ui key` (EXIT and the
MULTI-dial push only), `ui page` and `ui main`, plus `wait` and `shot`.
No check turns Transmit on, keys the radio, or changes a setting: the only
touches are on navigation keys (the SCANNER key, the HOTSPOT SETUP key),
never on a toggle, a field, a START/AUTO key or a dial. The tool refuses
to emit any of `tx`, `go`, `md`, `fpga`, `put`, `restart`, `ptt` or a
`ui key` that is not EXIT or the MULTI push (FORBIDDEN below); the
forbidden-command guard is checked by tools/test_ui_checks_new.py.

No `ui text` command exists, so these checks read the SCREEN (the page
name from `ui page` and whether the page drew), not the characters on it:
they catch a page that does not open, draws nothing, crashes or does not
return, not a wrong word. The content a page is meant to show (the "not
yet" rows, "Console off", the call sign) is verified by eye on the
screenshots, as docs/NIGHTLY.md describes.

Prints "ui_checks_new: N checks, M failed" as the host tests do (exit
status 1 on a failure).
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
CONTENT_TOP = 45                # under the status bar and title bar (menu_ui.c TOP + BAR_H)
BLANK_MIN_PX = 1500             # as tools/test_sim_all_pages.py
BLANK_MIN_COLOURS = 8
EXIT_MAX = 8

# Commands no check may ever send (receive only; the task's list plus the
# keys that could key the radio). A line is allowed only if its first word
# is one of ALLOWED_HEADS and, when it is `ui`, its second word is in
# ALLOWED_UI; a `ui key` may name only ALLOWED_KEYS.
FORBIDDEN = ("tx", "go", "md", "fpga", "put", "restart", "ptt",
             "gen_tx", "dvtx", "usb_tx", "swr", "refcal")
ALLOWED_HEADS = ("ui", "wait", "shot", "#")
ALLOWED_UI = ("open", "touch", "key", "page", "main")
ALLOWED_KEYS = ("EXIT", "MULTI_push")


def forbidden_lines(text):
    """the lines of @text that a receive-only check may not send: anything
    whose first word is not an allowed head, a `ui` sub-command that is not
    allowed, or a `ui key` that is not EXIT or the MULTI push. Also any line
    naming a forbidden command as its first word."""
    bad = []
    for raw in text.splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        w = line.split()
        head = w[0]
        if head in FORBIDDEN:
            bad.append(raw)
            continue
        if head not in ALLOWED_HEADS:
            bad.append(raw)
            continue
        if head == "ui":
            if len(w) < 2 or w[1] not in ALLOWED_UI:
                bad.append(raw)
            elif w[1] == "key" and (len(w) != 3 or w[2] not in ALLOWED_KEYS):
                bad.append(raw)
    return bad


# ---------------------------------------------------------------- the checks
#
# Each check: a name, how to open it, the page `ui page` must then name, and
# (for a sub-view reached by a touch) the touch and the page that must stay.
# `popup` means `ui page` ends with ", popup". The touch coordinates are read
# off the pages' own screenshots (the pages keep stock's 1:1 layout):
#   - SCAN's SCANNER key is the wide key along the bottom (left of return);
#   - HOTSPOT's SETUP key is the fifth key down the right column.
# Neither key changes a setting: they only switch the view (scan_ui.c
# on_scanner, hotspot_ui.c on_setup).
CHECKS = [
    # Pages that carry the rows added since 2026-12-20. Opened by name; the
    # screenshot shows the rows (the "not yet" notes, the call sign, the
    # console line) for the eye.
    dict(name="VOICE MODES", open=["ui open VOICE MODES"], page="VOICE MODES"),
    dict(name="CONNECTORS", open=["ui open CONNECTORS"], page="CONNECTORS"),
    dict(name="DISPLAY", open=["ui open DISPLAY"], page="DISPLAY"),
    dict(name="WLAN SET", open=["ui open WLAN SET"], page="WLAN SET"),
    dict(name="MY STATION", open=["ui open MY STATION"], page="MY STATION"),
    dict(name="DV MY STATION", open=["ui open DV MY STATION"], page="DV MY STATION"),
    # Sub-views reached by a navigation touch, not by name.
    dict(name="SCAN SCANNER", open=["ui open SCAN"], page="SCAN",
         view=dict(touch=(190, 247), stay="SCAN")),
    dict(name="HOTSPOT SETUP", open=["ui open HOTSPOT"], page="HOTSPOT",
         view=dict(touch=(426, 212), stay="HOTSPOT")),
    # The MULTI dial popup over the radio's own screen (RF POWER, MIC GAIN,
    # MONITOR). Opened by the MULTI push, closed by EXIT. The popup is read,
    # never turned: no dial line is sent.
    dict(name="MULTI popup", open=["ui key MULTI_push"], page="none", popup=True),
]


# ------------------------------------------------------------ PNG, no library

def png_read(path):
    """(rows of RGB bytes) from the simulator's 8-bit RGB PNG (any deflate;
    filters 0..4 undone). The radio's --shot writes the same."""
    b = pathlib.Path(path).read_bytes()
    if b[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    i, idat, w, h = 8, b"", 0, 0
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
        f = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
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
    return w, rows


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


def same_content(rows1, rows2):
    """the two screens draw the same below the title bar"""
    return rows1[CONTENT_TOP:] == rows2[CONTENT_TOP:]


# ------------------------------------------------------------ the drivers
#
# A driver runs one check's lines and gives back the `ui page` answers in
# order and the screenshots it wrote. The simulator runs a whole script at
# once; a radio takes the lines one `--cmd` at a time through
# tools/ic705_update.py (the tested USB/Wi-Fi path).

def answers(text):
    """the `ui page` answers, in order (menu_ui.c cmd_ui: "page NAME" or
    "page NAME, popup")"""
    return [m.group(1) for m in re.finditer(r"^page (.+)$", text, re.M)]


class SimDriver:
    shots = True                        # the script's `shot` lines write PNGs

    def __init__(self, sim, out, settle, boot):
        self.sim, self.out, self.settle, self.boot = sim, out, settle, boot

    def run(self, slug, lines):
        """lines -> (ok, page-answers, shot paths by tag). The script is
        checked for a forbidden command before it is run."""
        bad = forbidden_lines("\n".join(lines))
        if bad:
            return False, [], {}, "forbidden command(s): " + "; ".join(bad)
        script = os.path.join(self.out, slug + ".txt")
        pathlib.Path(script).write_text("\n".join(lines) + "\n")
        try:
            r = subprocess.run([self.sim, "-v", "-o", self.out, script],
                               capture_output=True, text=True, timeout=120, errors="replace")
        except subprocess.TimeoutExpired:
            return False, [], {}, "the simulator timed out (120 s)"
        pathlib.Path(os.path.join(self.out, slug + ".err")).write_text(r.stderr)
        if r.returncode != 0:
            return False, answers(r.stderr), {}, "the simulator ended with status %d (%s.err)" % (r.returncode, slug)
        return True, answers(r.stderr), {}, ""

    def shot_path(self, tag):
        return os.path.join(self.out, tag + ".png")


class ConsoleDriver:
    """a radio over USB or Wi-Fi, through tools/ic705_update.py. Each line
    is a `--cmd`, so the answers come back in order. ic705_update.py takes
    only one `--shot`, at the end, so the radio run does the page-answer and
    EXIT-returns checks (not the screenshot ones); shoot a page to look at
    with `ic705_update.py --cmd "ui open NAME" --shot NAME.png` by hand.
    Not run in CI (no radio); the lines are the same the simulator took, so
    a green simulator run is what gates a change."""
    shots = False

    def __init__(self, out, port, host, password, settle, boot):
        self.out, self.port, self.host, self.password = out, port, host, password
        self.settle, self.boot = settle, boot

    def run(self, slug, lines):
        bad = forbidden_lines("\n".join(lines))
        if bad:
            return False, [], {}, "forbidden command(s): " + "; ".join(bad)
        argv = [sys.executable, str(REPO / "tools" / "ic705_update.py")]
        if self.port:
            argv += ["--port", self.port]
        if self.host:
            argv += ["--host", self.host]
        if self.password:
            argv += ["--password", self.password]
        for line in lines:
            w = line.split()
            if not w or w[0] == "#":
                continue
            if w[0] in ("wait", "shot"):    # ic705_update has no wait and one shot (end only): skip both
                continue
            argv += ["--cmd", line]
        try:
            r = subprocess.run(argv, capture_output=True, text=True, timeout=300, errors="replace")
        except subprocess.TimeoutExpired:
            return False, [], {}, "the radio did not answer (300 s)"
        pathlib.Path(os.path.join(self.out, slug + ".out")).write_text(r.stdout + r.stderr)
        if r.returncode != 0:
            return False, answers(r.stdout), {}, "ic705_update.py ended with status %d (%s.out)" % (r.returncode, slug)
        return True, answers(r.stdout), {}, ""

    def shot_path(self, tag):
        return os.path.join(self.out, tag + ".png")


# ------------------------------------------------------------ one check

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)
    return cond


def slug(name):
    return re.sub(r"[^A-Za-z0-9]+", "_", name).strip("_")


def lines_for(c, settle, boot):
    """the console lines for check @c: open, read the page, shoot it; a
    sub-view's touch, page and shot; then EXIT until the radio's screen."""
    s = slug(c["name"])
    out = []
    # the main screen before a popup opened over it; a page opened by name
    # settles on its own
    if c.get("popup"):
        out.append("wait %d" % boot)
    out += c["open"]
    out.append("wait %d" % settle)
    out.append("ui page")                       # answer: the base page
    out.append("shot %s_base.png" % s)
    if "view" in c:
        x, y = c["view"]["touch"]
        out.append("ui touch %d %d" % (x, y))
        out.append("wait %d" % settle)
        out.append("ui page")                   # answer: the view's page (unchanged name)
        out.append("shot %s_view.png" % s)
    for _ in range(EXIT_MAX):
        out += ["ui key EXIT", "wait 500", "ui page"]
    return out


def do_check(c, driver, settle, boot):
    s = slug(c["name"])
    name = c["name"]
    good, page_answers, _, err = driver.run(s, lines_for(c, settle, boot))
    if not ok(good, "%s: %s" % (name, err or "ran")):
        return
    want_page = c["page"] + (", popup" if c.get("popup") else "")
    base = page_answers[0] if page_answers else "(no answer)"
    ok(base == want_page, "%s: open: `ui page` says %r, not %r" % (name, base, want_page))

    base_rows = None
    if driver.shots:
        base_shot = driver.shot_path(s + "_base")
        if ok(os.path.exists(base_shot), "%s: base screenshot written" % name):
            _, base_rows = png_read(base_shot)
            px, col = content(base_rows, W)
            ok(not blank(base_rows, W), "%s: the page drew nothing (%d pixels, %d colours under the title bar)"
               % (name, px, col))

    rest = page_answers[1:]
    if "view" in c:
        got = rest[0] if rest else "(no answer)"
        ok(got == c["view"]["stay"], "%s: after the touch `ui page` says %r, not %r"
           % (name, got, c["view"]["stay"]))
        if driver.shots:
            view_shot = driver.shot_path(s + "_view")
            if ok(os.path.exists(view_shot), "%s: the view's screenshot written" % name):
                _, view_rows = png_read(view_shot)
                px, col = content(view_rows, W)
                ok(not blank(view_rows, W), "%s: the view drew nothing (%d pixels, %d colours)" % (name, px, col))
                if base_rows is not None:
                    ok(not same_content(base_rows, view_rows),
                       "%s: the view's screen is the same as the page's (the touch missed its key?)" % name)
        rest = rest[1:]

    ok("none" in rest, "%s: EXIT %d times did not reach the radio's screen (%s)"
       % (name, EXIT_MAX, ", ".join(rest) if rest else "no answer"))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--port", help="a radio's serial port or pyserial URL (tools/ic705_update.py)")
    ap.add_argument("--host", help="a radio's IP address (its command line over Wi-Fi)")
    ap.add_argument("--password", default=os.environ.get("IC705_CONSOLE_PASSWORD"),
                    help="the console password, for --host")
    ap.add_argument("--sim", help="the simulator binary (default src/build/sim/shackbox-sim)")
    ap.add_argument("--out", help="where the screenshots and logs go (default a temporary folder)")
    ap.add_argument("--settle", type=int, default=2500, help="ms after each open or touch (default 2500)")
    ap.add_argument("--boot", type=int, default=4000,
                    help="ms to let a cold start reach the main screen (default 4000)")
    ap.add_argument("--only", help="only checks whose name contains this (case ignored)")
    args = ap.parse_args()

    out = args.out or tempfile.mkdtemp(prefix="ui_checks_new_")
    os.makedirs(out, exist_ok=True)

    radio = bool(args.port or args.host)
    if radio:
        driver = ConsoleDriver(out, args.port, args.host, args.password, args.settle, args.boot)
        where = "radio"
    else:
        sim = args.sim or str(REPO / "src" / "build" / "sim" / "shackbox-sim")
        if not os.path.exists(sim):
            print("ui_checks_new: the simulator is not built (%s)." % sim)
            print("  Build it with: make -C src sim   (see docs/NIGHTLY.md)")
            print("ui_checks_new: 0 checks, 0 failed (nothing ran)")
            return 0
        driver = SimDriver(sim, out, args.settle, args.boot)
        where = "simulator"

    todo = [c for c in CHECKS if not args.only or args.only.lower() in c["name"].lower()]
    for c in todo:
        do_check(c, driver, args.settle, args.boot)

    print("")
    print("screenshots and logs in %s" % out)
    print("ui_checks_new (%s): %d checks, %d failed" % (where, checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
