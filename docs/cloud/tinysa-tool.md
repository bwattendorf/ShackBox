# cloud/tinysa-tool: tinySA bench logger

Built by a cloud session on 2026-12-22 with no radio and no tinySA. Only
`tools/` and `docs/` were touched (no `crates/`, no `firmware/`, no
`site/`, no `CLAUDE.md`). The tool talks only to a tinySA over USB serial;
it never talks to the radio and never keys anything.

Sources (docs/PROVENANCE.md): the tinySA wiki pages for the serial console
commands and the input-level specifications, read 2026-12-22. The tinySA
firmware is GPL and was not read or copied — only its published text
interface is used.

## What was built

- `tools/tinysa_log.py`: a command-line tool that
  - opens a tinySA over its USB serial port (pyserial, imported lazily so
    tests and `--help` need no pyserial);
  - reads the console with a read-until-`ch> ` loop that strips the echoed
    command and the trailing prompt (`TinySALink`);
  - sets `rbw` (kHz) and `sweep {start} {stop} {points}` (Hz), then reads
    `frequencies` and `data 2` and pairs them into a trace (documented
    commands only);
  - writes a **CSV** (freq Hz, level at the tinySA, level referred to the
    source with the external pad added back) and a **PNG** plot
    (matplotlib Agg; `--no-png` skips it);
  - `--atten-db` adds the external attenuator loss back to the reported
    levels (and is one side of the overload-guard arithmetic);
  - `--carrier-hz` marks the carrier and its 2nd–5th harmonics, each in
    **dBc** below the carrier (auto range 0.9×..5.5× the carrier);
  - `--sideband` (with `--carrier-hz` and `--tone-hz`, default 1500)
    reports the opposite sideband at `f − tone` relative to the wanted
    tone at `f + tone`, in **dBc** (auto narrow span);
  - an **input-overload guard** (`--expect-dbm`, `--model basic|ultra`)
    that refuses, before the port is even opened, any setup whose level at
    the tinySA input (`expect − atten`) would exceed the documented
    maximum (+10 dBm Basic, +6 dBm Ultra; default model `ultra`, the
    stricter limit);
  - clean one-line errors (exit 2), never a traceback or a hang, for a
    missing port, missing pyserial, a bad range, too many points for the
    model, an empty answer, or a timeout.
- `docs/BENCH_TINYSA.md`: the bench procedure, with the safety/scope note
  (dummy load, 1 %, external attenuator; the tool reads only the tinySA),
  the documented max-input table, and tool steps 1–5 each showing the raw
  tinySA console commands it issues.
- `docs/PROVENANCE.md`: entries for the wiki-sourced interface facts and
  for the test-only fake device.

## What was tested

`python3 tools/test_tinysa_log.py` — **51 checks, 0 failed.** Every tinySA
reply is made up by a `FakeTinySA` (echo + a synthetic one-bin-spike
spectrum + the `ch> ` prompt); no real device, serial port or pyserial is
involved. Coverage:

- `cmd()` read-until-prompt and echo stripping; multi-line body parsing;
  the timeout path raises `ToolError` (a dead transport) rather than
  hanging;
- `parse_ints` / `parse_floats` (integers vs decimals, junk skipped,
  space- and newline-separated);
- `do_sweep` returns equal-length arrays, sends `rbw`/`sweep`; empty data
  and `stop <= start` raise `ToolError`;
- `peak_in_window` (hit, strongest-in-window, miss → None);
- marker add-back and dBc (raw reading, `src_dbm = reading + pad`,
  `dbc = level − ref`);
- harmonics via `collect_markers`: carrier 0 dBc, 2nd ≈ −40 dBc, 3rd ≈
  −60 dBc on a synthetic trace; 4th/5th within the auto range read the
  floor (good suppression), and a harmonic above an explicit range is
  omitted, never faked;
- opposite-sideband dBc on a synthetic two-tone (image ≈ −33 dBc);
- the overload guard: ok under the limit, raises `Overload` over it for
  both models, the model sets the limit (+6 / +10 dBm), exactly at the
  limit is allowed, an unknown model raises;
- CSV content, including the pad added back in the source column;
- end to end through `run()` with a fake link: CSV and a non-empty PNG are
  written, `version` is queried, and **only read-only commands**
  (`version`, `rbw`, `sweep`, `frequencies`, `data`) are ever sent — the
  test asserts no other (keying) command appears;
- `run()` refuses too-many-points and an overload setup **before** opening
  the port (asserted: the link factory was never called).

Also verified by hand: `--help` works; a run with no `--port` and a run
with a bad/absent serial port each print a one-line error and exit 2 (no
traceback). matplotlib and numpy are present in this environment; pyserial
is not, which is why the real-port path is unexercised here (see below).

## What was NOT tested

- **No real tinySA and no serial port**: the device byte stream, the exact
  `data`/`frequencies` output format on real firmware, the `ch> ` framing
  over USB CDC, and real levels/harmonics/sideband numbers are all
  unverified against hardware. The parser is written to the wiki's
  documented commands and to a plausible output shape; confirm on Bruce's
  tinySA at the bench and adjust the parser if the real output differs
  (it is robust to space- vs newline-separation already).
- **pyserial is not installed** in this environment, so `open_serial` was
  exercised only through its missing-module error path.
- The overload-guard thresholds are the wiki's documented figures; they
  were not checked against a datasheet beyond the wiki.
- The tool uses `sweep` + `frequencies` + `data 2`; the documented `scan`
  command (paired freq/level in one call) is not used — if the real output
  of `data 2`/`frequencies` turns out awkward, switching to `scan … 3` is
  a small change.
