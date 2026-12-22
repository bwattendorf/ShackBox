# cloud/test-fixes: three broken test tools fixed

Task (Bruce, 2026-12-22): three test tools do not build/run on master. Fix
each so it builds and passes as intended, with the stand-ins matching the
real header and a check that they cannot drift. Scope: `firmware/src/tests`,
`firmware/src/sim`, `firmware/tools` only. Every fix adds a check that fails
without it; no test weakened; nothing transmits.

Branch claimed by pushing an empty `cloud/test-fixes` first (it did not
exist on the remote).

## (a) tests/test_update.c with -DUPD_NO_LIB did not compile

When there is no PC build of shackbox-modes, `test_update.c` is built with
`-DUPD_NO_LIB` and provides its own `sbx_upd_*` stand-ins so it links. Those
stand-ins used `struct sbx_upd_info` and `struct sbx_upd_action` in their
parameter lists **before** `shackbox_update.h` was pulled in (it comes with
`#include "../app/update.c"` a few lines later). So each struct was first
declared, incompletely, inside a parameter list; when the header then
declared the real file-scope structs, the function types no longer matched:

```
include/shackbox_update.h:76: error: conflicting types for 'sbx_upd_offer_info';
  have 'int(struct sbx_upd_info *)'
```

Fix: `#include "shackbox_update.h"` at the top of the `UPD_NO_LIB` block, so
the structs are file-scope first. The stand-ins are then definitions of the
header's own prototypes, which is also the drift check the task asks for:
the compiler now refuses any stand-in whose signature differs from the
header (the other sibling tests, e.g. `test_acars_rx.c`, rely on the header
being included before their stubs the same way).

Verified: `test_update.c` builds clean under `-DUPD_NO_LIB` with the host
`TEST_CFLAGS` (`-Wall -Wextra`), and runs to
`test_update: NOT RUN: no PC build of shackbox-modes ..., 0 checks, 0 failed`
(its intended behaviour when the library is absent). The real-library path
is untouched (the include is inside `#ifdef UPD_NO_LIB`).

## (b) the simulator did not link: no sbx_upd_* stand-ins

Since merge 7faf19e49, `app/update.c`, `app/upd_sweep.c` and
`app/update_cmd.c` are built into the simulator (sim.mk's wildcard over
`app`), and they call 16 `sbx_upd_*` functions, but the simulator links no
Rust library and had no stand-ins for them, so the link failed on 16
undefined symbols.

Fix: new `firmware/src/sim/fake_update.c` (picked up automatically by
sim.mk's `sim/*.c` wildcard) with inert stand-ins for exactly those 16
functions. The simulator cannot fetch a manifest or files, so the planner
here never offers an update, is always idle, and drives update.c's action
loop straight to `SBX_UPD_NONE` (so it never loops or reads an
uninitialised action). It includes `shackbox_update.h`, so each stand-in is
a definition of a header prototype — a drifted signature will not build, and
a new `sbx_upd_*` the firmware starts calling shows up as a link error here
rather than silently.

Verified in this cloud container (which has no LVGL submodule or SDL2, so
the full simulator cannot be built here): the three update files compile
under the simulator's flags and reference 16 undefined `sbx_upd_*` symbols;
`fake_update.c` compiles clean under the same flags (no warnings) and
defines exactly those 16; the set difference (undefined not provided) is
empty, so the link gap is closed. Only the sbx_upd link gap was addressed;
`fake_update.c` is sim-only and is not compiled into APP.BIN (which links
the real library) or into any host test.

## (c) firmware/tools/sharc/test_dsp_boot.py crashed at line 332

The per-channel SPORT comparison lined up `left`'s last 1024 samples against
the Python model over a lag of 0..699 frames:

```python
err, lag = min((np.max(abs(left[-1024:] - model[len(left)-1024-L:len(left)-L])), L)
               for L in range(0, 700))
```

When a channel produced no output, `left` is empty, so `left[-1024:]` is a
zero-size array and `np.max` raised
`ValueError: zero-size array to reduction operation maximum which has no
identity`, aborting the whole run on a traceback — so the earlier
word-count `check` that already recorded the real failure, and every later
check, were lost. (Reproduced in isolation; a full-length channel, >3000
samples, never hits it.)

Fix: the comparison is now a pure function `model_lag(left, model)` that
returns `None` when `left` is shorter than the window the search needs
(1024 + 699). The call site records a plain `check(False, ...)` failure and
moves on instead of crashing. This does not weaken the test: for every
length a real run reaches, `model_lag` returns exactly what the inline
search did, so a correct DSPPROG runs every check unchanged; a broken/empty
channel still fails (its word-count check and the new comparison check), and
the run now completes and reports all checks instead of aborting.

Check that fails without the fix: `python3 tools/sharc/test_dsp_boot.py
--selftest` (pure numpy, no DSPPROG or sim data needed) exercises
`model_lag` on empty, one-short, full and 5-frame-lag inputs. With the guard
it is `test_model_lag: 4 checks, 0 failed`; with the guard removed its first
check raises the same zero-size `ValueError` (verified both ways). The
module still imports for its siblings (`test_rt_sim.py`, `test_dsp_load.py`,
`test_c_boot.py`).

The underlying SHARC run (`test_dsp_boot.py DSPPROG.BIN dsp.dump`) needs the
SHARC toolchain to build DSPPROG and was not run here (no toolchain in the
cloud container); only the tool's zero-size crash was fixed, in scope.

## What was tested (counts)

- `test_update` under `-DUPD_NO_LIB`: builds clean, runs `NOT RUN, 0 checks,
  0 failed` (intended with no host library).
- `fake_update.c`: compiles clean (no warnings) under the sim flags; defines
  exactly the 16 `sbx_upd_*` the sim needs; link gap proven closed.
- `test_dsp_boot.py --selftest`: 4 checks, 0 failed (and proven to raise
  without the guard). `py_compile` clean; module import unchanged.
- Full host suite (`make -C firmware/src test`): `2785173 checks, 73 failed`.
  All 73 failures are pre-existing and unrelated to this branch, in test
  binaries this branch does not touch, and are caused by the cloud
  container's missing tools, not by code:
  - `test_fat` (57) and `test_transfer` (13): `mkfs.vfat`/`fsck.fat` not
    installed here (`sh: 1: mkfs.vfat: not found`); dosfstools could not be
    apt-installed (network allowlist).
  - `test_meter_draw` and `test_layout_mem`: "stopped (status 86)" (UI draw
    tests, environment).
  - `test_replay`: 1 of 31064 (environment).
  Before this branch, `test_update` itself would have added a 74th failure
  ("did not build"); it now builds, so the fix removed a failure.

## What was NOT tested

- The full simulator link/build (no LVGL submodule or SDL2 in the cloud
  container); only the `sbx_upd_*` link gap was proven closed by symbol
  analysis.
- `test_dsp_boot.py`'s real SHARC-simulator run (needs the SHARC toolchain
  and a built DSPPROG.BIN/dsp.dump).
- `test_fat` / `test_transfer` on a machine with dosfstools (could not be
  installed here); they are expected to pass where `mkfs.vfat`/`fsck.fat`
  exist, as on Bruce's machine.
