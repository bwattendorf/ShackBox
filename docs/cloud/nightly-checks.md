# cloud/nightly-checks: extra UI self-test screen checks

Branch `cloud/nightly-checks` (Bruce, 2026-12-22). `firmware/tools/` and
docs only; nothing in `firmware/src/`, nothing transmits, no setting is
changed. Built by a cloud session with no radio.

Task: a tool for the radio's nightly UI self-test that opens the pages and
views added since 2026-12-20 over the USB console's `ui` commands, reads
what is on the screen, and returns to the main page — receive only, and
tested against the screen simulator.

## Built

- **`firmware/tools/ui_checks_new.py`** — extra screen checks over the
  radio console's `ui` commands (`ui open NAME`, `ui touch X Y`,
  `ui key NAME`, `ui page`, `ui main`), with `wait` and `shot`. Nine
  checks:
  - pages opened by name that carry the rows added in the settings pass:
    **VOICE MODES** (Monitor / Tones "not yet" rows), **CONNECTORS** and
    **DISPLAY** ("not yet" rows), **WLAN SET** (the web/console-password
    notes: Console off/on, Password, "once connected"), **MY STATION** and
    **DV MY STATION** (the two "my call" fields: the shared call vs the DV
    own call);
  - sub-views reached by a navigation touch: **SCAN -> SCANNER** (the
    SCANNER key) and **HOTSPOT -> SETUP** (the SETUP key);
  - the **MULTI dial popup** (RF POWER / MIC GAIN / MONITOR), opened by the
    MULTI push and closed by EXIT.

  Each check opens the screen, confirms with `ui page` that the right page
  or popup is up, shoots it and confirms it drew (not a blank frame), and a
  sub-view check confirms the view's shot differs from the page it came
  from (so a touch that missed its key is caught); then it presses EXIT
  until the radio's own screen is back. It runs against the simulator by
  default and against a radio with `--port`/`--host` (through
  `tools/ic705_update.py`, each line a `--cmd`, each shot a `--shot`).

  **Receive only.** The only touches are navigation keys (the SCANNER key,
  the HOTSPOT SETUP key); no toggle, field, START/AUTO key or dial is
  touched. A forbidden-command guard (`forbidden_lines`) refuses to emit
  any of `tx`, `go`, `md`, `fpga`, `put`, `restart`, `ptt`, a dial, or a
  `ui key` other than EXIT or the MULTI push.

- **`firmware/tools/test_ui_checks_new.py`** — the self-test. Part 1 (no
  simulator needed): builds every check's console lines and fails if a
  forbidden command could be sent, then feeds the guard lines it must
  reject (`tx on`, `fpga`, `ui dial`, `ui key CALL`, ...) and fails if any
  slips through. Part 2: runs the checks against the built simulator and
  fails if any check failed; skipped with a note when the simulator is not
  built.

- **`firmware/docs/NIGHTLY.md`** — how to run both, the per-check table,
  the receive-only rules, and what is not checked.

## Tested

- `python3 tools/ui_checks_new.py` against a locally-linked simulator:
  **53 checks, 0 failed** (all nine pages/views; `--only` and the
  sim-not-built paths exercised too).
- `python3 tools/test_ui_checks_new.py`: part 1 **33 checks, 0 failed**
  (the guard allows the checks' lines and rejects every forbidden line);
  part 2 ran the 53 simulator checks, 0 failed. The guard was also
  confirmed to catch a forbidden command injected into a check.
- Each touch coordinate was read off the page's own screenshot and
  confirmed to reach its view (SCANNER: "NO CHANNELS … receive only";
  HOTSPOT SETUP: the NET fields, password "(none)"), and EXIT was
  confirmed to return to the radio's screen for every check and to close
  the MULTI popup.

## Not done / notes

- **The simulator does not build on master** as of 2026-12-22:
  `src/app/update.c` (the online-update radio side, merged c5d7874,
  PC-tested only) references `sbx_upd_*` with no stand-in in `src/sim/`, so
  `make -C src sim` fails to link and `tools/test_sim_link.py` reports it.
  This is a pre-existing sim-link gap, outside this branch's
  `firmware/tools/` + docs scope (the fix is a `src/sim/` stand-in). To
  test this tool, the simulator was linked locally with a throwaway
  `sbx_upd_*` stub (not committed). The self-test's simulator part skips
  (with a note) until the gap is filled; part 1 (the forbidden-command
  guard) always runs.
- **No `ui text` command exists**, so the checks read the screen (the page
  name and whether it drew), not the characters on it. The exact rows
  ("not yet", "Console off", the call sign) are read by eye on the
  screenshots a run leaves behind; the tool catches a page that does not
  open, draws nothing, crashes or does not return. (The task listed
  `ui text` among the existing commands; it is not one.)
- **No 800 MHz option-row check**: the 800 MHz option is not in a release
  build (it lives only in the separate receive-only 800 MHz test build),
  so there is nothing to check in master.
- The radio (`--port`/`--host`) path reuses `tools/ic705_update.py` and was
  not run (no radio); the lines it sends are the same the simulator took.
