# Bench spectrum checks with a tinySA

`tools/tinysa_log.py` drives a **tinySA** (Basic or Ultra) over its USB
serial port to log sweeps and read harmonic, spur and opposite-sideband
levels in dBc, for the transmit bench checks (harmonics and spurs against
stock, deviation and spectrum). It is a measurement helper, not part of the
radio.

**Safety and scope.** This tool talks ONLY to the tinySA. It never talks to
the IC-705 and never keys anything. Bruce keys the radio by hand at the
bench, into a **dummy load**, at the **1 % Max TX Power** cap, exactly as
the transmit rules require (see `docs/TX_SAFETY.md`). The radio's output is
tapped off the dummy load through an **external attenuator** into the
tinySA; the tool reads the tinySA and adds the pad back.

> No cabled SDR/tinySA transmit test until the attenuator is in place (at
> least 50 dB; Bruce, 2026-12-19). Size the pad so the level at the tinySA
> input stays well below its maximum (below), and let the tool's overload
> guard check the number before you key.

## Documented maximum input

Absolute maximum input level at 0 dB internal attenuation (the tool's
overload-guard thresholds; from the tinySA wiki specification pages):

| Model        | Max input (0 dB internal atten) | Short-term peak (30 dB internal) |
|--------------|---------------------------------|----------------------------------|
| tinySA Basic | +10 dBm (low input)             | +20 dBm                          |
| tinySA Ultra |  +6 dBm                         | +20 dBm                          |

`--model` picks which limit the guard uses (default `ultra`, the stricter
+6 dBm). Give `--expect-dbm` (the power presented to the external pad, e.g.
the dummy-load tap level) so the guard refuses a setup before you key:
level at the input = `expect-dbm − atten-db`, which must stay under the
limit.

## Requirements

Python 3, `pyserial` (`pip install pyserial`) for the real port, and
`matplotlib` for the PNG (`--no-png` skips it). Find the port with
`ls /dev/ttyACM*` (Linux/macOS) or Device Manager (Windows, e.g. `COM5`).

## Tool steps and the tinySA commands they use

Each step shows the tool command and, underneath, the raw tinySA console
commands it issues over the serial port (documented on the tinySA wiki;
frequencies are in Hz, `rbw` is in kHz). Run them by hand on the console if
you want to watch a step live.

### Step 1 — check the setup before keying (overload guard)

No sweep: the guard is pure arithmetic, so run it first with your planned
numbers. Example: a ~+33 dBm (2 W) dummy-load tap through a 40 dB pad.

```
tinysa_log.py -p /dev/ttyACM0 --model ultra --atten-db 40 --expect-dbm 33 \
    --start-hz 100000 --stop-hz 2000000
```

It prints the level that would reach the tinySA (`+33 − 40 = −7 dBm`, ok for
+6 dBm Ultra) or refuses with how much more attenuation is needed. tinySA
commands: none for the guard itself; then the Step-2 sweep commands.

### Step 2 — reference sweep, nothing keyed (noise floor / receiver check)

```
tinysa_log.py -p /dev/ttyACM0 --start-hz 100000 --stop-hz 30000000 \
    --rbw 10 --points 290 --csv ref.csv --png ref.png
```

tinySA commands issued:

```
version
rbw 10
sweep 100000 30000000 290
frequencies
data 2
```

`frequencies` gives the Hz of each point; `data 2` gives the measured trace
in dBm. The tool pairs them, writes `ref.csv` (freq, level at the tinySA,
level referred to the source with the pad added back) and `ref.png`.

### Step 3 — carrier and harmonics in dBc (keyed carrier)

Key a steady carrier (CW/FM carrier, 1 %, dummy load). Then:

```
tinysa_log.py -p /dev/ttyACM0 --carrier-hz 14100000 --atten-db 40 \
    --expect-dbm 33 --model ultra --csv h20.csv --png h20.png
```

With no explicit range the tool sweeps from `0.9 × carrier` to
`5.5 × carrier` to catch the 2nd–5th harmonics. It marks the carrier and
each harmonic and reports each in dBc below the carrier. tinySA commands:

```
version
sweep 12690000 77550000 290
frequencies
data 2
```

(`rbw` is sent only when you pass `--rbw`; `auto` lets the tinySA choose.)
Read the printed `markers:` block, e.g. `2x … −43.2 dBc`.

### Step 4 — opposite-sideband (SSB) check

Feed a single audio tone (default 1500 Hz) into SSB (USB). The wanted tone
sits at `dial + 1500`; the unwanted sideband at `dial − 1500`. Report the
image relative to the wanted tone:

```
tinysa_log.py -p /dev/ttyACM0 --carrier-hz 14100000 --sideband \
    --tone-hz 1500 --atten-db 40 --csv ssb.csv --png ssb.png
```

The tool sweeps a narrow span around the dial so the two tones resolve.
tinySA commands:

```
version
sweep 14094000 14106000 290
frequencies
data 2
```

The `markers:` block then shows `image f-1500 … −XX dBc` below the wanted
tone. Use a small `rbw` (e.g. `--rbw 1`) and enough points for 3 kHz
spacing to resolve cleanly.

### Step 5 — save and compare (stock vs test FPGA)

Every run writes a CSV and a PNG; keep them per band and per FPGA to
compare harmonics and spurs against stock (the weekend bench list). Re-run
Steps 3–4 on each band and on each FPGA build, naming the files, e.g.
`h20-stock.csv` and `h20-testfpga.csv`, then diff the dBc numbers. Nothing
in this tool changes the radio; set the band, mode and FPGA on the radio
itself.

## Notes

- `--atten-db` only adds the external pad back to the *reported* numbers; it
  is also one side of the overload-guard arithmetic. It never changes the
  tinySA's own internal attenuation (this tool does not set that).
- dBc figures are differences of two readings, so the pad cancels and does
  not affect them.
- Points: `--points` is capped at 290 (Basic) / 450 (Ultra) per the wiki.
- If a run prints `no answer from the tinySA (timeout)`, check the port and
  that the device is awake; the tool exits with an error, it never hangs
  the bench.

Source for the console commands and the input limits: the tinySA wiki,
"USB Interface", "Console commands" and the specification pages
(tinysa.org), read 2026-12-22. See `docs/PROVENANCE.md`. The tinySA
firmware is GPL and was not read or copied; only its published text
interface is used.
