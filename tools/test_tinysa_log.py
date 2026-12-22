#!/usr/bin/env python3
"""Tests for tools/tinysa_log.py: python3 tools/test_tinysa_log.py

Every byte the "tinySA" sends here is MADE UP for the test by FakeTinySA
below (echo + a synthetic spectrum + the prompt). No real device, no real
serial port and no pyserial are needed, and nothing talks to a radio."""

import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tinysa_log as t  # noqa: E402

fails = 0


def check(cond, msg):
    global fails
    if not cond:
        fails += 1
        print("FAIL:", msg)


def approx(a, b, tol=1e-6):
    return abs(a - b) <= tol


# --- a fake tinySA --------------------------------------------------------


class FakeTinySA:
    """Simulates the tinySA console over a byte transport.

    Signals is a list of (centre_hz, dBm); each is placed as a one-bin
    spike at the nearest sweep bin, everything else at the noise floor.
    All numbers are invented for the test."""

    def __init__(self, signals, floor=-95.0, version="tinySA4_v1.4-fake"):
        self.signals = signals
        self.floor = floor
        self.version = version
        self.start = self.stop = self.points = None
        self._in = bytearray()
        self._out = bytearray()
        self.sent = []  # commands received, for assertions

    # transport interface used by TinySALink
    def write(self, data):
        self._in.extend(data)
        while b"\n" in self._in:
            line, _, rest = bytes(self._in).partition(b"\n")
            self._in = bytearray(rest)
            self._handle(line.decode("ascii").strip())

    def read(self, n):
        chunk = bytes(self._out[:n])
        del self._out[:n]
        return chunk

    def _reply(self, cmd, body):
        # Echo the command, the body, then the prompt, as the device does.
        self._out.extend(("%s\r\n" % cmd).encode("ascii"))
        if body:
            self._out.extend(body.encode("ascii"))
            if not body.endswith("\n"):
                self._out.extend(b"\r\n")
        self._out.extend(b"ch> ")

    def _freqs(self):
        if self.points is None or self.points < 2:
            return []
        step = (self.stop - self.start) / (self.points - 1)
        return [int(round(self.start + i * step)) for i in range(self.points)]

    def _trace(self, freqs):
        if not freqs:
            return []
        step = (self.stop - self.start) / (self.points - 1)
        lv = [self.floor] * len(freqs)
        for centre, dbm in self.signals:
            if centre < freqs[0] or centre > freqs[-1]:
                continue
            idx = int(round((centre - self.start) / step))
            idx = max(0, min(len(freqs) - 1, idx))
            if dbm > lv[idx]:
                lv[idx] = dbm
        return lv

    def _handle(self, cmd):
        self.sent.append(cmd)
        if cmd == "version":
            self._reply(cmd, self.version)
        elif cmd.startswith("rbw"):
            self._reply(cmd, "")
        elif cmd.startswith("sweep"):
            parts = cmd.split()
            if len(parts) >= 4:
                self.start = int(parts[1])
                self.stop = int(parts[2])
                self.points = int(parts[3])
            self._reply(cmd, "")
        elif cmd == "frequencies":
            self._reply(cmd, "\n".join(str(f) for f in self._freqs()))
        elif cmd.startswith("data"):
            freqs = self._freqs()
            self._reply(cmd, "\n".join("%.9f" % v for v in self._trace(freqs)))
        else:
            self._reply(cmd, "")


def args_for(argv):
    return t.build_parser().parse_args(argv)


# --- cmd(): echo stripping and prompt detection ---------------------------

fake = FakeTinySA([])
link = t.TinySALink(fake, timeout=1.0)
check(link.cmd("version") == "tinySA4_v1.4-fake", "version body")
check(fake.sent[-1] == "version", "command was sent")
check(link.cmd("rbw 10") == "", "empty body between echo and prompt")

# A command whose body has many lines, space- and newline-mixed.
fake2 = FakeTinySA([])
fake2.start, fake2.stop, fake2.points = 0, 100, 3
link2 = t.TinySALink(fake2, timeout=1.0)
check(t.parse_ints(link2.cmd("frequencies")) == [0, 50, 100], "frequencies parsed")

# --- parsers --------------------------------------------------------------

check(t.parse_ints("10 20\n30\n") == [10, 20, 30], "parse_ints")
check(t.parse_ints("1.5 20 x 30") == [20, 30], "parse_ints skips floats/junk")
check(t.parse_floats("-23.0 -24.5\n-95.000000000") ==
      [-23.0, -24.5, -95.0], "parse_floats")
check(t.parse_floats("14000000 -23.0") == [-23.0],
      "parse_floats skips integers (freqs)")

# --- timeout (no data) ----------------------------------------------------


class Dead:
    def write(self, data):
        pass

    def read(self, n):
        return b""


try:
    t.TinySALink(Dead(), timeout=0.0).cmd("version")
    check(False, "timeout should raise")
except t.ToolError:
    check(True, "timeout raises ToolError")

# --- do_sweep -------------------------------------------------------------

fake3 = FakeTinySA([(14_100_000, -10.0)])
link3 = t.TinySALink(fake3, timeout=1.0)
f3, l3 = t.do_sweep(link3, 10_000_000, 20_000_000, 101, "10")
check(len(f3) == 101 and len(l3) == 101, "sweep returns 101 points")
check("rbw 10" in fake3.sent, "rbw was set")
check(any(c.startswith("sweep ") for c in fake3.sent), "sweep was sent")

# empty data -> ToolError, not a crash
fakeE = FakeTinySA([])
fakeE.start, fakeE.stop, fakeE.points = 0, 0, 0  # no points -> empty
try:
    t.do_sweep(t.TinySALink(fakeE, timeout=1.0), 0, 10, 0, None)
    check(False, "empty sweep should raise")
except t.ToolError:
    check(True, "empty sweep raises ToolError")

# stop <= start -> ToolError
try:
    t.do_sweep(t.TinySALink(FakeTinySA([]), timeout=1.0), 100, 100, 10, None)
    check(False, "bad range should raise")
except t.ToolError:
    check(True, "stop<=start raises ToolError")

# --- peak_in_window -------------------------------------------------------

freqs = [0, 1000, 2000, 3000, 4000]
levels = [-90.0, -10.0, -90.0, -40.0, -90.0]
check(t.peak_in_window(freqs, levels, 1000, 100) == (1000, -10.0), "peak hit")
check(t.peak_in_window(freqs, levels, 1500, 600) == (1000, -10.0),
      "peak within window picks the strongest")
check(t.peak_in_window(freqs, levels, 10000, 100) is None, "no sample -> None")

# --- marker add-back and dBc ----------------------------------------------

m = t.marker_report(freqs, levels, 3000, 100, ref_dbm=-10.0, atten_db=30.0)
check(approx(m["level_dbm"], -40.0), "marker level is the raw reading")
check(approx(m["src_dbm"], -10.0), "src_dbm adds the pad back (-40+30)")
check(approx(m["dbc"], -30.0), "dbc is level - ref (-40 - -10)")

# --- harmonics via collect_markers ----------------------------------------
# carrier -10 dBm, 2nd -50 (=-40 dBc), 3rd -70 (=-60 dBc); 4th,5th absent.
carrier = 7_000_000
sigs = [(carrier, -10.0), (2 * carrier, -50.0), (3 * carrier, -70.0)]
fh = FakeTinySA(sigs)
lk = t.TinySALink(fh, timeout=1.0)
start, stop = carrier * 0.9, carrier * 5 * 1.1
fq, lv = t.do_sweep(lk, start, stop, 401, None)
win = t.default_window_hz("auto", 401, start, stop)
a = args_for(["--carrier-hz", str(carrier), "--atten-db", "20"])
ms = t.collect_markers(a, fq, lv, win)
names = {m["name"]: m for m in ms}
check("carrier" in names and approx(names["carrier"]["dbc"], 0.0), "carrier 0 dBc")
check("2x" in names and approx(names["2x"]["dbc"], -40.0, 0.5),
      "2nd harmonic ~ -40 dBc")
check("3x" in names and approx(names["3x"]["dbc"], -60.0, 0.5),
      "3rd harmonic ~ -60 dBc")
# 4th and 5th are within the auto range (stop = 5x carrier x 1.1) with no
# signal there, so they read the floor (good suppression), not a faked value.
check("4x" in names and names["4x"]["dbc"] < -70.0,
      "4th harmonic reads the noise floor, well down")
check("5x" in names and names["5x"]["dbc"] < -70.0,
      "5th harmonic reads the noise floor, well down")
# atten add-back reaches the marker
check(approx(names["carrier"]["src_dbm"], names["carrier"]["level_dbm"] + 20.0),
      "marker src_dbm uses --atten-db")

# A harmonic ABOVE the swept range is omitted entirely, never faked.
an = args_for(["--carrier-hz", str(carrier), "--start-hz", str(int(start)),
               "--stop-hz", str(int(2.5 * carrier))])
fqn, lvn = t.do_sweep(t.TinySALink(FakeTinySA(sigs), timeout=1.0),
                      start, 2.5 * carrier, 401, None)
winn = t.default_window_hz("auto", 401, start, 2.5 * carrier)
msn = t.collect_markers(an, fqn, lvn, winn)
namesn = {m["name"] for m in msn}
check("2x" in namesn and "3x" not in namesn and "4x" not in namesn,
      "harmonics above the swept range are omitted")

# --- sideband dBc ---------------------------------------------------------
# wanted tone at f+1500 = -10, opposite sideband at f-1500 = -43 -> -33 dBc
dial = 14_100_000
tone = 1500.0
sb_sigs = [(dial + tone, -10.0), (dial - tone, -43.0)]
fh2 = FakeTinySA(sb_sigs)
lk2 = t.TinySALink(fh2, timeout=1.0)
s2, e2 = dial - tone * 4, dial + tone * 4
fq2, lv2 = t.do_sweep(lk2, s2, e2, 601, None)
win2 = t.default_window_hz("auto", 601, s2, e2)
a2 = args_for(["--carrier-hz", str(dial), "--sideband", "--tone-hz", str(tone)])
ms2 = t.collect_markers(a2, fq2, lv2, win2)
nm2 = {m["name"].split()[0]: m for m in ms2}
check("wanted" in nm2 and "image" in nm2, "sideband markers present")
check(approx(nm2["image"]["dbc"], -33.0, 0.6),
      "opposite sideband ~ -33 dBc (image -43 - wanted -10)")

# --- overload guard -------------------------------------------------------

# +33 dBm source through a 30 dB pad = +3 dBm at the input: ok on both.
ai, mx = t.overload_check(33.0, 30.0, "ultra")
check(approx(ai, 3.0) and approx(mx, 6.0), "guard: +3 dBm vs ultra +6, ok")
ai, mx = t.overload_check(33.0, 30.0, "basic")
check(approx(mx, 10.0), "basic max is +10 dBm")

# +33 dBm through only 20 dB = +13 dBm: over both limits.
for model in ("basic", "ultra"):
    try:
        t.overload_check(33.0, 20.0, model)
        check(False, "overload should raise for %s" % model)
    except t.Overload:
        check(True, "overload raises for %s" % model)

# exactly at the limit is allowed (not over).
try:
    t.overload_check(6.0, 0.0, "ultra")
    check(True, "at the limit is allowed")
except t.Overload:
    check(False, "at the limit should be allowed")

# unknown model
try:
    t.overload_check(0.0, 0.0, "nano")
    check(False, "unknown model should raise")
except t.ToolError:
    check(True, "unknown model raises")

# --- CSV written correctly, with the pad added back -----------------------

tmp = tempfile.mkdtemp(prefix="tinysa_test_")
csv_path = os.path.join(tmp, "s.csv")
t.write_csv(csv_path, [1000, 2000], [-50.0, -20.0], atten_db=15.0)
with open(csv_path) as fh_csv:
    rows = fh_csv.read().splitlines()
check(rows[0] == "freq_hz,level_dbm_at_tinysa,level_dbm_source", "csv header")
check(rows[1] == "1000,-50.000,-35.000", "csv row adds the pad (-50+15)")
check(rows[2] == "2000,-20.000,-5.000", "csv second row")

# --- end to end through run() with a fake link, writing CSV + PNG ---------

fh3 = FakeTinySA([(carrier, -10.0), (2 * carrier, -50.0)])
csv2 = os.path.join(tmp, "run.csv")
png2 = os.path.join(tmp, "run.png")
a3 = args_for(["-p", "FAKE", "--carrier-hz", str(carrier), "--atten-db", "30",
               "--expect-dbm", "33", "--model", "ultra", "--points", "401",
               "--csv", csv2, "--png", png2])
rc = t.run(a3, link_factory=lambda port: fh3)
check(os.path.exists(csv2), "run wrote the CSV")
check(os.path.exists(png2) and os.path.getsize(png2) > 0, "run wrote a PNG")
check(fh3.sent and "version" in fh3.sent, "run queried version")
# run must never send a transmit/keying command (it only reads the tinySA)
for c in fh3.sent:
    check(c.split()[0] in ("version", "rbw", "sweep", "frequencies", "data"),
          "only read-only tinySA commands sent, saw %r" % c)

# points over the model limit is refused before opening the port
a4 = args_for(["-p", "FAKE", "--start-hz", "1", "--stop-hz", "2",
               "--points", "500", "--model", "ultra"])
opened = []
try:
    t.run(a4, link_factory=lambda port: opened.append(port) or FakeTinySA([]))
    check(False, "too many points should raise")
except t.ToolError:
    check(not opened, "port not opened when points exceed the limit")

# the overload guard in run() refuses before opening the port
a5 = args_for(["-p", "FAKE", "--carrier-hz", "14100000", "--atten-db", "10",
               "--expect-dbm", "33", "--model", "ultra"])
opened2 = []
try:
    t.run(a5, link_factory=lambda port: opened2.append(port) or FakeTinySA([]))
    check(False, "run should refuse an overload setup")
except t.Overload:
    check(not opened2, "port not opened when the guard refuses")

if fails:
    print("test_tinysa_log: %d failed" % fails)
    sys.exit(1)
print("test_tinysa_log: ok")
