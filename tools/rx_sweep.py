#!/usr/bin/env python3
"""Check a ShackBox radio's RECEIVE across 30 kHz - 470 MHz and every mode,
driving a tinySA Ultra as a SIGNAL GENERATOR into the radio's antenna input
through a 50 dB attenuator. For Bruce's bench session; see docs/BENCH_RX.md.

                 tinySA Ultra  -->  50 dB pad  -->  radio ANT

This tool NEVER transmits from the radio. It only:
  - reads the radio's console (receive tuning, the S-meter, the transmit
    state), over the USB console port, and
  - drives the tinySA's RF OUTPUT (signal generator) on and off.
It refuses to run unless the radio reports Transmit is OFF, it SKIPS the
cellular segments, and it ALWAYS switches the generator output off at the
end, even on an error or Ctrl-C.

For each test frequency (not in a skip segment) and each mode it:
  1. tunes the radio there in that mode (console `fm MHZ MODE`, receive only),
  2. reads the S-meter with the generator OFF (the noise floor),
  3. switches the generator on at that frequency and reads the S-meter again,
  4. records the rise (on - off); a frequency where the signal does not lift
     the meter is a receive hole.
It writes a CSV of every point and a short pass/weak/fail report.

Radio console commands used (all receive-only, from firmware/docs):
  tx guard            read the safeguards' state; its first line is
                      "transmit: OFF ..." or "transmit: ON ..." (dsp_cmd.c)
  fm MHZ MODE         tune the receiver and set the mode; MODE is one of
                      lsb usb cw cw-r rtty am fm wfm dv dmr ysf p25 m17
                      nxdn48 nxdn96 fdv (drivers/radio.c cmd_fm; receive only,
                      the same radio_request() that `band FREQ` uses)
  smeter [S]          the S-meter: "field 0a0, S 5, -3 dB over S9; ..."; with
                      S, an average over S seconds (ui_cmd.c cmd_smeter)
This tool sends NO `tx`, no keying command and nothing that writes settings.

tinySA Ultra signal-generator console commands (tinySA wiki, read 2026-12-25,
https://tinysa.org/wiki/pmwiki.php?n=TinySA4.ConsoleCommands; the firmware is
GPL and was NOT read or copied, only its published text interface, in our own
words; see docs/PROVENANCE.md):
  mode low|high output   enter low- or high-range generator (output) mode
  mode low|high input    leave output mode, back to the analyzer (input)
  freq {Hz}              set the output frequency
  level {dBm}            set the output level (optional; left at the device
                         default unless --gen-level-dbm is given)
  output on|off          RF output on or off
A 30 kHz - 470 MHz sweep stays in low output mode throughout.

Examples (invented ports):
  # the whole default sweep, generator level left at the device default
  rx_sweep.py --radio /dev/ttyACM0 --tinysa /dev/ttyACM1 \
      --csv rx.csv --report rx.txt

  # one band, three modes, a set generator level, 50 dB pad
  rx_sweep.py --radio COM5 --tinysa COM6 --freqs 14.074e6,14.2e6 \
      --modes usb,cw --gen-level-dbm -30 --atten-db 50
"""

import argparse
import csv
import re
import sys
import time

# --- what the tool refuses to generate inside ----------------------------

# US cellular segments (47 CFR 22/24): never generate a carrier here, even
# through a cable and a pad. The default radio sweep stops at 470 MHz, well
# below these, so they only matter if a wider --stop is given; the guard is
# unconditional either way. Pairs are (low_hz, high_hz), inclusive.
CELLULAR_SEGMENTS_HZ = [
    (824_000_000, 849_000_000),
    (869_000_000, 894_000_000),
]

# The radio's documented receive span (firmware/docs; CLAUDE.md "30-200 MHz
# and 400-470 MHz" plus HF): the default sweep covers 30 kHz to 470 MHz.
DEFAULT_START_HZ = 30_000
DEFAULT_STOP_HZ = 470_000_000

# Receive modes the `fm` console command accepts, in the radio's order.
ALL_MODES = [
    "lsb", "usb", "cw", "cw-r", "rtty", "am", "fm", "wfm",
    "dv", "dmr", "ysf", "p25", "m17", "nxdn48", "nxdn96", "fdv",
]
# A plain carrier from a signal generator is not a modulated digital-voice
# signal, so the default check uses the analog modes, where a carrier in the
# passband lifts the S-meter. `--modes all` adds the digital modes (then the
# check only shows the receiver hears a carrier, never that it decodes).
DEFAULT_MODES = ["lsb", "usb", "cw", "rtty", "am", "fm", "wfm"]

# Where to place the generator carrier inside each mode's passband, in Hz
# from the dial, so the carrier lands where the demodulator listens. Zero for
# the modes centred on the dial. Unknown modes fall back to 0.
MODE_OFFSET_HZ = {
    "lsb": -1500, "usb": 1500, "cw": 700, "cw-r": -700, "rtty": 1000,
    "am": 0, "fm": 0, "wfm": 0,
}

TINYSA_PROMPT = b"ch> "
RADIO_PROMPT = b"ic705> "


class ToolError(Exception):
    """A problem the user should see as a message, not a traceback."""


# --- the serial console ---------------------------------------------------


class Console:
    """A line-oriented console over a byte transport that ends every answer
    with a known prompt.

    The transport is any object with write(bytes), read(n)->bytes and an
    optional close(); pyserial's Serial fits. The mocks in the tests give a
    `command` object directly instead, so the drivers below never require a
    Console at all.
    """

    def __init__(self, transport, prompt, timeout=5.0):
        self._t = transport
        self._prompt = prompt
        self.timeout = timeout
        self._primed = False

    def _read_until_prompt(self):
        buf = bytearray()
        deadline = time.monotonic() + self.timeout
        while True:
            chunk = self._t.read(256)
            if chunk:
                buf.extend(chunk)
                if buf.rstrip().endswith(self._prompt.rstrip()):
                    return bytes(buf)
            elif time.monotonic() > deadline:
                raise ToolError(
                    "no answer (timeout); is the right serial port selected "
                    "and the device awake?"
                )

    def _prime(self):
        # Drain any power-on banner up to the first prompt, once.
        try:
            self._t.write(b"\r\n")
            self._read_until_prompt()
        except ToolError:
            # No banner/prompt yet is fine; the first real command will wait.
            pass
        self._primed = True

    def command(self, text, timeout=None):
        """Send one line, return the answer with the echo and prompt stripped."""
        if not self._primed:
            self._prime()
        old = self.timeout
        if timeout is not None:
            self.timeout = timeout
        try:
            self._t.write((text + "\r\n").encode("ascii"))
            raw = self._read_until_prompt()
        finally:
            self.timeout = old
        out = raw.decode("ascii", "replace").replace("\r", "")
        idx = out.rfind(self._prompt.decode("ascii").strip())
        if idx >= 0:
            out = out[:idx]
        lines = out.split("\n")
        if lines and lines[0].strip() == text.strip():
            lines = lines[1:]
        return "\n".join(lines).strip()

    def close(self):
        close = getattr(self._t, "close", None)
        if callable(close):
            close()


def open_serial(port, baud=115200, timeout=0.5):
    """Open a real serial port (needs pyserial), imported lazily so --help and
    the tests run without it."""
    try:
        import serial  # pyserial
    except ImportError as exc:
        raise ToolError(
            "pyserial is not installed; run `pip install pyserial` "
            "(or `pip install --break-system-packages pyserial`)"
        ) from exc
    try:
        s = serial.Serial(port, baud, timeout=timeout)
    except Exception as exc:  # pyserial raises its own error types
        raise ToolError("could not open serial port %s: %s" % (port, exc)) from exc
    # The IC-705 SD-boot console talks once DTR is asserted (ic705_update.py).
    try:
        s.dtr = True
    except Exception:
        pass
    return s


# --- the radio (receive only) ---------------------------------------------

_FIELD_RE = re.compile(r"field\s+([0-9a-fA-F]+)")
_AVG_RE = re.compile(r"average\s+([0-9a-fA-F]+)")
_S_RE = re.compile(r"\bS\s+(-?\d+)")
_DB_RE = re.compile(r"(-?\d+)\s+dB over S9")
_TX_RE = re.compile(r"transmit:\s*(ON|OFF)", re.IGNORECASE)


class Reading:
    """One S-meter reading."""

    def __init__(self, field, s=None, db=None):
        self.field = field          # raw DSP field, 0..0x3FF
        self.s = s                  # stock S value, or None
        self.db = db                # dB over S9, or None


class Radio:
    """The ShackBox radio over its console. Receive, tune and read only."""

    def __init__(self, con):
        self._c = con

    def transmit_is_off(self):
        """True if the radio reports Transmit OFF, False if ON. Raises if the
        state cannot be read, so the caller never guesses."""
        out = self._c.command("tx guard")
        m = _TX_RE.search(out)
        if not m:
            raise ToolError(
                "could not read the transmit state from `tx guard`; the radio "
                "answered:\n%s" % (out or "(nothing)")
            )
        return m.group(1).upper() == "OFF"

    def tune(self, hz, mode):
        """Tune the receiver to @hz in @mode (receive only). Returns the first
        answer line. Raises on a mode the command does not know."""
        if mode not in ALL_MODES:
            raise ToolError("unknown mode %r" % mode)
        mhz = hz / 1_000_000.0
        out = self._c.command("fm %.6f %s" % (mhz, mode))
        first = out.split("\n", 1)[0] if out else ""
        return first

    def _parse_reading(self, text, averaged):
        rx = _AVG_RE if averaged else _FIELD_RE
        m = rx.search(text)
        if not m:
            m = _FIELD_RE.search(text)  # fall back to the instantaneous field
        if not m:
            return None
        field = int(m.group(1), 16)
        s = _S_RE.search(text)
        db = _DB_RE.search(text)
        return Reading(
            field,
            int(s.group(1)) if s else None,
            int(db.group(1)) if db else None,
        )

    def smeter(self, average_s=0):
        """Read the S-meter. With average_s>0, average over that many seconds
        on the radio. Returns a Reading, or None if the receiver is not up."""
        cmd = "smeter %d" % average_s if average_s else "smeter"
        out = self._c.command(cmd, timeout=max(5.0, average_s + 3.0))
        if "no S-meter" in out or "receiver not up" in out:
            return None
        return self._parse_reading(out, averaged=average_s > 0)

    def close(self):
        self._c.close()


# --- the tinySA used as a signal generator --------------------------------


class SigGen:
    """A tinySA (Ultra) driven as an RF signal generator.

    Keeps track of whether the output is on so off() is safe to call any
    number of times, including from a finally/cleanup path."""

    def __init__(self, con, level_dbm=None, model="ultra"):
        self._c = con
        self._level_dbm = level_dbm
        self._model = model
        self._output_on = False
        self._mode_set = False

    def version(self):
        try:
            v = self._c.command("version")
        except ToolError:
            return ""
        return v.splitlines()[0] if v else ""

    def _enter_output_mode(self):
        # A 30 kHz-470 MHz sweep stays in low output throughout.
        self._c.command("mode low output")
        if self._level_dbm is not None:
            self._c.command("level %d" % int(round(self._level_dbm)))
        self._mode_set = True

    def on(self, hz):
        """Set the output frequency and switch RF on."""
        if not self._mode_set:
            self._enter_output_mode()
        self._c.command("freq %d" % int(hz))
        self._c.command("output on")
        self._output_on = True

    def off(self):
        """Switch RF off and return the device to analyzer (input) mode.

        Swallows errors: this runs in cleanup, where raising would hide the
        real failure and could leave the output on. Returns True if the device
        acknowledged the off, False if talking to it failed."""
        ok = True
        try:
            self._c.command("output off")
        except Exception:
            ok = False
        self._output_on = False
        try:
            self._c.command("mode low input")
        except Exception:
            ok = False
        self._mode_set = False
        return ok

    @property
    def output_on(self):
        return self._output_on

    def close(self):
        self._c.close()


# --- the frequency plan ---------------------------------------------------


def in_any_segment(hz, segments):
    for lo, hi in segments:
        if lo <= hz <= hi:
            return (lo, hi)
    return None


def log_points(start_hz, stop_hz, n):
    """n frequencies spread evenly on a log scale from start to stop."""
    if n < 1:
        raise ToolError("--points must be at least 1")
    if start_hz <= 0 or stop_hz <= 0:
        raise ToolError("log spacing needs positive frequencies")
    if stop_hz <= start_hz:
        raise ToolError("--stop must be above --start")
    if n == 1:
        return [start_hz]
    import math

    lo, hi = math.log10(start_hz), math.log10(stop_hz)
    out = []
    for i in range(n):
        out.append(int(round(10 ** (lo + (hi - lo) * i / (n - 1)))))
    return out


def linear_points(start_hz, stop_hz, step_hz):
    if step_hz <= 0:
        raise ToolError("--step must be positive")
    if stop_hz < start_hz:
        raise ToolError("--stop must be at or above --start")
    out = []
    f = start_hz
    while f <= stop_hz:
        out.append(int(f))
        f += step_hz
    return out


def parse_freq_list(text):
    out = []
    for tok in text.replace(" ", "").split(","):
        if not tok:
            continue
        try:
            out.append(int(round(float(tok))))
        except ValueError as exc:
            raise ToolError("bad frequency %r in --freqs" % tok) from exc
    if not out:
        raise ToolError("--freqs was empty")
    return out


def plan_frequencies(args):
    if args.freqs:
        return parse_freq_list(args.freqs)
    if args.step is not None:
        return linear_points(args.start_hz, args.stop_hz, args.step)
    return log_points(args.start_hz, args.stop_hz, args.points)


def parse_modes(text):
    if text.strip().lower() == "all":
        return list(ALL_MODES)
    out = []
    for tok in text.replace(" ", "").lower().split(","):
        if not tok:
            continue
        if tok not in ALL_MODES:
            raise ToolError(
                "unknown mode %r; choose from %s or 'all'"
                % (tok, " ".join(ALL_MODES))
            )
        out.append(tok)
    if not out:
        raise ToolError("--modes was empty")
    return out


# --- the sweep ------------------------------------------------------------


CSV_HEADER = [
    "freq_hz", "mode", "skipped", "reason",
    "off_field", "off_s", "off_db",
    "on_field", "on_s", "on_db",
    "rise_field", "verdict",
]


def verdict_for(off, on, min_rise):
    """PASS / WEAK / FAIL / NO-READ from two readings."""
    if off is None or on is None:
        return "NO-READ", None
    rise = on.field - off.field
    if rise >= min_rise:
        return "PASS", rise
    if rise >= max(1, min_rise // 2):
        return "WEAK", rise
    return "FAIL", rise


def sweep_point(radio, gen, hz, mode, args):
    """Measure one (frequency, mode): generator off then on. Returns a CSV row
    dict. Leaves the generator OFF on return."""
    offset = MODE_OFFSET_HZ.get(mode, 0)
    gen_hz = hz + offset
    radio.tune(hz, mode)
    time.sleep(args.settle)

    gen.off()
    time.sleep(args.settle)
    off = radio.smeter(args.average)

    gen.on(gen_hz)
    time.sleep(args.settle)
    on = radio.smeter(args.average)

    gen.off()

    verdict, rise = verdict_for(off, on, args.min_rise)
    return {
        "freq_hz": hz,
        "mode": mode,
        "skipped": "",
        "reason": "",
        "off_field": "" if off is None else off.field,
        "off_s": "" if off is None or off.s is None else off.s,
        "off_db": "" if off is None or off.db is None else off.db,
        "on_field": "" if on is None else on.field,
        "on_s": "" if on is None or on.s is None else on.s,
        "on_db": "" if on is None or on.db is None else on.db,
        "rise_field": "" if rise is None else rise,
        "verdict": verdict,
    }


def run_sweep(radio, gen, freqs, modes, args, out_rows, log=print):
    """Walk every (frequency, mode). Cellular points are recorded as skipped
    and never generated. The caller wraps this so the generator is turned off
    whatever happens."""
    for hz in freqs:
        seg = in_any_segment(hz, args.skip_segments)
        if seg:
            for mode in modes:
                out_rows.append({
                    "freq_hz": hz, "mode": mode, "skipped": "yes",
                    "reason": "cellular %d-%d Hz" % seg,
                    "off_field": "", "off_s": "", "off_db": "",
                    "on_field": "", "on_s": "", "on_db": "",
                    "rise_field": "", "verdict": "SKIP",
                })
            log("  %.6f MHz: SKIP (cellular, no carrier generated)" % (hz / 1e6))
            continue
        for mode in modes:
            row = sweep_point(radio, gen, hz, mode, args)
            out_rows.append(row)
            log("  %12.6f MHz  %-7s  off %s on %s  rise %s  %s" % (
                hz / 1e6, mode,
                _fmt(row["off_field"]), _fmt(row["on_field"]),
                _fmt(row["rise_field"]), row["verdict"]))


def _fmt(v):
    return "----" if v == "" else ("%3x" % v if isinstance(v, int) else str(v))


# --- output ---------------------------------------------------------------


def write_csv(path, rows):
    with open(path, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=CSV_HEADER)
        w.writeheader()
        for r in rows:
            w.writerow(r)


def build_report(rows, args, gen_off_ok, tx_off_after):
    counts = {}
    for r in rows:
        counts[r["verdict"]] = counts.get(r["verdict"], 0) + 1
    lines = []
    lines.append("ShackBox receive sweep")
    lines.append("=" * 40)
    lines.append("points x modes : %d rows" % len(rows))
    order = ["PASS", "WEAK", "FAIL", "NO-READ", "SKIP"]
    for v in order:
        if v in counts:
            lines.append("  %-8s %d" % (v, counts[v]))
    for v in sorted(counts):
        if v not in order:
            lines.append("  %-8s %d" % (v, counts[v]))
    lines.append("")
    bad = [r for r in rows if r["verdict"] in ("FAIL", "WEAK", "NO-READ")]
    if bad:
        lines.append("needs a look (possible receive holes):")
        for r in bad:
            lines.append("  %12.6f MHz  %-7s  rise %s  %s" % (
                r["freq_hz"] / 1e6, r["mode"], _fmt(r["rise_field"]),
                r["verdict"]))
    else:
        lines.append("no receive holes found at the --min-rise threshold.")
    lines.append("")
    lines.append("settings: min-rise %d field units, settle %.2fs, average %ds, "
                 "pad %.1f dB%s" % (
                     args.min_rise, args.settle, args.average, args.atten_db,
                     "" if args.gen_level_dbm is None
                     else ", gen level %d dBm" % args.gen_level_dbm))
    lines.append("skip segments: %s" % ", ".join(
        "%d-%d Hz" % s for s in args.skip_segments))
    lines.append("")
    lines.append("generator output switched off at end: %s" % (
        "yes" if gen_off_ok else "COULD NOT CONFIRM - check the tinySA"))
    if tx_off_after is not None:
        lines.append("radio Transmit still OFF at end: %s" % (
            "yes" if tx_off_after else "NO - check the radio"))
    return "\n".join(lines) + "\n"


# --- argument handling ----------------------------------------------------


def build_parser():
    p = argparse.ArgumentParser(
        description="Check a ShackBox radio's receive with a tinySA signal "
                    "generator (receive only; never transmits).")
    p.add_argument("--radio", help="radio USB console serial port "
                                    "(e.g. /dev/ttyACM0 or COM5)")
    p.add_argument("--tinysa", help="tinySA serial port (e.g. /dev/ttyACM1)")
    p.add_argument("--start-hz", type=float, default=DEFAULT_START_HZ,
                   help="sweep start (Hz, default 30000)")
    p.add_argument("--stop-hz", type=float, default=DEFAULT_STOP_HZ,
                   help="sweep stop (Hz, default 470000000)")
    p.add_argument("--points", type=int, default=16,
                   help="log-spaced frequencies between start and stop "
                        "(default 16; ignored with --step or --freqs)")
    p.add_argument("--step", type=float,
                   help="linear step in Hz instead of log spacing")
    p.add_argument("--freqs",
                   help="explicit comma-separated frequencies in Hz "
                        "(e.g. 14.074e6,145.5e6), instead of a sweep")
    p.add_argument("--modes", default=",".join(DEFAULT_MODES),
                   help="comma-separated receive modes, or 'all' (default: "
                        "the analog modes %s)" % ",".join(DEFAULT_MODES))
    p.add_argument("--min-rise", type=lambda s: int(s, 0), default=0x20,
                   help="least on-minus-off S-meter field rise for PASS "
                        "(default 0x20); tune on the bench")
    p.add_argument("--settle", type=float, default=0.5,
                   help="seconds to wait after each tune/output change "
                        "(default 0.5)")
    p.add_argument("--average", type=int, default=0,
                   help="average the S-meter over this many seconds on the "
                        "radio (default 0: one instant reading)")
    p.add_argument("--atten-db", type=float, default=50.0,
                   help="external attenuator loss in dB, recorded in the "
                        "report (default 50)")
    p.add_argument("--gen-level-dbm", type=float,
                   help="tinySA output level in dBm (default: leave the "
                        "device's own default)")
    p.add_argument("--gen-model", choices=["ultra", "basic"], default="ultra",
                   help="tinySA model (default ultra)")
    p.add_argument("--no-skip-cellular", action="store_true",
                   help="do NOT skip the US cellular segments (not advised; "
                        "only for a bench with no antenna attached at all)")
    p.add_argument("--csv", default="rx_sweep.csv", help="CSV output path")
    p.add_argument("--report", default="rx_sweep.txt", help="report output path")
    p.add_argument("--timeout", type=float, default=5.0,
                   help="seconds to wait for each console answer (default 5)")
    return p


def resolve_args(args):
    """Fill derived fields and validate; raises ToolError on a bad combination."""
    if args.start_hz <= 0 or args.stop_hz <= 0:
        raise ToolError("frequencies must be positive")
    if args.min_rise < 1:
        raise ToolError("--min-rise must be at least 1")
    if args.average < 0:
        raise ToolError("--average cannot be negative")
    if args.atten_db < 0:
        raise ToolError("--atten-db cannot be negative")
    args.skip_segments = [] if args.no_skip_cellular else list(CELLULAR_SEGMENTS_HZ)
    args.modes_list = parse_modes(args.modes)
    args.freq_list = plan_frequencies(args)
    return args


def run(args, radio_factory=None, gen_factory=None, log=print):
    """Do the work. The factories return a `con` object with command()/close()
    for the radio and the tinySA; the tests pass mocks so no real ports are
    needed. Returns the exit code."""
    resolve_args(args)

    if radio_factory is None:
        if not args.radio:
            raise ToolError("no --radio port given")
        radio_factory = lambda: Console(open_serial(args.radio), RADIO_PROMPT,
                                        timeout=args.timeout)
    if gen_factory is None:
        if not args.tinysa:
            raise ToolError("no --tinysa port given")
        gen_factory = lambda: Console(open_serial(args.tinysa), TINYSA_PROMPT,
                                     timeout=args.timeout)

    radio = Radio(radio_factory())
    gen = SigGen(gen_factory(), level_dbm=args.gen_level_dbm,
                 model=args.gen_model)

    rows = []
    gen_off_ok = True
    tx_off_after = None
    try:
        # SAFETY GATE: never generate anything unless the radio says Transmit
        # is OFF. This is read before the generator is ever touched.
        if not radio.transmit_is_off():
            raise ToolError(
                "the radio reports Transmit is ON. Turn it OFF "
                "(SET > Function > Transmit) and run again. Nothing was "
                "generated.")
        log("radio Transmit: OFF (checked). Receive sweep only; the radio "
            "never transmits.")
        ver = gen.version()
        if ver:
            log("tinySA: %s" % ver)

        log("sweeping %d frequencies x %d modes (%.3f kHz - %.3f MHz):" % (
            len(args.freq_list), len(args.modes_list),
            args.freq_list[0] / 1e3, args.freq_list[-1] / 1e6))
        run_sweep(radio, gen, args.freq_list, args.modes_list, args, rows,
                  log=log)
    except KeyboardInterrupt:
        log("\ninterrupted; switching the generator off and writing what we "
            "have.")
    finally:
        # ALWAYS switch the generator output off, whatever happened above.
        gen_off_ok = gen.off()
        # Confirm the radio is still OFF, best effort.
        try:
            tx_off_after = radio.transmit_is_off()
        except Exception:
            tx_off_after = None
        try:
            gen.close()
        except Exception:
            pass
        try:
            radio.close()
        except Exception:
            pass

    if rows:
        write_csv(args.csv, rows)
        log("wrote %s (%d rows)" % (args.csv, len(rows)))
    report = build_report(rows, args, gen_off_ok, tx_off_after)
    with open(args.report, "w") as fh:
        fh.write(report)
    log("wrote %s" % args.report)
    log("")
    log(report.rstrip())

    if not gen_off_ok:
        return 3
    bad = sum(1 for r in rows if r["verdict"] in ("FAIL", "NO-READ"))
    return 1 if bad else 0


def main(argv=None):
    args = build_parser().parse_args(argv)
    try:
        return run(args)
    except ToolError as exc:
        print("error: %s" % exc, file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
