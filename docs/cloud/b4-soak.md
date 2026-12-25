# b4-soak: a memory soak over every page and app

Branch `cloud/b4-soak`, from `cloud/b4-integration`. Goal (the task): find
leaks and slow failures before the release candidate — open and close every
app and page many times in a random order, press random keys, turn the
dials, go through every menu, pull and put back the card, with the address
and undefined-behaviour sanitizers on, and watch that memory comes back.

**Nothing here has been tried on a radio.** Everything below is in the
screen simulator (`make -C src sim`, and the sanitizer build `SAN=1`) and
the host build. The ARM build (`python3 firmware/build.py`) and its
per-app memory and stack numbers were produced in this session (see
"Memory and stack").

## What was built

Two soak harnesses and two small, test-only simulator additions.

- **`heap` simulator command** (`src/sim/sim_common.c`, shared by ShackBox's
  simulator and every card app's). Prints a line of what memory is in use
  now:
  `heap TAG: rtos_free N lv_used U lv_free F lv_timers T`
  - `rtos_free` — the FreeRTOS heap free (`xPortGetFreeHeapSize`, exact in
    the simulator: `sim/sim_rtos.c` counts every `pvPortMalloc`/`vPortFree`).
  - `lv_used` / `lv_free` — the LVGL pool (LVGL has its own allocator, so a
    screen, object or timer left behind shows here, not in `rtos_free`).
  - `lv_timers` — the running LVGL timers (a classic thing to leave behind).

- **`card out` / `card in` simulator command** (`src/sim/sim_common.c`): the
  SD card pulled out (every `sd` access reports no card) and put back
  (remounted as the remote task does: `card_open`, `sdp_start`); the card
  image in RAM is kept, so the same files come back.

- **`tools/soak_pages.py`** — ShackBox's own pages (the 107 names
  `ui open` knows, from the radio's `menu_nav.c`). In ONE long simulator
  process it opens and closes every page many times in a seeded random
  order, pressing random keys and turning the dials inside each page, and
  pulling and putting back the card with a page open. Each page is repeated
  with the SAME rolled input so a leak shows as a climb while one-time lazy
  work (a popup built once, a background service started and kept) and a
  setting toggled on and off (a swing between two levels) do not. The leak
  test is on the TAIL (the second half of a page's repeats): `rtos_free`,
  `lv_used` and `lv_timers` must each stay within a band (16 KiB, 4 KiB, 1);
  a real leak never plateaus and climbs past the band over the long run.
  `--san` uses the sanitizer build and treats each report as a failure;
  `--long` drives many more cycles; the seed is printed.

- **`tools/soak_apps.py`** — the 27 card apps, each in its own simulator. A
  card app on the radio is loaded afresh by BOOT.BIN each time it is opened
  and torn all the way down on EXIT (its own process), so "memory back after
  it closes" is the process starting over; the simulator runs one app per
  process and cannot relaunch it, so this drives each app hard WHILE IT IS
  OPEN — the same rolled random input (touches and the dials) replayed many
  times, plus the app's own script — and checks the tail stays within a
  band, then presses EXIT and lets the process end under the
  AddressSanitizer with leak detection on, so anything the app's teardown
  (`app_def.leaving`) forgot to free is reported.

- **The short soak in the normal simulator test run**: `make -C src soak`
  builds the simulator and runs both short soaks (under a minute together:
  ~8 s + ~3 s here). The long soak is `python3 tools/soak_pages.py --long`
  and `tools/soak_apps.py --long`; `--san` uses the sanitizer build.

Why the bands and not an exact return-to-baseline: `rtos_free` is exact in
the simulator and returns exactly for an ordinary page, but a page may
start a background service it keeps (the hotspot), build a view once a
couple of interactions in (PROP's propagation grid, +34 KiB, then flat), or
have a setting the random keys flip on and off (the GPS page, a ~6 KiB
swing); and `lv_used` carries the main screen's own live text (a battery
estimate, a clock), which wanders a few bytes. None of those is a leak. The
sanitizer run's `detect_leaks` is the exact FreeRTOS-heap authority (every
`pvPortMalloc` is a real `malloc`); the bands are the fast screen for
LVGL-pool growth, which `detect_leaks` cannot see (LVGL's pool is one static
array).

## Faults found and fixed (test first)

1. **The simulator did not link** (a build break on `cloud/b4-integration`,
   not a soak finding, but it blocked every simulator test). The APRS page's
   SmartBeaconing (`app/aprs_tx.c`) calls `sbx_sb_update` / `sbx_sb_reset` /
   `sbx_sb_set_params` from shackbox-modes, but the simulator links no Rust
   library and `sim/fake_modes.c` had no stand-in — undefined reference. Added
   a faithful stand-in mirroring `crates/aprs/src/smartbeacon.rs`, so the APRS
   page's SmartBeacon decides in the simulator as it would on the radio.
   Test: the simulator now links and builds; `test_sim_apps` and the soaks run.

2. **FOX: undefined behaviour — a left shift of a negative value**
   (`apps/fox/fox_log.c`, `fox_dist` and `fox_bearing`). Found by
   `soak_apps --san` (the FOX app, UBSan). The distance and bearing scale
   `east`/`north` up by 20 bits with `<< 20`, but either can be negative
   (a station to the south-west, or the sign-flipped branch), and a left
   shift of a negative value is undefined in C. Fixed by scaling with a
   multiply (`* ((int64_t)1 << 20)`), which is well-defined for a negative
   `int64_t` and gives the same value. Test first: added
   `-fsanitize=address,undefined -fno-sanitize-recover=all` to the existing
   `test_fox_log` (Makefile `TEST_SRC_fox_log`), whose cases
   `fox_bearing(1000, -1732)` and `fox_dist(-1000, 1000)` already reach the
   shift; it aborted at `fox_log.c:188` before the fix and passes after
   (`test_fox_log 1431 checks, 0 failed`, the grid-search guess unchanged at
   35 m). Not a leak, but a real correctness bug that only the right
   coordinates hit.

3. **DPMR: an AddressSanitizer odr-violation** on the global `dv_voice`
   (`modes/m17.c:48`), reported by `soak_apps --san` and, it turns out, by
   the stock `test_sim_apps --san` too (pre-existing). `dv_voice` is the same
   function pointer in `apps/kit/kit_voice.c` and `modes/m17.c`; the card-app
   simulator links with `-Wl,-z,muldefs` by design (an app may override a
   module ShackBox also has, `sim/sim.mk`), so this is a deliberate,
   identical duplicate, and the default ODR check flags it although it is
   harmless (same type and size; on the radio APP.BIN and a card app are
   separate images). Handled in `soak_apps.py` by running with
   `detect_odr_violation=1` (report only when the sizes differ), which
   silences the benign duplicate while still catching a real size-mismatch
   ODR bug. (`test_sim_apps.py` was left as it is — it belongs to the app
   sessions; this same option would fix its DPMR failure.)

## What was run, with results

All in this session's environment (the ARM GNU toolchain, `dosfstools` and
`mtools` were installed so the ARM build and the simulator's FAT card
image work).

- `make -C src soak` (short, non-SAN):
  `soak_pages: 328 checks, 0 failed`, `soak_apps: 163 checks, 0 failed`.
- `soak_pages.py` non-SAN, seeds 1, 2, 3, 4, 5, 99, 1000, 148576846:
  all `328 checks, 0 failed`.
- `soak_apps.py` non-SAN, seeds 1, 2, 3, 5, 99, 1000: all
  `163 checks, 0 failed`.
- `soak_pages.py --san` seed 1: `328 checks, 0 failed`.
- `soak_pages.py --san --long` seed 3: `328 checks, 0 failed`
  (`rtos_free 788292..878472  lv_used 56376..59600  lv_timers 3..4`).
- `soak_apps.py --san` seed 1: `163 checks, 0 failed` (after the FOX and
  DPMR fixes; before them, FOX reported 3 UBSan errors and DPMR 1 odr).
- `soak_apps.py --san --long` seed 3: `163 checks, 0 failed`.
- `test_fox_log` under UBSan: `1431 checks, 0 failed`.
- `python3 tools/test_tx_paths.py`: `56083 checks, 0 failed` (stays strict;
  this session added no transmit path).
- `python3 tools/test_stack_depth.py`: `132 checks, 0 failed`.
- `python3 tools/test_sim_all_pages.py`: `1281 checks, 0 failed`.
- `python3 tools/test_sim_apps.py`: `624 checks, 1 failed` — the one failure
  is `AWARDS: has a script (app_awards.txt)`: the AWARDS app has no
  `sim/scripts/app_awards.txt`. Pre-existing (this session added no app and
  no script); belongs to the AWARDS session. The other 26 apps pass.
- `cargo fmt --all --check`: clean (this session changed no Rust source).
- `cargo clippy --workspace --all-targets -- -D warnings`: clean (exit 0).
- `cargo test --workspace --release`: launched; the release build of the
  whole workspace was still compiling at the end of this session (it was
  progressing, rustc at 100 %). This session changed NO Rust source
  (`git diff` touches only C, Python and the Makefile), so the result is the
  base branch's, which CI keeps green.
- `make -C src test` (the C host tests, host Rust lib at the default
  `$HOME/shackbox-modes/...` path): `test_fox_log 1431 checks, 0 failed`;
  the suite as a whole reports `3277965 checks, 7 failed`, all in tests this
  session did not touch and none caused by it (host tests do not compile the
  sim-only files changed here, and the only Makefile change is the isolated
  `TEST_SRC_fox_log` and the `soak` target):
  - `test_menu_nav` (4): `menu_nav_digi_page(P_AWARDS)` and `(P_MESSAGES)`
    are 6, not 3, and a bad name resolves to page 20 digi 6 — the new
    AWARDS/MESSAGES apps are wired into the wrong DIGITAL section. Pre-existing
    integration issue, the apps' own (see also the ARM build failures).
  - `test_lang_card` (1): `LANG_MEM(0) < LANG_ARENA / 8` fails — the language
    arena is over its sizing assertion. Pre-existing, the languages work's.
  - `test_meter_draw`, `test_layout_mem` (status 86 each): not a code failure
    — this container's dynamic linker reports "ASan runtime does not come
    first in initial library list" for these two sanitizer tests. An
    environment artifact (test_fox_log, with the same sanitizer flags, runs
    fine here); they pass where the ASan runtime loads first.
- `python3 tools/test_sim_all_pages.py --san` / `test_sim_apps.py --san`:
  pass except the pre-existing DPMR odr-violation in `test_sim_apps --san`
  (see fault 3) and the AWARDS missing-script above.
- `python3 firmware/build.py` (the ARM build, with the Rust modes library
  cross-compiled for armv7a-none-eabihf): built APP.BIN, BOOT.BIN and 32 of
  35 app images; **FAILED on AWARDS.BIN, PACKET.BIN, MESSAGES.BIN** — see
  "Pre-existing ARM build failures".

No leak or slow failure was found in ShackBox's pages or in the 27 card
apps: `rtos_free` returns exactly, `lv_used` stays in its few-KiB band, and
`lv_timers` comes back, over long random walks under the sanitizers.

## Memory and stack (from the ARM build)

The ARM build runs `app_room.py` and `stack_depth.py` on each image and
fails the build if an app's program does not fit below BOOT.BIN or a task's
worst-case stack does not fit. Every built image passed both ("0 needed",
every task within its stack). Numbers below are the real ARM build's.

APP.BIN: 2,367,776 bytes; program (code + data + .bss) 2,309,120 bytes at
0x20010400..0x2024e000; room lent to a card app 6.22 MiB; gui_task worst
case 10,224 of 32,768 bytes.

Card apps by program footprint, least headroom first (the ten tightest):

| App | program (bytes) | room lent |
|---|---|---|
| OLIVIA | 3,226,624 | 5.35 MiB |
| JT9 | 3,144,704 | 5.43 MiB |
| WEFAX | 3,030,016 | 5.54 MiB |
| FREEDV | 2,538,496 | 6.00 MiB |
| WINLINK | 2,505,728 | 6.04 MiB |
| NAVTEX | 2,407,424 | 6.13 MiB |
| RTTY | 2,341,888 | 6.19 MiB |
| WEATHER | 2,341,888 | 6.19 MiB |
| ARDOP | 2,325,504 | 6.21 MiB |
| PSK | 2,325,504 | 6.21 MiB |

All comfortably within budget (the smallest headroom, OLIVIA, still lends
5.35 MiB). The lightest are HAMCLOCK (1.29 MB program, 7.19 MiB lent) and
MAP (1.41 MB, 7.08 MiB).

Tightest task stacks observed (all pass; margin wanted shown):

| App | task | stack used / size | left |
|---|---|---|---|
| ROUTE | gui_task | 25,444 / 32,768 | 7,324 (3,072 wanted) |
| SSTV | kit_tx_task | 8,300 / 32,768 | 24,468 |
| (apps) | gui_task | 10,224 / 32,768 | 22,544 |
| SSTV | sstv_task | 1,376 / 8,192 | 6,816 |

ROUTE's gui_task is the deepest: `route_ui_build > search > route_file_ask
> sbx_route_work_init > memcpy`, 25,444 bytes with 7,324 left — within
budget but the tightest, worth noting if ROUTE's work area grows.
(`stack_depth` was re-run and printed only for the apps the build rebuilt
this run — SSTV, NETS, PROP, ROUTE; the build enforces the check for all
32 built images, so the rest passed too, just without a printed line.)

## Pre-existing ARM build failures (NOT fixed here — they belong to other
sessions' apps)

Three new beta.4 apps fail the ARM build on `cloud/b4-integration`. They
build in the simulator (its include set is broader) but not for the radio,
so as it stands they cannot ship as card apps. Each is in another session's
app, so this is reported, not fixed (per docs/cloud/BETA4_APPS.md). The
cause and the one-line fix:

1. **AWARDS** — `apps/awards/awards_card.c:18` does `#include "rtos.h"`, but
   `rtos.h` exists only as the host-test stub (`tests/host/rtos.h`); the real
   ARM firmware has no `rtos.h` (it uses `FreeRTOS.h` / `task.h`). The app
   should include the real headers it needs instead of `rtos.h`.

2. **PACKET** — `apps/packet/packet_rx.c:10` does `#include "modes.h"`, but
   the ARM app rule adds `-Imodes` only for the files that already need it
   (`src/Makefile`: pocsag_rx.o, ais_rx.o, dpmr_rx.o, p25t_run.o, ...). It
   needs the same one line: `$(OUT)/obj/apps/packet/packet_rx.o: CFLAGS +=
   -Imodes` (added in PACKET's "Register" change).

3. **MESSAGES** — links fine, but `stack_depth` is given
   `--call messages_ui_build` (from MESSAGES's `_CALLS` in `apps/pages.mk`)
   and that function is not in the image (`stack_depth: no function
   messages_ui_build`). The `_CALLS` name and the app's real top function
   must match.

## What was NOT run / limits

- **No radio.** Everything is the simulator and the host build.
- The ARM build did not finish the card (the three failures above stop it
  before anything is laid out), but APP.BIN, BOOT.BIN and 32 app images did
  build, which is where the memory and stack numbers come from.
- `detect_leaks` only truly runs on the sanitizer build (`--san`); on the
  plain build the option has no effect, so the authoritative leak check is
  `soak_pages.py --san` and `soak_apps.py --san`.
- `mkfs.fat` and `mtools` are needed for the simulator's card (and so for
  `card out`/`card in`); if they are absent the simulator runs with no card
  and the soak exercises only the no-card paths.

## How to carry this further on the radio

1. Load a build on the radio and run the nightly UI self-test; it already
   opens every page and app. Watch `info`'s heap-free over a long session.
2. After the three ARM build failures are fixed, build the card and confirm
   every app opens, runs and EXITs, with heap-free returning between opens
   (each card app is a fresh process, so this should hold by construction).
3. Leave the radio on a page (or a card app) for hours and confirm the heap
   and the LVGL pool do not creep.
