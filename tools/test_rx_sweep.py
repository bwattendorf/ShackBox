#!/usr/bin/env python3
"""Tests for tools/rx_sweep.py: python3 tools/test_rx_sweep.py

Every byte here is MADE UP by the mock instruments below. No real tinySA,
no real radio, no serial port and no pyserial are needed, and NOTHING ever
transmits: the mock radio always reports Transmit OFF unless a test sets it
ON to check the safety gate, and the mock tinySA only pretends to generate.

The mock replies copy the real console output formats so the parsers are
exercised: `tx guard`'s "transmit: OFF ..." line (dsp_cmd.c), `fm`'s and
`smeter`'s lines (ui_cmd.c / drivers/radio.c), and the tinySA's bare prompt
answers (tinySA wiki). The S-meter numbers are invented."""

import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rx_sweep as rx  # noqa: E402

fails = 0


def check(cond, msg):
    global fails
    if not cond:
        fails += 1
        print("FAIL:", msg)


# --- mock instruments -----------------------------------------------------


class MockTinySA:
    """Pretends to be a tinySA in signal-generator use. Tracks whether the
    RF output is on and the set frequency, and records every command."""

    def __init__(self):
        self.output_on = False
        self.freq = None
        self.in_output_mode = False
        self.level_dbm = None
        self.cmds = []

    def command(self, text, timeout=None):
        self.cmds.append(text)
        parts = text.split()
        if parts[:1] == ["version"]:
            return "tinySA4_v1.4-fake\nHW Version:V0.4.5.4"
        if parts[:2] == ["mode", "low"] or parts[:2] == ["mode", "high"]:
            if len(parts) == 3 and parts[2] == "output":
                self.in_output_mode = True
            elif len(parts) == 3 and parts[2] == "input":
                self.in_output_mode = False
            return ""
        if parts[:1] == ["level"] and len(parts) == 2:
            self.level_dbm = int(parts[1])
            return ""
        if parts[:1] == ["freq"] and len(parts) == 2:
            self.freq = int(parts[1])
            return ""
        if parts == ["output", "on"]:
            self.output_on = True
            return ""
        if parts == ["output", "off"]:
            self.output_on = False
            return ""
        return ""

    def close(self):
        pass


class MockRadio:
    """Pretends to be the ShackBox console. Its S-meter rises when the linked
    generator is on near the tuned frequency, except at a configurable dead
    spot. Can report Transmit ON, and can raise at a chosen point."""

    FLOOR = 0x010
    SIGNAL = 0x180

    def __init__(self, gen, tx_on=False, dead_hz=None,
                 raise_on_smeter_hz=None):
        self.gen = gen
        self.tx_on = tx_on
        self.dead_hz = dead_hz
        self.raise_on_smeter_hz = raise_on_smeter_hz
        self.tuned_hz = None
        self.mode = "usb"
        self.cmds = []

    def _field(self):
        g = self.gen
        if (g.output_on and self.tuned_hz is not None and g.freq is not None
                and abs(g.freq - self.tuned_hz) <= 4000
                and self.tuned_hz != self.dead_hz):
            return self.SIGNAL
        return self.FLOOR

    def command(self, text, timeout=None):
        self.cmds.append(text)
        parts = text.split()
        if parts[:2] == ["tx", "guard"]:
            state = "ON" if self.tx_on else "OFF"
            return ("transmit: %s (SET > Function > Transmit); Max TX Power "
                    "100%%, build cap 100%%: ceiling 100%% RF POWER\n"
                    "guard: latched no; drive normal; ...\n" % state)
        if parts[:1] == ["fm"] and len(parts) >= 3:
            self.tuned_hz = int(round(float(parts[1]) * 1_000_000))
            self.mode = parts[2]
            f = self._field()
            return ("%s %.6f MHz (band record 3), AF 128\n"
                    "S-meter %03x, SQL 0, squelch closed\n"
                    % (self.mode, self.tuned_hz / 1e6, f))
        if parts[:1] == ["smeter"]:
            if (self.raise_on_smeter_hz is not None
                    and self.tuned_hz == self.raise_on_smeter_hz):
                raise rx.ToolError("boom (injected)")
            f = self._field()
            if len(parts) == 2:  # averaged
                return ("3 readings in %s s: field least %03x, average %03x, "
                        "most %03x; dB over S9 -3, -1, 1" % (parts[1], f, f, f))
            s = 5 if f > self.FLOOR else 1
            db = -1 if f > self.FLOOR else -40
            return ("field %03x, S %d, %d dB over S9; band 3, preamp 0, "
                    "%d Hz; mode 1, passband 2400 Hz, stock's FPGA"
                    % (f, s, db, self.tuned_hz or 0))
        return ""

    def close(self):
        pass


def make_args(**over):
    args = rx.build_parser().parse_args([])
    for k, v in over.items():
        setattr(args, k, v)
    return args


def quiet(*a, **k):
    pass


# --- unit tests -----------------------------------------------------------


def test_frequency_plans():
    pts = rx.log_points(1_000_000, 100_000_000, 3)
    check(pts[0] == 1_000_000 and pts[-1] == 100_000_000, "log endpoints")
    check(abs(pts[1] - 10_000_000) < 2, "log midpoint ~10 MHz, got %d" % pts[1])
    lin = rx.linear_points(0, 1000, 500)
    check(lin == [0, 500, 1000], "linear points %r" % lin)
    check(rx.parse_freq_list("14.074e6, 145.5e6") == [14074000, 145500000],
          "parse_freq_list")
    try:
        rx.parse_freq_list("abc")
        check(False, "bad freq should raise")
    except rx.ToolError:
        pass


def test_mode_parse():
    check(rx.parse_modes("usb,cw") == ["usb", "cw"], "mode list")
    check(rx.parse_modes("all") == rx.ALL_MODES, "mode all")
    try:
        rx.parse_modes("usb,nope")
        check(False, "bad mode should raise")
    except rx.ToolError:
        pass


def test_segments():
    check(rx.in_any_segment(835_000_000, rx.CELLULAR_SEGMENTS_HZ) is not None,
          "835 MHz is cellular")
    check(rx.in_any_segment(145_000_000, rx.CELLULAR_SEGMENTS_HZ) is None,
          "145 MHz is not cellular")


def test_smeter_parse():
    gen = MockTinySA()
    r = rx.Radio(MockRadio(gen))
    gen.output_on = False
    r._c.tuned_hz = 14_074_000  # type: ignore[attr-defined]
    rd = r.smeter(0)
    check(rd is not None and rd.field == MockRadio.FLOOR, "floor field parsed")
    check(rd.s == 1 and rd.db == -40, "S and dB parsed")
    rda = r.smeter(3)
    check(rda is not None and rda.field == MockRadio.FLOOR, "averaged field")


def test_transmit_gate_blocks_when_on():
    gen = MockTinySA()
    radio = MockRadio(gen, tx_on=True)
    args = make_args(freqs="14.074e6", modes="usb", csv=_tmp(), report=_tmp())
    raised = False
    try:
        rx.run(args, radio_factory=lambda: radio, gen_factory=lambda: gen,
               log=quiet)
    except rx.ToolError as exc:
        raised = "Transmit is ON" in str(exc)
    check(raised, "run must refuse when Transmit is ON")
    check("output on" not in gen.cmds, "generator never switched on when TX ON")
    check(gen.output_on is False, "generator output off after a refused run")


def test_normal_sweep_passes_and_leaves_gen_off():
    gen = MockTinySA()
    radio = MockRadio(gen)
    csv_path, rep_path = _tmp(), _tmp()
    args = make_args(freqs="14.074e6,145.5e6", modes="usb,fm",
                     csv=csv_path, report=rep_path, settle=0.0)
    code = rx.run(args, radio_factory=lambda: radio, gen_factory=lambda: gen,
                  log=quiet)
    check(code == 0, "all-PASS sweep returns 0, got %r" % code)
    check(gen.output_on is False, "generator left OFF at end")
    check("mode low output" in gen.cmds, "entered output mode")
    check("output off" in gen.cmds, "output switched off")
    text = open(rep_path).read()
    check("PASS" in text, "report names PASS")
    check("no receive holes" in text, "report says no holes")
    check("switched off at end: yes" in text, "report confirms gen off")
    rows = list(_read_csv(csv_path))
    check(len(rows) == 4, "2 freqs x 2 modes = 4 rows, got %d" % len(rows))
    check(all(r["verdict"] == "PASS" for r in rows), "every row PASS")


def test_dead_spot_fails():
    gen = MockTinySA()
    radio = MockRadio(gen, dead_hz=145_500_000)
    csv_path, rep_path = _tmp(), _tmp()
    args = make_args(freqs="14.074e6,145.5e6", modes="usb",
                     csv=csv_path, report=rep_path, settle=0.0)
    code = rx.run(args, radio_factory=lambda: radio, gen_factory=lambda: gen,
                  log=quiet)
    check(code == 1, "a receive hole returns 1, got %r" % code)
    rows = {r["freq_hz"]: r for r in _read_csv(csv_path)}
    check(rows["14074000"]["verdict"] == "PASS", "good freq PASS")
    check(rows["145500000"]["verdict"] == "FAIL", "dead freq FAIL")
    check(gen.output_on is False, "generator left OFF after a failing sweep")


def test_cellular_skipped():
    gen = MockTinySA()
    radio = MockRadio(gen)
    csv_path, rep_path = _tmp(), _tmp()
    # 835 MHz is in a cellular segment; it must be recorded skipped and never
    # generated, even though it is above the radio's receive range.
    args = make_args(freqs="145.5e6,835e6", modes="fm",
                     csv=csv_path, report=rep_path, settle=0.0)
    rx.run(args, radio_factory=lambda: radio, gen_factory=lambda: gen,
           log=quiet)
    rows = {r["freq_hz"]: r for r in _read_csv(csv_path)}
    check(rows["835000000"]["verdict"] == "SKIP", "cellular row SKIP")
    check(rows["835000000"]["skipped"] == "yes", "cellular marked skipped")
    # the generator was never told to tune to 835 MHz
    check(not any(c == "freq 835000000" for c in gen.cmds),
          "no carrier generated at 835 MHz")
    check(gen.output_on is False, "generator off at end")


def test_generator_off_even_on_error():
    gen = MockTinySA()
    # the radio raises while reading the S-meter at 145.5 MHz, AFTER the
    # generator has been switched on: the finally must still turn it off.
    radio = MockRadio(gen, raise_on_smeter_hz=145_500_000)
    args = make_args(freqs="145.5e6", modes="usb",
                     csv=_tmp(), report=_tmp(), settle=0.0)
    raised = False
    try:
        rx.run(args, radio_factory=lambda: radio, gen_factory=lambda: gen,
               log=quiet)
    except rx.ToolError:
        raised = True
    check(raised, "the injected error propagates")
    check(gen.output_on is False, "generator switched OFF despite the error")
    check("output off" in gen.cmds, "output off was sent in cleanup")


def test_no_skip_flag():
    args = rx.build_parser().parse_args(
        ["--radio", "x", "--tinysa", "y", "--no-skip-cellular"])
    rx.resolve_args(args)
    check(args.skip_segments == [], "--no-skip-cellular clears the segments")


# --- helpers --------------------------------------------------------------


_tmpfiles = []


def _tmp():
    fd, path = tempfile.mkstemp(suffix=".out")
    os.close(fd)
    _tmpfiles.append(path)
    return path


def _read_csv(path):
    import csv
    with open(path) as fh:
        return list(csv.DictReader(fh))


def main():
    for name, fn in sorted(globals().items()):
        if name.startswith("test_") and callable(fn):
            fn()
    for p in _tmpfiles:
        try:
            os.unlink(p)
        except OSError:
            pass
    if fails:
        print("%d FAILED" % fails)
        return 1
    print("all tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
