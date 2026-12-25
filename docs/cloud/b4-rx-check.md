# cloud/b4-rx-check: `dsp pins` made read-only, and a receive-only `rxcheck`

Branch `cloud/b4-rx-check`, from `beta4`. No radio here, so everything below
is host tests and reading only: **not tried on a radio.**

## What it does

Two console changes in `firmware/src/remote/dsp_cmd.c` (the `dsp`/`rxcheck`
commands, over the USB console):

1. **`dsp pins` now only shows the pin levels.** Before, `dsp pins` ran
   start-up step 1 (`dsp_pins()`), which puts the SHARC back into reset and
   so stops all receive. Now `dsp pins` calls `show_pins()` only: it reads
   `nSTATUS`, `CONF_DONE`, `RESET`, `HSK0`, `HSK1` and prints them, changing
   nothing. It is safe at any time, including while the radio is receiving.

2. **`dsp pins-reset` is the old reset-and-show action.** The step-1 set-up
   (`dsp_pins()` then `show_pins()`) moved here under a clearly named
   sub-command, so the start-up recipe in `DSP_BOOT.md` still has it. The
   driver function `dsp_pins()` and the internal callers in `dsp.c` /
   `fpga_test.c` are unchanged; only the console mapping changed. `dsp up`
   (the full bring-up) still resets, as before.

3. **New receive-only `rxcheck` command** (top-level, registered in
   `remote/console.c`; works in BOOT.BIN and APP.BIN). It watches, for about
   800 ms, the state the radio task keeps while receiving (the poll
   counters, the status words it files, the S-meter) and says in plain
   words:
   - whether the receiver is set up at all;
   - whether the DSP is answering (`N polls ... M answered ... K status
     words`, then "the DSP is answering" or "the DSP is NOT answering:
     no status words in ~800 ms (receive is dead)");
   - whether the S-meter is moving ("moving (0a0..118)", "steady at 0a0
     (a quiet band, or the receiver is stuck)", or "no reading yet").

   It **sends no word to the DSP and changes nothing** — it only reads the
   shared state — so it cannot key the transmitter. When the DSP has stopped
   answering it also puts a one-line note on the screen via `menu_ui_note`
   (weak: the app only; BOOT.BIN has no menu and simply skips it).

## Files

- `firmware/src/remote/dsp_cmd.c` — split `dsp pins` / `dsp pins-reset`;
  added `cmd_rxcheck`; weak `menu_ui_note` declaration.
- `firmware/src/remote/remote.h` — declare `cmd_rxcheck`.
- `firmware/src/remote/console.c` — `dsp` usage string now lists
  `pins-reset`; new `rxcheck` row in the command table.
- `firmware/docs/ic705/DSP_BOOT.md` — step 1 now names `dsp pins-reset`;
  notes that `dsp pins` is read-only and that `rxcheck` is the receive
  check; the "Repeating it" recipe uses `dsp pins-reset`.
- `firmware/src/tests/test_tx_cmd.c` — new failing-first checks (below).
- `firmware/src/tests/test_console.c`, `firmware/src/tests/test_log_all.c` —
  a `UNUSED_CMD(cmd_rxcheck)` stub so they still link `console.c`.

No settings bytes, no kit calls, no card files, no new assets. Nothing in
`tx_guard`, the power cap, the SWR trip, the PA protection, the band plan,
the watchdog, `RAM_MARGIN` or any stack margin was touched. No transmit path
was added.

## Tests (first, failing before the code)

`test_tx_cmd.c` (host; it already `#include`s `dsp_cmd.c`). New checks:

- `dsp pins`: `dsp_pins()` is **not** called (a counter stays 0) and the
  pin read-out is printed.
- `dsp pins-reset`: `dsp_pins()` is called exactly once and the read-out is
  printed.
- `rxcheck`, receiver not set up: says "the receiver is not set up"; no
  on-screen note.
- `rxcheck`, DSP answering and S-meter moving (a stub `watchdog_feed`
  stands in for the radio task running alongside: it polls, files words and
  moves the S-meter): says "the DSP is answering" and "the S-meter is
  moving"; no on-screen note.
- `rxcheck`, DSP stopped answering (nothing moves): says "the DSP is NOT
  answering" and "the S-meter is steady", and the on-screen note fires once.

Before the code these checks failed (the build failed on the undefined
`cmd_rxcheck`, and the pins checks would have failed on the reset count).

## Exact results in this cloud machine

- `test_tx_cmd` — **114 checks, 0 failed** (was 95 before these checks).
- `test_console` — 50 checks, 0 failed (after the `cmd_rxcheck` stub).
- `test_log_all` — 18 checks, 0 failed (after the stub).
- `tools/test_tx_paths.py` — **52203 checks, 0 failed** (stays strict; the
  new `rxcheck` is not seen as a transmit path).
- `tools/test_stack_depth.py` — 105 checks, 0 failed.
- The whole host suite (`make -C firmware/src test`) finished with failures
  ONLY in tests that do not touch these files and that are unchanged from
  `beta4` (`test_fat`, `test_transfer`, `test_replay`, `test_meter_draw`,
  `test_layout_mem`, `test_card_check`/`test_bug_report` "did not build" —
  the last two have no `TEST_SRC` set on `beta4`). These are pre-existing
  beta4 work-in-progress, not from this branch; none of them include
  `dsp_cmd.c` or `console.c`.

## Not run here

- The ARM build (`python3 firmware/build.py`): no `arm-none-eabi-gcc` in
  this machine, so it did not run. The change is small and C-only; it still
  needs an ARM build and a radio test.
- `cargo test --workspace`, clippy, `cargo fmt --check`: no Rust file was
  changed, so these were not run.
- The simulator's all-pages test: `rxcheck`/`dsp pins` are USB-console
  commands with no screen of their own, so there is no new page to render;
  not run.

## To test on the radio

With the radio receiving (stock or our FPGA), over the USB console:

1. `dsp pins` — prints the five pin levels and the radio **keeps
   receiving** (the S-meter and scope do not stop). Run it a few times while
   a signal is tuned to be sure receive is undisturbed.
2. `rxcheck` — on a working receiver it should say the DSP is answering,
   show a non-zero status-word count, and (on a real signal or open squelch)
   "the S-meter is moving"; on a dead band it may say "steady".
3. Make receive fail (e.g. a build where the DSP did not start) and run
   `rxcheck`: it should say "the DSP is NOT answering" and a note should
   appear on the screen.
4. `dsp pins-reset` then `dsp fpga` / `dsp boot` — the old by-hand bring-up
   still works (it resets the SHARC first, as `DSP_BOOT.md` describes).
