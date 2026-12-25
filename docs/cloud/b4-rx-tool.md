# cloud/b4-rx-tool: receive sweep with a signal generator

A PC tool, `tools/rx_sweep.py`, that checks a ShackBox radio's **receive**
across 30 kHz - 470 MHz and in every mode by driving a **tinySA Ultra as a
signal generator** into the antenna input through a 50 dB attenuator and
reading the radio's S-meter with the generator on and off.

This is a PC/bench tool, not a card app, so the "app" parts of
docs/cloud/BETA4_APPS.md (icon, menu section, app kit, APP.BIN) do not
apply. The transmit, licence, no-GPL, made-up-call and honest-testing rules
do, and are followed.

## What it does

- Talks to the **radio console** over USB (receive/read only):
  - `tx guard` — reads the transmit state from its first line
    (`transmit: OFF ...`).
  - `fm MHZ MODE` — tunes the receiver and sets the mode (the same
    receive-only `radio_request()` that `band FREQ` uses; `dsp_cmd.c`
    cmd_fm).
  - `smeter [S]` — reads the S-meter (`ui_cmd.c` cmd_smeter), instant or
    averaged over S seconds.
  It sends **no** `tx`, no keying command and nothing that writes a setting.
- Drives the **tinySA** as a signal generator (`mode low output`, `freq`,
  optional `level`, `output on`/`output off`, `mode low input`).
- For each test frequency (not in a skip segment) × each mode: tune, read
  the S-meter with the generator **off** (noise floor), switch it **on** at
  that frequency (placed inside the mode's passband), read again, record the
  rise. A frequency that does not lift the meter is flagged.
- Writes a CSV of every point and a short pass/weak/fail report.

### The three required safety behaviours

1. **Refuses to run unless Transmit is OFF.** The first thing `run()` does,
   before the generator is touched at all, is read `tx guard`; if it reports
   `transmit: ON` it raises and nothing is generated. Tested
   (`test_transmit_gate_blocks_when_on`): the generator never receives
   `output on`.
2. **Skips the cellular segments.** US cellular (824-849 and 869-894 MHz)
   is a hard skip list; any planned frequency inside it is recorded as
   `SKIP` and the generator is never tuned there. The default 30 kHz -
   470 MHz sweep never reaches them, but the guard holds for a wider
   `--stop-hz`. Tested (`test_cellular_skipped`). `--no-skip-cellular`
   exists but is documented as not advised.
3. **Always switches the generator output off at the end.** The whole sweep
   runs inside `try/finally`; the `finally` calls `SigGen.off()`
   (`output off` + `mode low input`) whatever happened, including a
   `KeyboardInterrupt` (Ctrl-C) and a mid-sweep error. `off()` swallows its
   own errors so cleanup never hides the real failure, and reports whether
   the device acknowledged; the report says "generator output switched off
   at end: yes / COULD NOT CONFIRM". Tested
   (`test_generator_off_even_on_error`): the generator is left off even when
   the radio raises while it is on.

### Output

- `rx_sweep.csv`: `freq_hz, mode, skipped, reason, off_field, off_s, off_db,
  on_field, on_s, on_db, rise_field, verdict` per point.
- `rx_sweep.txt`: counts, the list of FAIL/WEAK/NO-READ points, the
  settings, the skip segments, and confirmation the generator was switched
  off and Transmit is still OFF.
- Exit code: 0 clean, 1 a receive hole (FAIL/NO-READ) found, 2 a
  usage/radio error (Transmit ON, bad arguments), 3 the generator off could
  not be confirmed.

Bench instructions are in `docs/BENCH_RX.md`.

## Files

- `tools/rx_sweep.py` — the tool (new).
- `tools/test_rx_sweep.py` — mock-instrument tests (new).
- `docs/BENCH_RX.md` — bench setup and how to read the result (new).
- `docs/PROVENANCE.md` — rows for the tinySA generator console commands,
  the radio console commands driven, and the test mocks (added).

No firmware, crate, Rust, C, app, page, icon, language, simulator or shared
list was touched. No settings bytes added. No kit calls needed (this is not
a card app). `docs/MANUAL.md` (the operator's radio manual) was deliberately
**not** changed: this is a PC bench tool, not a radio feature, and its home
is `docs/BENCH_RX.md` alongside `tinysa_log.py`/`BENCH_TINYSA.md`.

## Tested

Run on this cloud machine (no radio, no tinySA):

- `python3 tools/test_rx_sweep.py` — **all tests passed.** Mock tinySA +
  mock radio cover: the frequency plans (log/linear/explicit) and mode
  parsing; the cellular segment check; S-meter parsing (field, S,
  dB-over-S9, averaged); the Transmit-ON refusal (and that the generator is
  never switched on then); a normal all-PASS sweep (generator left off, CSV
  and report written); a simulated dead spot → FAIL and exit 1; a cellular
  frequency → SKIP with no carrier generated; the generator switched off
  despite a mid-sweep error; `--no-skip-cellular`.
- `python3 -m pyflakes tools/rx_sweep.py tools/test_rx_sweep.py` — clean.
- `python3 -m py_compile` on both — OK.
- `python3 tools/rx_sweep.py --help` — OK (no pyserial needed).
- A manual mock end-to-end run showed the expected PASS/FAIL/SKIP table,
  CSV and report, and exit codes.
- `firmware/tools/test_tx_paths.py` — **52203 checks, 0 failed** (the
  firmware transmit audit is unchanged; this tool adds no transmit path).
- `python3 tools/test_tinysa_log.py` — still passes (nothing shared was
  broken).

## NOT tested / not run (honest)

- **Nothing was run on a real radio or a real tinySA.** All device bytes in
  the tests are invented by the mocks.
- The **real tinySA Ultra signal-generator console commands** were taken
  from the tinySA wiki (ConsoleCommands page, read 2026-12-25), which does
  **not** give a full worked generator example. `mode low output`,
  `freq {Hz}`, `output on|off` and `mode low input` follow the documented
  `mode low|high input|output` / `freq` / `output on|off` usage lines; the
  `level` command's exact dBm units and range are not documented, so the
  tool leaves the level at the device default unless `--gen-level-dbm` is
  given. **The owner must confirm on the device that RF is really on after
  `output on` and off after `output off`, and what `level` expects.**
- `--min-rise` default (0x20 field units) is a guess; it must be set from
  the radio's real noise floor per band on the bench.
- The mode-passband carrier offsets (`MODE_OFFSET_HZ`) are reasonable
  defaults, not measured against the radio's filters.
- The repo's Rust/firmware gates (`cargo test --workspace --release`,
  clippy, `cargo fmt --check`, `make -C firmware/src test`,
  `python3 firmware/build.py` ARM build, the simulator all-pages test,
  `test_stack_depth`) were **not run**: this change touches no Rust, C,
  firmware, app, page, icon, language or simulator file, so they are
  unaffected. (The ARM build also cannot fetch the Arm toolchain from this
  cloud machine's allowlisted network.) `test_tx_paths` was run because it
  is a static scan of the firmware transmit paths and is the one that
  matters for the transmit-safety rule.

## Steps to test it on the radio (owner)

1. Radio on, Transmit **OFF**, USB console cable in. tinySA Ultra on a
   second USB cable, level-calibrated. tinySA RF out → **50 dB attenuator**
   → radio ANT. `pip install pyserial`.
2. First prove the refusal: with Transmit **ON**, run the tool and confirm
   it exits with "the radio reports Transmit is ON" and never keys the
   tinySA. Turn Transmit OFF.
3. One spot check: `--freqs 14.074e6 --modes usb --gen-level-dbm <known>`;
   confirm the off reading is the noise floor and the on reading rises, and
   that after the run the tinySA output is off (check with a receiver or the
   radio).
4. Set `--min-rise` from the band's noise floor, then run the full sweep.
   Review `rx_sweep.txt` for FAIL/WEAK/NO-READ and chase any receive holes.
5. Confirm the report's last two lines: generator output off = yes, radio
   Transmit still OFF = yes.

## Branch

`cloud/b4-rx-tool`, from `origin/beta4`. Commits authored as
`local <local@localhost>`. No PR, no release, nothing posted.
