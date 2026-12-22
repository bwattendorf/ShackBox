#!/usr/bin/env python3
"""Talk to a tinySA (Basic or Ultra) spectrum analyser over its USB serial
port, take sweeps, and save a CSV and a PNG plot. For Bruce's bench session:
see docs/BENCH_TINYSA.md.

This tool talks ONLY to the tinySA. It never talks to the radio and never
transmits anything. Measuring a transmitter's signal means feeding the
radio's output (through a dummy load tap and an external attenuator) into
the tinySA; this program only reads the tinySA.

It uses the tinySA's publicly documented text console commands:
  sweep {start} {stop} [points]   set the sweep (Hz; points <=290 Basic,
                                   <=450 Ultra)
  rbw {auto|0.3..600}             set the resolution bandwidth (kHz)
  frequencies                     dump the frequencies of the last sweep (Hz)
  data 2                          dump the measured trace (dBm, one value a
                                   point)
  version                         firmware version string
Source: tinySA wiki, "USB Interface" and "Console commands",
https://tinysa.org/wiki/pmwiki.php?n=Main.USBInterface and
https://tinysa.org/wiki/pmwiki.php?n=TinySA4.ConsoleCommands (read
2026-12-22). The console prompt is "ch> ". See docs/PROVENANCE.md.

Documented absolute maximum input level, at 0 dB internal attenuation
(used by the input-overload guard):
  tinySA Basic  +10 dBm   (low input, tinysa.org Main.Specification)
  tinySA Ultra   +6 dBm   (tinysa.org TinySA4.Specification)
Both also document a short-term peak of +20 dBm with 30 dB internal
attenuation; the guard uses the conservative 0 dB figure because this tool
never sets internal attenuation.

Nothing here reverse-engineers or copies the tinySA firmware (which is
GPL): only its published text-command interface is used, from the wiki.

Examples:
  # plain sweep 0.1 to 30 MHz, 290 points, 10 kHz RBW
  tinysa_log.py -p /dev/ttyACM0 --start-hz 100000 --stop-hz 30000000 \
      --rbw 10 --csv sweep.csv --png sweep.png

  # harmonics of a 14.1 MHz carrier, 30 dB external pad added back
  tinysa_log.py -p /dev/ttyACM0 --carrier-hz 14100000 --atten-db 30 \
      --expect-dbm 33 --model ultra

  # opposite-sideband check for a USB tone 1500 Hz above 14.100 MHz
  tinysa_log.py -p /dev/ttyACM0 --carrier-hz 14100000 --sideband \
      --tone-hz 1500 --atten-db 30
"""

import argparse
import csv
import sys
import time

# Documented absolute maximum input level (dBm) at 0 dB internal
# attenuation, per the tinySA wiki specification pages.
MAX_INPUT_DBM = {"basic": 10.0, "ultra": 6.0}

# tinySA documented point limits for one sweep.
MAX_POINTS = {"basic": 290, "ultra": 450}

PROMPT = b"ch> "


class ToolError(Exception):
    """A problem the user should see as a message, not a traceback."""


class Overload(ToolError):
    """The planned input level would exceed the tinySA's documented maximum."""


# --- the serial link ------------------------------------------------------


class TinySALink:
    """Line-oriented console over a byte transport.

    The transport is any object with write(bytes), read(n)->bytes and an
    optional close(). pyserial's Serial fits; tests pass a fake.
    """

    def __init__(self, transport, timeout=5.0):
        self._t = transport
        self.timeout = timeout

    def _read_until_prompt(self):
        buf = bytearray()
        deadline = time.monotonic() + self.timeout
        while True:
            chunk = self._t.read(256)
            if chunk:
                buf.extend(chunk)
                if buf.rstrip().endswith(PROMPT.rstrip()):
                    return bytes(buf)
            elif time.monotonic() > deadline:
                raise ToolError(
                    "no answer from the tinySA (timeout); is the right "
                    "serial port selected and the device awake?"
                )

    def cmd(self, text):
        """Send one command, return the response body as text.

        The device echoes the command line and ends with the prompt; both
        are stripped. Returns everything in between.
        """
        self._t.write((text + "\r\n").encode("ascii"))
        raw = self._read_until_prompt()
        out = raw.decode("ascii", "replace")
        # Drop the trailing prompt.
        idx = out.rstrip().rfind("ch>")
        if idx >= 0:
            out = out[:idx]
        # Drop a leading echoed command line if the device echoed it.
        lines = out.split("\n")
        if lines and lines[0].strip() == text.strip():
            lines = lines[1:]
        return "\n".join(lines).strip()

    def close(self):
        close = getattr(self._t, "close", None)
        if callable(close):
            close()


def open_serial(port, baud=115200, timeout=0.5):
    """Open a real serial port (needs pyserial). Imported lazily so the
    tests and a plain --help run without pyserial installed."""
    try:
        import serial  # pyserial
    except ImportError as exc:
        raise ToolError(
            "pyserial is not installed; run `pip install pyserial` "
            "(or `pip install --break-system-packages pyserial`)"
        ) from exc
    try:
        return serial.Serial(port, baud, timeout=timeout)
    except Exception as exc:  # pyserial raises its own error types
        raise ToolError("could not open serial port %s: %s" % (port, exc)) from exc


# --- parsing device output ------------------------------------------------


def parse_ints(text):
    """Every whitespace-separated token that is a plain integer, as ints.

    tinySA `frequencies` prints integer Hz values (one a line, but this is
    robust to space- or newline-separation)."""
    out = []
    for tok in text.split():
        if tok.lstrip("+-").isdigit():
            out.append(int(tok))
    return out


def parse_floats(text):
    """Every whitespace-separated token that parses as a float with a
    decimal point, as floats. tinySA `data 2` prints dBm values like
    -23.000000000."""
    out = []
    for tok in text.split():
        if "." not in tok:
            continue
        try:
            out.append(float(tok))
        except ValueError:
            pass
    return out


# --- sweeping -------------------------------------------------------------


def do_sweep(link, start_hz, stop_hz, points, rbw):
    """Set rbw and sweep, then read the frequency and level arrays.

    Returns (freqs_hz, levels_dbm) of equal length. Raises ToolError on an
    empty or mismatched answer rather than returning junk."""
    if stop_hz <= start_hz:
        raise ToolError("stop frequency must be above start frequency")
    if points < 1:
        raise ToolError("points must be at least 1")
    if rbw is not None:
        link.cmd("rbw %s" % rbw)
    link.cmd("sweep %d %d %d" % (int(start_hz), int(stop_hz), int(points)))
    freqs = parse_ints(link.cmd("frequencies"))
    levels = parse_floats(link.cmd("data 2"))
    if not freqs or not levels:
        raise ToolError(
            "the tinySA returned no sweep data "
            "(%d frequencies, %d levels)" % (len(freqs), len(levels))
        )
    n = min(len(freqs), len(levels))
    return freqs[:n], levels[:n]


# --- markers --------------------------------------------------------------


def peak_in_window(freqs, levels, target_hz, window_hz):
    """Highest level within +-window_hz of target_hz.

    Returns (freq_hz, level_dbm), or None if no sample falls in the window.
    """
    best = None
    for f, lvl in zip(freqs, levels):
        if abs(f - target_hz) <= window_hz:
            if best is None or lvl > best[1]:
                best = (f, lvl)
    return best


def marker_report(freqs, levels, target_hz, window_hz, ref_dbm, atten_db):
    """A dict describing one marker, or None if it fell outside the sweep.

    level_dbm is the raw tinySA reading; src_dbm adds the external
    attenuator back; dbc is relative to ref_dbm (also a raw reading, so the
    attenuator cancels)."""
    hit = peak_in_window(freqs, levels, target_hz, window_hz)
    if hit is None:
        return None
    f, lvl = hit
    rep = {
        "target_hz": target_hz,
        "peak_hz": f,
        "level_dbm": lvl,
        "src_dbm": lvl + atten_db,
    }
    if ref_dbm is not None:
        rep["dbc"] = lvl - ref_dbm
    return rep


# --- the input-overload guard ---------------------------------------------


def overload_check(expect_dbm, atten_db, model):
    """Refuse a setup whose level at the tinySA input would exceed the
    documented maximum. Returns (level_at_input_dbm, max_input_dbm)."""
    if model not in MAX_INPUT_DBM:
        raise ToolError("unknown model %r (use basic or ultra)" % model)
    max_in = MAX_INPUT_DBM[model]
    at_input = expect_dbm - atten_db
    if at_input > max_in:
        raise Overload(
            "expected %.1f dBm at the tinySA input (%.1f dBm source - "
            "%.1f dB pad) exceeds the documented maximum %.1f dBm for the "
            "%s; add more external attenuation or lower the source."
            % (at_input, expect_dbm, atten_db, max_in, model)
        )
    return at_input, max_in


# --- output: CSV and PNG --------------------------------------------------


def write_csv(path, freqs, levels, atten_db):
    with open(path, "w", newline="") as fh:
        w = csv.writer(fh)
        w.writerow(["freq_hz", "level_dbm_at_tinysa", "level_dbm_source"])
        for f, lvl in zip(freqs, levels):
            w.writerow(["%d" % f, "%.3f" % lvl, "%.3f" % (lvl + atten_db)])


def write_png(path, freqs, levels, atten_db, markers, title):
    """Plot the source-referred sweep (reading + external pad) with any
    markers. Uses matplotlib's Agg backend (no display)."""
    try:
        import matplotlib

        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
    except ImportError as exc:
        raise ToolError(
            "matplotlib is not installed; run with --no-png or install it"
        ) from exc
    mhz = [f / 1e6 for f in freqs]
    src = [lvl + atten_db for lvl in levels]
    fig, ax = plt.subplots(figsize=(10, 5))
    ax.plot(mhz, src, lw=0.8, color="#1f77b4")
    ax.set_xlabel("Frequency (MHz)")
    ylab = "Level (dBm)"
    if atten_db:
        ylab += " referred to source (+%.1f dB pad added back)" % atten_db
    ax.set_ylabel(ylab)
    ax.set_title(title)
    ax.grid(True, which="both", lw=0.3, alpha=0.5)
    for m in markers:
        x = m["peak_hz"] / 1e6
        y = m["src_dbm"]
        ax.axvline(x, color="#d62728", lw=0.5, alpha=0.6)
        label = m["name"]
        if "dbc" in m:
            label += " %.1f dBc" % m["dbc"]
        ax.annotate(
            label,
            xy=(x, y),
            xytext=(0, 6),
            textcoords="offset points",
            fontsize=7,
            rotation=90,
            va="bottom",
            ha="center",
        )
    fig.tight_layout()
    fig.savefig(path, dpi=120)
    plt.close(fig)


# --- argument handling and the measurement plan ---------------------------


def default_window_hz(rbw, points, start_hz, stop_hz):
    """A sensible marker search window: a few RBW widths, but at least a
    couple of sweep bins so a marker always catches a sample."""
    bin_hz = (stop_hz - start_hz) / max(points - 1, 1)
    rbw_hz = 0.0
    if rbw not in (None, "auto"):
        try:
            rbw_hz = float(rbw) * 1000.0
        except ValueError:
            rbw_hz = 0.0
    return max(3.0 * rbw_hz, 2.0 * bin_hz, 1.0)


def plan_range(args):
    """Work out the sweep start/stop from the explicit range or the
    carrier/sideband markers."""
    if args.start_hz is not None and args.stop_hz is not None:
        return float(args.start_hz), float(args.stop_hz)
    if args.start_hz is not None or args.stop_hz is not None:
        raise ToolError("give both --start-hz and --stop-hz, or neither")
    if args.sideband:
        if args.carrier_hz is None:
            raise ToolError("--sideband needs --carrier-hz (the dial frequency)")
        # Narrow span so the +-tone tones resolve.
        span = max(args.tone_hz * 4.0, 2000.0)
        return args.carrier_hz - span, args.carrier_hz + span
    if args.carrier_hz is not None:
        # Cover the fundamental through the 5th harmonic with 10 % margin.
        lo = args.carrier_hz * 0.9
        hi = args.carrier_hz * 5.0 * 1.1
        return lo, hi
    raise ToolError(
        "nothing to sweep: give --start-hz/--stop-hz, or --carrier-hz"
    )


def build_parser():
    p = argparse.ArgumentParser(
        description="tinySA bench logger (sweeps, CSV, PNG, dBc markers)"
    )
    p.add_argument("-p", "--port", help="serial port, e.g. /dev/ttyACM0 or COM5")
    p.add_argument("--model", choices=sorted(MAX_INPUT_DBM), default="ultra",
                   help="tinySA model for the overload guard (default ultra, "
                        "the stricter +6 dBm limit)")
    p.add_argument("--start-hz", type=float, help="sweep start frequency (Hz)")
    p.add_argument("--stop-hz", type=float, help="sweep stop frequency (Hz)")
    p.add_argument("--rbw", default="auto",
                   help="resolution bandwidth in kHz, or auto (default auto)")
    p.add_argument("--points", type=int, default=290,
                   help="sweep points (default 290; <=290 Basic, <=450 Ultra)")
    p.add_argument("--atten-db", type=float, default=0.0,
                   help="external attenuator loss in dB, added back to reported "
                        "levels (default 0)")
    p.add_argument("--carrier-hz", type=float,
                   help="mark this carrier and its 2nd..5th harmonics in dBc")
    p.add_argument("--sideband", action="store_true",
                   help="with --carrier-hz f, report the opposite sideband at "
                        "f-tone relative to the wanted tone at f+tone, in dBc")
    p.add_argument("--tone-hz", type=float, default=1500.0,
                   help="audio tone offset for --sideband (default 1500)")
    p.add_argument("--expect-dbm", type=float,
                   help="expected source level (before the external pad) for "
                        "the input-overload guard")
    p.add_argument("--marker-window-hz", type=float,
                   help="half-width of the marker peak search (default auto)")
    p.add_argument("--csv", default="tinysa.csv", help="CSV output path")
    p.add_argument("--png", default="tinysa.png", help="PNG plot output path")
    p.add_argument("--no-png", action="store_true", help="skip the PNG plot")
    p.add_argument("--timeout", type=float, default=5.0,
                   help="seconds to wait for each console answer (default 5)")
    return p


def collect_markers(args, freqs, levels, window_hz):
    """Build the marker list (carrier + harmonics and/or sideband)."""
    markers = []
    if args.carrier_hz is None:
        return markers
    fund = marker_report(freqs, levels, args.carrier_hz, window_hz, None,
                         args.atten_db)
    if fund is None:
        raise ToolError(
            "the carrier at %.6f MHz is outside the swept range"
            % (args.carrier_hz / 1e6)
        )
    ref = fund["level_dbm"]
    if args.sideband:
        wanted_hz = args.carrier_hz + args.tone_hz
        image_hz = args.carrier_hz - args.tone_hz
        wanted = marker_report(freqs, levels, wanted_hz, window_hz, None,
                              args.atten_db)
        if wanted is None:
            raise ToolError("the wanted tone is outside the swept range")
        image = marker_report(freqs, levels, image_hz, window_hz,
                             wanted["level_dbm"], args.atten_db)
        if image is None:
            raise ToolError("the opposite sideband is outside the swept range")
        wanted["name"] = "wanted f+%g" % args.tone_hz
        image["name"] = "image f-%g" % args.tone_hz
        markers.append(wanted)
        markers.append(image)
    else:
        fund["dbc"] = 0.0
        fund["name"] = "carrier"
        markers.append(fund)
        for n in range(2, 6):
            h = marker_report(freqs, levels, args.carrier_hz * n, window_hz,
                             ref, args.atten_db)
            if h is None:
                continue  # harmonic above the swept range: just omit it
            h["name"] = "%dx" % n
            markers.append(h)
    return markers


def print_markers(markers):
    for m in markers:
        line = "  %-12s %12.3f MHz  %8.2f dBm" % (
            m["name"], m["peak_hz"] / 1e6, m["src_dbm"])
        if "dbc" in m:
            line += "  %8.2f dBc" % m["dbc"]
        print(line)


def run(args, link_factory=open_serial):
    """Do the work. link_factory(port) returns a byte transport; the tests
    pass a fake so no real port is needed."""
    if args.atten_db < 0:
        raise ToolError("--atten-db cannot be negative")
    if args.points > MAX_POINTS[args.model]:
        raise ToolError(
            "points %d exceeds the %s limit of %d"
            % (args.points, args.model, MAX_POINTS[args.model])
        )

    # Overload guard runs from the numbers alone, before any port is opened.
    if args.expect_dbm is not None:
        at_input, max_in = overload_check(args.expect_dbm, args.atten_db,
                                          args.model)
        print("overload guard: %.1f dBm at the tinySA input (max %.1f dBm, "
              "%s): ok" % (at_input, max_in, args.model))
    else:
        print("overload guard: no --expect-dbm given, setup NOT checked; make "
              "sure the level at the tinySA input stays below %.1f dBm (%s)"
              % (MAX_INPUT_DBM[args.model], args.model))

    start_hz, stop_hz = plan_range(args)

    if not args.port:
        raise ToolError("no --port given; nothing to talk to")

    transport = link_factory(args.port)
    link = TinySALink(transport, timeout=args.timeout)
    try:
        ver = link.cmd("version")
        if ver:
            print("tinySA version: %s" % ver.splitlines()[0])
        freqs, levels = do_sweep(link, start_hz, stop_hz, args.points,
                                 None if args.rbw == "auto" else args.rbw)
    finally:
        link.close()

    window_hz = args.marker_window_hz
    if window_hz is None:
        window_hz = default_window_hz(args.rbw, len(freqs), start_hz, stop_hz)

    markers = collect_markers(args, freqs, levels, window_hz)

    write_csv(args.csv, freqs, levels, args.atten_db)
    print("wrote %s (%d points)" % (args.csv, len(freqs)))
    if not args.no_png:
        title = "tinySA sweep %.3f-%.3f MHz" % (start_hz / 1e6, stop_hz / 1e6)
        write_png(args.png, freqs, levels, args.atten_db, markers, title)
        print("wrote %s" % args.png)
    if markers:
        print("markers:")
        print_markers(markers)


def main(argv=None):
    args = build_parser().parse_args(argv)
    try:
        run(args)
    except ToolError as exc:
        print("error: %s" % exc, file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
