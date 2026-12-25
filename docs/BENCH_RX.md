# Receive sweep: checking the radio's receiver with a signal generator

`tools/rx_sweep.py` checks a ShackBox radio's **receive** across its range
(30 kHz - 470 MHz) and in every mode, by driving a **tinySA Ultra as a
signal generator** into the antenna input through a **50 dB attenuator** and
reading the radio's S-meter with the generator on and off. A frequency where
the generator does not lift the S-meter is a receive hole.

    tinySA Ultra  ──► 50 dB attenuator ──► radio ANT
       (USB)                                  (USB console)
         └──────────── laptop runs rx_sweep.py ─────────┘

**This tool never transmits from the radio.** It only reads the radio's
console (`tx guard`, `fm MHZ MODE`, `smeter`) and switches the tinySA's RF
output on and off. It will not run unless the radio reports Transmit is OFF,
it skips the cellular segments, and it always switches the generator output
off at the end (even on an error or Ctrl-C).

> Written 2026-12-25 from the repo on branch `cloud/b4-rx-tool`. **Nothing
> here was run on real hardware.** The mock-instrument tests
> (`tools/test_rx_sweep.py`) pass; the owner runs it on the real tinySA and
> radio.

## Bench setup (Bruce at the bench)

1. **Radio.** Power on. Transmit must be **OFF** (SET > Function >
   Transmit); the tool refuses to run otherwise. The USB cable in; find the
   console port (the same one `firmware/tools/ic705_update.py` uses).
2. **tinySA Ultra.** Second USB cable. Level-calibrate it first, as for the
   analyzer work (BENCH_TINYSA.md). The tool puts it in **low output** mode.
3. **Cable.** tinySA RF out ──► a **50 dB attenuator** (at least) ──► the
   radio's antenna socket. Never an open antenna port; nothing radiates.
4. `pip install pyserial` (or `pip install --break-system-packages
   pyserial`) if it is not already there.

## Run

    python3 tools/rx_sweep.py --radio /dev/ttyACM0 --tinysa /dev/ttyACM1 \
        --csv rx.csv --report rx.txt

Windows ports look like `COM5`. By default it sweeps 16 log-spaced points
from 30 kHz to 470 MHz in the analog modes (lsb usb cw rtty am fm wfm) and
writes `rx.csv` (every point) and `rx.txt` (a short pass/weak/fail report).

Useful options:

| Option | What it does |
|---|---|
| `--freqs 14.074e6,145.5e6` | test only these frequencies (Hz) instead of a sweep |
| `--start-hz` / `--stop-hz` / `--points` | the log sweep's ends and count |
| `--step 1e6` | a linear step instead of log spacing |
| `--modes usb,fm` or `--modes all` | which receive modes (default the analog ones; `all` adds the digital-voice modes, where the check only shows a carrier is heard, not decoded) |
| `--min-rise 0x20` | least on-minus-off S-meter field rise counted as PASS; tune on the bench to the radio's own noise floor |
| `--settle 0.5` | seconds to wait after each tune/output change |
| `--average 2` | average the S-meter over N seconds on the radio for each reading (slower, steadier) |
| `--gen-level-dbm -30` | set the tinySA output level (default: leave the device's own default) |
| `--atten-db 50` | the pad's loss, recorded in the report |

## Reading the result

- **PASS** — the generator lifted the S-meter by at least `--min-rise`.
- **WEAK** — it rose, but less than half the threshold: look at it.
- **FAIL** — no rise: a possible receive hole at that frequency and mode.
- **NO-READ** — the radio gave no S-meter (receiver not up); re-check.
- **SKIP** — a cellular-segment frequency; the tool never generates there.

The report lists every FAIL/WEAK/NO-READ. The CSV has the raw S-meter field
(hex `field` value, 0..0x3FF), the stock S value and dB-over-S9 for the off
and on readings, and the rise, for every point. Exit code: 0 clean, 1 a hole
(FAIL/NO-READ) found, 2 a usage/radio error (e.g. Transmit was ON), 3 the
generator output could not be confirmed off — check the tinySA by hand.

## Safety notes

- The generator is in **low output** mode throughout; a 30 kHz - 470 MHz
  sweep never needs high output.
- The **cellular segments** (US 824-849 and 869-894 MHz) are skipped
  unconditionally. They sit above the radio's receive range, so the default
  sweep never reaches them, but the guard holds for a wider `--stop-hz`.
  `--no-skip-cellular` removes the guard and is only for a bench with no
  antenna anywhere near the cable; it is not advised.
- Everything goes into the attenuator and cable. Keep the generator level
  well below the tinySA's and the radio's limits; the 50 dB pad gives plenty
  of margin at the default output level.

## What still has to be done on the radio

- Confirm the two USB ports enumerate as the radio console and the tinySA,
  and the exact `--radio`/`--tinysa` device names.
- Confirm the tinySA Ultra signal-generator console commands this tool uses
  (`mode low output`, `freq`, `output on/off`, `mode low input`, and the
  optional `level`) behave as expected on the device; the wiki does not give
  a full worked example (see docs/PROVENANCE.md). Check with a receiver or
  the radio's own S-meter that RF really is on after `output on` and off
  after `output off`.
- Set `--min-rise` from the radio's real noise floor on each band.
- Decide the real test frequency list for the release receive check.
