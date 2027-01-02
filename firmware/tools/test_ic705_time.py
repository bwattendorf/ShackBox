#!/usr/bin/env python3
"""Host test of tools/ic705_update.py --time and --time-check against a fake
radio that answers "time" as src/rtos/ontime.c does, on a fake clock, so
that the cable's delays are the test's to choose:

- the PC's UTC reaches the radio with half the round trip added: the
  radio's time is then off by no more than half the round trip, whichever
  way the delay was shared out, and with a PC clock that steps 16 ms;
- a round trip over 400 ms is not put to use: tried 5 times, then nothing
  is set and what the radio had stays; one good try among them is used;
- a radio that refuses ("time set" on another link, a PC clock from before
  the firmware), a program without "time" (the boot stage, an older
  ShackBox) and a refused "time use" stop the tool, said in words;
- --time-check sends "time" alone and says how far the radio's time is
  from the PC's; --time with --host, --restart, --run or --boot is refused
  before anything is sent;
- the tool's limits are ontime.h's, and the fake radio's answers are
  ontime.c's own texts.

    python3 tools/test_ic705_time.py

Prints "test_ic705_time: N checks, M failed" as the other tests do.
"""
import calendar
import contextlib
import io
import math
import re
import sys
import time
import types
from pathlib import Path

# the tool imports pyserial; this test needs none of it
if "serial" not in sys.modules:
    try:
        import serial  # noqa: F401
        import serial.tools.list_ports  # noqa: F401
    except ImportError:
        fake = types.ModuleType("serial")
        fake.SerialException = OSError
        fake.tools = types.SimpleNamespace(list_ports=types.SimpleNamespace(comports=lambda: []))
        sys.modules["serial"] = fake
        sys.modules["serial.tools"] = fake.tools
        sys.modules["serial.tools.list_ports"] = fake.tools.list_ports

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import ic705_update as U  # noqa: E402

checks = failed = 0
UTC0 = calendar.timegm((2027, 1, 1, 12, 0, 0)) + 0.4321     # a made-up moment


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


class Clock:
    """The PC's two clocks on the test's own time @t (s): perf_counter()
    steady; time() UTC, @error s off, in steps of @step s."""

    def __init__(self, error=0.0, step=0.0):
        self.t = 100.0
        self.error = error
        self.step = step

    def true_utc(self, t):
        return UTC0 + (t - 100.0)

    def perf_counter(self):
        return self.t

    def time(self):
        self.t += 1e-6                  # a call takes a moment
        now = self.true_utc(self.t) + self.error
        return math.floor(now / self.step) * self.step if self.step else now

    def wait(self, dt):
        self.t += dt


class RealClock:
    """The PC's own clocks, for a run through U.run(), which uses them."""
    error = 0.0

    def true_utc(self, t):
        return time.time()

    def perf_counter(self):
        return time.perf_counter()

    def time(self):
        return time.time()

    def wait(self, dt):
        pass


class FakeRadio:
    """pyserial's Serial, as the tool uses it, on a radio whose console has
    ontime.c's "time": a line is run @out s after its last byte was written
    and its answer is back @back s after that (each "time set" takes the
    next pair of @delays, the last one for the rest)."""

    def __init__(self, clock, delays=((0.030, 0.050),), gps=False, local=True, has_time=True):
        self.clock = clock
        self.delays = list(delays)
        self.gps = gps                  # its GPS has a time: true UTC
        self.local = local              # the USB cable, else the network console
        self.has_time = has_time        # else the boot stage or an older ShackBox
        self.floor_ms = calendar.timegm((2026, 12, 22, 0, 0, 0)) * 1000
        self.held = None                # (UTC ms, when)
        self.have = None                # (UTC ms, when, error ms)
        self.lines = []                 # what was typed
        self.used = []                  # each "time use" MS
        self.queue = [(0.0, b"\r\nShackBox test\r\n" + U.PROMPT)]   # (when it is in, bytes)
        self.line = b""
        self.timeout = 0.2
        self.dtr = False

    # ----------------------------------------------------- the radio's side
    def pc_ms(self, t):
        return self.have[0] + (t - self.have[1]) * 1000

    def error_ms(self, t):
        """how far the PC's time, as the radio runs it on, is from true UTC"""
        return self.pc_ms(t) - self.clock.true_utc(t) * 1000

    def report(self, t):
        if self.gps:
            text = "time: %s UTC, from the GPS\n" % U.utc_text(int(self.clock.true_utc(t) * 1000))
            if self.have:
                d = int(self.error_ms(t))
                text += "  the PC's, %u min old: %s%u ms from the GPS's\n" % ((t - self.have[1]) // 60,
                                                                           "-" if d < 0 else "+", abs(d))
            return text
        if self.have:
            return "time: %s UTC, from the PC, %u min old, within %u ms\n" % (
                U.utc_text(int(self.pc_ms(t))), (t - self.have[1]) // 60, self.have[2])
        return "time: none: no GPS time, and no PC's (tools/ic705_update.py --time, over the USB cable)\n"

    def answer(self, words, t):
        if words[:2] == ["log", "off"] or not words:
            return ""
        if words[0] == "echo":
            return " ".join(words[1:]) + "\n"
        if words[0] != "time" or not self.has_time:
            return "unknown command: %s (try help)\n" % words[0]
        if len(words) == 1:
            return self.report(t)
        if not self.local:
            return "time %s: on the USB console only\n" % words[1]
        if words[1] == "set" and len(words) == 4:
            y, mo, d = (int(x) for x in words[2].split("-"))
            hh, mm, ss = words[3].split(":")
            ms = calendar.timegm((y, mo, d, int(hh), int(mm), int(ss[:2]))) * 1000 + int(ss[3:])
            self.held = None
            if ms < self.floor_ms:
                return "time set: refused: that is before this firmware was built (is the PC's clock set?)\n"
            self.held = (ms, t)
            return "time: held, %s UTC; \"time use MS\" puts it to use\n" % U.utc_text(ms)
        if words[1] == "use" and len(words) == 3:
            rt = int(words[2])
            self.used.append(rt)
            held, self.held = self.held, None
            if not held or t - held[1] > 5.0:
                return "time use: nothing held (\"time set\" first, then this within 5 s)\n"
            if rt > 400:
                return ("time use: refused: a round trip of %u ms is too slow to be right to 0.2 s (400 at most)\n"
                        % rt)
            self.have = (held[0] + rt // 2, held[1], rt // 2 + 2)
            return "time use: ok\n" + self.report(t)
        return "usage: time [set YYYY-MM-DD HH:MM:SS.mmm|use MS|clear]\n"

    # ------------------------------------------------------ the port's side
    def write(self, b):
        now = self.clock.perf_counter()
        for c in b:
            if c == 0x0D:
                words = self.line.decode().split()
                self.line = b""
                self.lines.append(" ".join(words))
                out, back = 0.0, 0.0
                if words[:2] == ["time", "set"]:
                    out, back = self.delays[0]
                    if len(self.delays) > 1:
                        self.delays.pop(0)
                elif words and words[0] == "time":
                    out, back = self.delays[-1]
                text = self.answer(words, now + out)
                self.queue.append((now, b"\r\n"))
                self.queue.append((now + out + back, text.replace("\n", "\r\n").encode() + U.PROMPT))
            elif c == 0x15:
                self.line = b""
            else:
                self.line += bytes([c])
                self.queue.append((now, bytes([c])))    # the echo
        return len(b)

    def ready(self):
        now = self.clock.perf_counter()
        n = 0
        for when, data in self.queue:
            if when > now:
                break
            n += len(data)
        return n

    @property
    def in_waiting(self):
        return self.ready()

    def read(self, n):
        # as pyserial's: back when @n bytes are in, or at its timeout with fewer
        start = self.clock.perf_counter()
        full, count = start + self.timeout, 0
        for when, data in self.queue:
            count += len(data)
            if count >= n:
                full = min(full, max(when, start))
                break
        self.clock.wait(full - start)
        got = b""
        now = self.clock.perf_counter()
        while self.queue and self.queue[0][0] <= now and len(got) < n:
            when, data = self.queue.pop(0)
            take = n - len(got)
            got += data[:take]
            if data[take:]:
                self.queue.insert(0, (when, data[take:]))
        return got

    def flush(self):
        pass


def radio(clock, **kw):
    r = U.Radio.__new__(U.Radio)
    r.s = FakeRadio(clock, **kw)
    r.buf = b""
    r.until(U.PROMPT)                   # the banner
    return r


def call(fn, *a):
    """@fn run with what it prints caught: (its result, the exit or None, the text)"""
    out = io.TextIOWrapper(io.BytesIO(), encoding="utf-8", write_through=True)
    stop = got = None
    try:
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
            got = fn(*a)
    except SystemExit as e:
        stop = e.code if e.code is not None else 0
        if isinstance(stop, str):
            out.write(stop + "\n")
    out.seek(0)
    return got, stop, out.read()


def sets(r):
    return [line for line in r.s.lines if line.startswith("time set")]


def have_time():
    """has the tool --time at all (before the change: no)"""
    return all(hasattr(U, n) for n in ("send_time", "check_time", "time_ask", "TIME_RT_MAX_MS"))


def sending():
    # the delay shared out three ways: the radio's time is within half the round trip
    for out, back in ((0.030, 0.050), (0.0001, 0.300), (0.300, 0.0001), (0.002, 0.002), (0.199, 0.199)):
        c = Clock()
        r = radio(c, delays=[(out, back)])
        _, stop, text = call(U.send_time, r, c)
        rt = (out + back) * 1000
        ok(stop is None and r.s.have is not None, "%g+%g s: taken (%r %r)" % (out, back, stop, text))
        if r.s.have is None:
            continue
        err = r.s.error_ms(c.t)
        ok(len(r.s.used) == 1 and rt <= r.s.used[0] <= rt + 3,
           "%g+%g s: the round trip told to the radio is the one there was (%r)" % (out, back, r.s.used))
        ok(abs(err) <= r.s.used[0] / 2 + 2, "%g+%g s: off by %.1f ms, within half the round trip" % (out, back, err))
        ok(abs(err - (rt / 2 - out * 1000)) <= 2.5,
           "%g+%g s: off by %.1f ms: half the round trip less the way out" % (out, back, err))
        ok(r.s.have[2] == r.s.used[0] // 2 + 2, "the radio knows how far off")
        ok(len(sets(r)) == 1 and r.s.lines[-1] == "time", "one set, one use, then the check (%r)" % r.s.lines)
        ok("time use: ok" in text and "from the PC, 0 min old" in text and "round trip %d ms" % r.s.used[0] in text,
           "said (%r)" % text)
        ok("%d minutes" % U.TIME_GOOD_MIN in text and "this PC's clock" in text, "how long, and whose clock (%r)" % text)

    # a PC clock that steps every 15.6 ms: the stamp is taken as it steps
    c = Clock(step=0.015625)
    r = radio(c)
    _, stop, text = call(U.send_time, r, c)
    ok(stop is None and r.s.have is not None, "a coarse PC clock: taken (%r)" % text)
    if r.s.have:
        err = r.s.error_ms(c.t)
        ok(abs(err - 10) <= 2.5, "a coarse PC clock: off by %.1f ms, as with a fine one (10)" % err)

    # the radio's GPS has a time: the PC's is taken all the same, and the answer says whose time the slots run on
    c = Clock()
    r = radio(c, gps=True)
    _, stop, text = call(U.send_time, r, c)
    ok(stop is None and r.s.have is not None and "from the GPS" in text and "the radio's time (the GPS's) is" in text,
       "with the GPS on (%r %r)" % (stop, text))


def slow():
    # every round trip over 400 ms: 5 tries, nothing put to use
    c = Clock()
    r = radio(c, delays=[(0.300, 0.200)])
    _, stop, text = call(U.send_time, r, c)
    ok(stop not in (None, 0), "too slow: the tool stops (%r)" % (stop,))
    ok(len(sets(r)) == 5 and r.s.used == [] and r.s.have is None,
       "too slow: 5 tries, no \"time use\", nothing in use (%r)" % r.s.lines)
    ok("too slowly" in text and "400" in text and "as it was" in text, "too slow: said (%r)" % text)

    # ... and what the radio had stays
    c = Clock()
    r = radio(c, delays=[(0.010, 0.010), (0.300, 0.200)])
    call(U.send_time, r, c)
    had = r.s.have
    ok(had is not None, "a good one first")
    c.wait(600)
    _, stop, text = call(U.send_time, r, c)
    ok(stop not in (None, 0) and r.s.have == had, "too slow: the time the radio had is as it was (%r)" % text)

    # 401 ms is refused, 400 taken (the fake clock's round trip is exact to the read's 2 ms)
    c = Clock()
    r = radio(c, delays=[(0.200, 0.2015)])
    _, stop, text = call(U.send_time, r, c)
    ok(stop not in (None, 0) and r.s.used == [], "a round trip just over 400 ms: not used (%r)" % text)
    c = Clock()
    r = radio(c, delays=[(0.200, 0.1995)])
    _, stop, text = call(U.send_time, r, c)
    ok(stop is None and r.s.used == [400], "a round trip of 400 ms: used (%r %r)" % (r.s.used, text))

    # two slow tries, then a good one: that one is used
    c = Clock()
    r = radio(c, delays=[(0.5, 0.5), (0.3, 0.3), (0.020, 0.020)])
    _, stop, text = call(U.send_time, r, c)
    ok(stop is None and len(sets(r)) == 3 and len(r.s.used) == 1 and 40 <= r.s.used[0] <= 43,
       "the third try is good: used (%r %r)" % (r.s.lines, text))
    if r.s.have:
        ok(abs(r.s.error_ms(c.t)) <= 2.5, "... and right (%.1f ms)" % r.s.error_ms(c.t))


def refused():
    # the network console: the radio refuses, the tool says so and sends no "use"
    c = Clock()
    r = radio(c, local=False)
    _, stop, text = call(U.send_time, r, c)
    ok(stop not in (None, 0) and "on the USB console only" in text, "another link: stops, in the radio's words (%r)" % text)
    ok(len(sets(r)) == 1 and r.s.used == [] and r.s.have is None, "another link: one try, no use (%r)" % r.s.lines)

    # the PC's clock was never set (2019): the radio refuses
    c = Clock(error=-8 * 365 * 86400.0)
    r = radio(c)
    _, stop, text = call(U.send_time, r, c)
    ok(stop not in (None, 0) and "before this firmware was built" in text and r.s.used == [] and r.s.have is None,
       "a PC clock years back: refused, said (%r)" % text)

    # the boot stage, an older ShackBox: no "time"
    for fn in (U.send_time, U.check_time):
        c = Clock()
        r = radio(c, has_time=False)
        _, stop, text = call(fn, r, c)
        ok(stop not in (None, 0) and "no \"time\" command" in text and "APP.BIN" in text,
           "%s, no such command: said (%r)" % (fn.__name__, text))
        ok(len(r.s.lines) == 1, "... and nothing more sent (%r)" % r.s.lines)

    # "time use" refused by the radio (it came 6 s after the set): the tool stops
    c = Clock()
    r = radio(c)
    command = r.command

    def late(line, timeout=5.0):
        c.wait(6.0)
        return command(line, timeout)

    r.command = late
    _, stop, text = call(U.send_time, r, c)
    ok(stop not in (None, 0) and "nothing held" in text and r.s.have is None,
       "a refused \"time use\": stops, in the radio's words (%r)" % text)


def checking():
    # the radio on its GPS, this PC's clock 250 ms fast: said, nothing changed
    c = Clock(error=0.250)
    r = radio(c, gps=True)
    off, stop, text = call(U.check_time, r, c)
    ok(stop is None and r.s.lines == ["time"], "--time-check: \"time\" alone (%r)" % r.s.lines)
    ok(off is not None and abs(off + 250) <= 41, "--time-check: %r ms, the PC 250 fast" % (off,))
    m = re.search(r"the radio's time \(the GPS's\) is ([+-]\d+) ms from this PC's clock, give or take (\d+) ms", text)
    ok(m is not None and abs(int(m.group(1)) + 250) <= int(m.group(2)) and int(m.group(2)) <= 42,
       "--time-check: said (%r)" % text)

    # on the PC's time, given a while ago
    c = Clock()
    r = radio(c, delays=[(0.004, 0.004)])
    call(U.send_time, r, c)
    c.wait(25 * 60)
    n = len(r.s.lines)
    off, stop, text = call(U.check_time, r, c)
    ok(stop is None and r.s.lines[n:] == ["time"] and "from the PC, 25 min old" in text, "25 minutes on (%r)" % text)
    ok(off is not None and abs(off) <= 6 and "(the PC's)" in text, "... still this PC's time (%r)" % (off,))

    # no time at all: the radio's words, no distance
    c = Clock()
    r = radio(c)
    off, stop, text = call(U.check_time, r, c)
    ok(off is None and stop is None and "time: none" in text and "from this PC's clock" not in text,
       "no time: said as the radio says it (%r)" % text)


def through_run():
    """the options, and U.run() to the fake radio on the PC's real clocks"""
    def parsed(*argv):
        old, sys.argv = sys.argv, ["ic705_update.py"] + list(argv)
        try:
            return call(U.args)
        finally:
            sys.argv = old

    a, stop, text = parsed("--time")
    ok(stop is None and a is not None and a.time and not a.time_check, "--time (%r)" % text)
    a, stop, text = parsed("--time-check")
    ok(stop is None and a is not None and a.time_check and not a.time, "--time-check (%r)" % text)
    a, stop, text = parsed("APP.BIN")
    ok(stop is None and a is not None and not a.time and not a.time_check, "neither, unless asked")
    for more in (["--host", "192.168.1.50"], ["--restart"], ["--run"], ["--boot"]):
        a, stop, text = parsed("--time", *more)
        ok(stop == 2 and "--time" in text, "--time %s: refused (%r %r)" % (more[0], stop, text))
    a, stop, text = parsed("--time-check", "--host", "192.168.1.50")
    ok(stop is None, "--time-check over the network: allowed, it changes nothing")

    def run(**kw):
        c = RealClock()
        r = radio(c, delays=[(0.0, 0.0)])
        a = types.SimpleNamespace(port="COM0", password=None, files=[], load=[], ls=False, cmd=[], go=None,
                                  shot=None, restart=False, run=False, boot=False, timeout=1, wait=1, get=[],
                                  out=None, card=None, time=False, time_check=False)
        a.__dict__.update(kw)
        radio_class, U.Radio = U.Radio, lambda url: r
        try:
            _, stop, text = call(U.run, a)
        finally:
            U.Radio = radio_class
        return r, stop, text

    r, stop, text = run(time=True, cmd=["time"])
    times = [line for line in r.s.lines if line.startswith("time")]
    ok(stop is None and r.s.have is not None, "run --time: taken (%r %r)" % (stop, text))
    ok(len(times) == 4 and times[0].startswith("time set 20") and times[1].startswith("time use ")
       and times[2:] == ["time", "time"], "run --time --cmd time: set, use, check, then the command (%r)" % times)
    if r.s.have:
        err = r.s.error_ms(r.s.clock.perf_counter())
        ok(abs(err) <= r.s.used[0] / 2 + 2, "run --time: the radio is %.1f ms from this PC, within half the "
           "round trip it was told (%d ms)" % (err, r.s.used[0]))
    r, stop, text = run(time_check=True)
    ok(stop is None and [line for line in r.s.lines if line.startswith("time")] == ["time"] and r.s.have is None,
       "run --time-check: asks, sets nothing (%r)" % r.s.lines)
    r, stop, text = run()
    ok(stop is None and not [line for line in r.s.lines if line.startswith("time")], "run: no \"time\" unless asked")


def the_radios():
    """the tool's limits are the radio's, and the fake's answers its texts"""
    h = (HERE.parent / "src/rtos/ontime.h").read_text(encoding="utf-8")
    c = (HERE.parent / "src/rtos/ontime.c").read_text(encoding="utf-8")
    for whose in ("GPS", "network", "PC"):
        m = U.TIME_RE.match("time: 2027-01-01 12:00:00.250 UTC, from the %s, 0 min old, within 20 ms" % whose)
        ok(m is not None and m.group(8) == whose, "the radio's time from the %s is read" % whose)
    m = re.search(r"#define ONTIME_RT_MAX_MS\s+(\d+)u", h)
    ok(m is not None and int(m.group(1)) == U.TIME_RT_MAX_MS, "TIME_RT_MAX_MS is ONTIME_RT_MAX_MS")
    m = re.search(r"#define ONTIME_PC_MS\s+\((\d+)u \* 60u \* 60u \* 1000u\)", h)
    ok(m is not None and int(m.group(1)) * 60 == U.TIME_GOOD_MIN, "TIME_GOOD_MIN is ONTIME_PC_MS")
    ok(re.search(r"#define ONTIME_HELD_MS\s+5000u", h) is not None, "the fake's 5 s are ONTIME_HELD_MS")
    for text in ('say("time: held, ");', '"%04d-%02d-%02d %02d:%02d:%02d.%03d UTC"', 'say("time: ");',
                 'say(", from the GPS\\n");', '", from the PC, %u min old, within %u ms\\n"',
                 'say("time use: ok\\n");', '"time %s: on the USB console only\\n"',
                 '"time set: refused: that is before this firmware was built',
                 '"time use: nothing held', 'p->unix_ms = p->held_unix_ms + rt_ms / 2;'):
        ok(text in c, "ontime.c has %s" % text)
    d = U.__doc__
    ok("--time " in d and "--time-check" in d and "%d ms" % U.TIME_RT_MAX_MS in d and "2 hours" in d,
       "the tool's own text says what --time does")


def main():
    if not have_time():
        ok(False, "tools/ic705_update.py has no --time")
    else:
        sending()
        slow()
        refused()
        checking()
        through_run()
        the_radios()
    print("test_ic705_time: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
