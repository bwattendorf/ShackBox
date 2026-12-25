# cloud/sim-apps: running the card apps in the screen simulator

Branch `cloud/sim-apps`, from `b3-int`. Task: make the simulator
(`firmware/src/sim`, `docs/SIMULATOR.md`) run the card apps (XARA,
HAMCLOCK, JS8, CWSKIM, WEFAX, JT9) with stand-in data and screenshot each,
added to a sim screenshot test; if an app cannot be driven, say so here
rather than faking it. Scope for this task: `firmware/src/sim` and its
tests only — never other `firmware/`, `site/` or `CLAUDE.md`.

## Outcome: cannot be done within this task's scope

Of the six apps, only **HAMCLOCK** can be driven in the simulator, and it
already is (before this task). The other five (XARA, JS8, CWSKIM, WEFAX,
JT9) cannot be driven without editing code outside `firmware/src/sim`,
which this task is not allowed to touch. Per the task's own instruction
("if an app can't be driven ... say so rather than faking it"), nothing was
faked for them. No firmware change is pushed on this branch; this document
is the result.

## Why the five card apps can't be driven from `firmware/src/sim` alone

A card app (`XARA.BIN`, `JS8.BIN`, `CWSKIM.BIN`, `WEFAX.BIN`, `JT9.BIN`) is
its own ARM program, not a screen inside `APP.BIN`. On the radio, `APP.BIN`
hands over and `BOOT.BIN` loads the app's `.BIN` (`app/apps.c`,
`docs/APPS.md`). The simulator is one host program and cannot load a
separate ARM image; `sim_main.c` already says so for `MENU > DIGITAL >
APPS`'s START (it reports "no BOOT.BIN here" and stays, as the radio does
when `BOOT.BIN` cannot be loaded).

Each app's source (`apps/<name>/<name>_app.c`) is built the way the
simulator cannot use:

- It defines `const struct app_def app_def` (one global symbol per app), so
  more than one app cannot be linked into a single simulator binary, and
  `app_def` clashes with any other app's.
- Its screen (`gui_build`/`gui_tick`/`input`) is `static` inside that
  `_app.c`, reached only through `app_def` and `app_kit.c`'s `main()` and
  FreeRTOS tasks (`xTaskCreate`, `app_kit_radio_up`, `app_kit_exit`), not as
  a callable UI module.
- It drives its work module (`skim_run`, `wefax_run`, `weak_run`, `xara`,
  `js8_rx`) which calls the shackbox-modes library (`sbx_cwskim_*`,
  `sbx_js8_*`, `sbx_ardop_*`/`sbx_xara_*`, ...). The simulator does not link
  that library; it stands every `sbx_*` in with a fake (`fake_modes.c` and
  the other `fake_*.c`).

So driving one of these in the simulator needs either:

1. the app's UI factored out of its `_app.c` into a plain LVGL module the
   simulator can call with stand-in data (this is exactly how HAMCLOCK was
   done: `apps/hamclock/hc_ui.c` is a separate module, added to `SIM_SRC`
   in `sim/sim.mk`, driven by `sim_main.c`'s `sim_hc_open`/`hc_ui_tick`/
   `sim_hc_exit` and the `hamclock` script, with `fake_hamclock.c` standing
   in for the feed) — but `hc_ui.c` lives in `apps/`, not `sim/`, so making
   that split for XARA/JS8/CWSKIM/WEFAX/JT9 is an `apps/` change, outside
   this task's scope; or
2. a separate per-app simulator executable that links `app_kit.c` + the one
   app + `sim_rtos.c` + a full set of library fakes (`sbx_cwskim_*`,
   `sbx_js8_*`, etc.) and runs the app's FreeRTOS tasks headless. The
   `sim.mk` / `sim_main.c` side of that is in scope, but the library fakes
   it needs do not exist (see below), and recreating the app's screen or
   its library behaviour in the simulator would be the "faking it" the task
   forbids.

Neither can be finished correctly inside `firmware/src/sim` alone, so the
honest result is to report it, not to ship a stand-in screen that looks
like the app but is not the app.

HAMCLOCK: already driven and screenshotted. `tools/test_sim_hamclock.py`
runs `sim/scripts/hamclock.txt`, which opens the real `hc_ui.c` with
stand-in stations and a `WORLD.MAP`, checks the `hamclock:` state lines and
the land drawn. That is the pattern the others would need.

## Separate finding: the simulator does not build on `b3-int`

While confirming the above, the simulator was found to not link on a clean
`b3-int` (`make -C src sim SDL=0`). This is pre-existing, from recent
feature merges that added `APP.BIN`/app references without matching
simulator fakes — it is not caused by this task and blocks the whole
screenshot test (`tools/test_sim_all_pages.py`, `tools/test_sim_hamclock.py`)
until it is fixed. The undefined references on clean `b3-int`:

- `web_browsers` — `app/sleep_run.c` (sleep #127) asks `wifi/web.c`'s
  `web_browsers()`; the simulator does not link `wifi/web.c`. Needs a fake
  (e.g. in `sim/fake_hw.c`, next to `web_listening`), return 0.
- `app/js8_rx.c`, `app/js8_tx.c`, `app/js8_ui.c` → `sbx_js8_*` and
  `js8_utc_ms` — these `app/` files belong to `JS8.BIN` (Makefile
  `JS8_SRC`), not `APP.BIN` (`APP_SRC`); `APP.BIN`'s own JS8 tile is
  `app/js8_go.c`, which does not use them. The simulator's
  `$(wildcard app/*.c)` wrongly pulls them in. They should be excluded from
  `SIM_SRC` in `sim/sim.mk` (`SIM_NOT += app/js8_rx.c app/js8_tx.c
  app/js8_ui.c`).
- `sbx_bug_begin`, `sbx_bug_section`, `sbx_bug_info`, `sbx_bug_setting`,
  `sbx_bug_log`, `sbx_bug_finish` — `app/bug_report.c` (one-click bug
  report) uses `include/shackbox_bugreport.h`; no simulator fake exists.
- `sbx_cardck_fat32` — `app/card_check.c` (start-up card check) uses
  `include/shackbox_cardcheck.h`; no simulator fake exists.
- `log_head`, `log_oldest`, `log_read_line` — `app/bug_card.c` reads the
  log (`lib/log.h`); the simulator does not link `lib/log.c`.

The first two (the `web_browsers` fake and the JS8-file exclusion) are
small, correct, and squarely in `firmware/src/sim`; they were tried and do
get the link past the js8/web errors. They are left for the laptop to apply
with the rest, because the remaining fakes (`sbx_bug_*`, `sbx_cardck_fat32`,
the `log_*` functions) belong to the bug-report, card-check and log
features — not to this task — and faking them faithfully is their authors'
job, not something to bolt on here. A simulator that still does not link is
half-working, so no partial firmware change is pushed.

## Built

- Nothing in the firmware. No `firmware/src/sim` change is pushed, because
  the task's goal (drive the five card apps) is not achievable within scope
  and a partial build repair would still not link.

## Tested

- Confirmed on clean `b3-int` that the simulator does not link, and the
  exact 21 undefined symbols above (reverted the trial fixes first, so the
  list is `b3-int`'s own).
- Confirmed the trial fixes (`web_browsers` fake + excluding
  `app/js8_rx.c`/`js8_tx.c`/`js8_ui.c` from `SIM_SRC`) move the link past
  the js8 and web errors, leaving only the bug-report, card-check and log
  symbols.
- Confirmed each of the five apps defines a single `const struct app_def
  app_def` and keeps its screen `static` inside its `_app.c`, driven by
  `app_kit.c`'s tasks — so none can be linked or called the way HAMCLOCK's
  `hc_ui.c` is.
- Confirmed HAMCLOCK is already driven and checked by
  `tools/test_sim_hamclock.py` (not re-run here: the simulator does not
  build on `b3-int`).

## Not done

- No screenshots of any card app were added, and no screenshot test was
  changed. HAMCLOCK aside, the apps cannot be driven from
  `firmware/src/sim` without an `apps/` change (factoring each app's UI out
  of its `_app.c`, as HAMCLOCK's `hc_ui.c` already is) — out of this task's
  scope.
- The simulator build repair (the fakes listed above) is left for the
  laptop: it spans the sleep, bug-report and card-check features, not this
  task.

## Recommendation for the laptop

1. Fix the simulator build first (the fakes above), so
   `tools/test_sim_all_pages.py` and `tools/test_sim_hamclock.py` run again.
2. If the card apps are wanted in the screenshot set, factor each app's
   screen out of `apps/<name>/<name>_app.c` into a plain LVGL module (like
   `apps/hamclock/hc_ui.c`), add it to `SIM_SRC`, and give it a `sim_main.c`
   open/tick/exit driver, a `sim/scripts/<name>.txt`, library fakes, and a
   non-blank screenshot check — mirroring the HAMCLOCK path. That factoring
   is an `apps/` change and belongs with the app code, not in a
   simulator-only branch.
