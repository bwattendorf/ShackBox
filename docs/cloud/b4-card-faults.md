# cloud/b4-card-faults: every app under SD-card faults

Branch `cloud/b4-card-faults`, from `origin/beta4`. The job (beta.4 cloud
work): run every card app in the simulator under SD-card faults — no card, a
full card, a card pulled out during use, and empty / huge / damaged files —
and prove each one gives a plain message and never hangs or crashes; fix what
fails, failing-test-first, in error handling only, touching no safety path.

## What it does

### 1. Fault injection in the simulator (test harness, no faked behaviour)

- `tests/host/host.c`, `host.h`: two new hooks beside the existing one-shot
  card-error hooks — `host_card_all_write_fail(int)` (every write returns the
  card error) and `host_card_all_read_fail(int)` (every read does). They are
  consulted in the host card's own `sd_read`/`sd_write`, so the firmware's
  real error paths run; nothing is stubbed. Cleared by `host_card()`.
- `sim/sim_common.c`: a `card` script line and a `-c none` boot, shared by
  ShackBox's simulator and every card app's:
  - `card out` — the card pulled out: gone, so every read and write fails and
    `sd_card_present()` is 0.
  - `card in` — a good card back.
  - `card writefail` — a full, write-protected or dying card: writes fail.
  - `card readfail` — a card gone bad: reads fail.
  - `card ok` — the faults cleared, the card well again.
  - `-c none` — boot with no card at all, so the start code, the settings and
    the app meet a missing card from the first read.
- `firmware/docs/SIMULATOR.md`: the `card` line and `-c none` documented in
  the Scripts table.

### 2. The per-app test: `tools/test_sim_card_faults.py`

For each app in `src/apps/pages.mk` and each of five scenarios (`nocard`,
`out`, `writefail`, `readfail`, `badcard`) it builds a script of: open the
app, inject the fault, then the app's own script (`tools/test_sim_apps.py`,
so the same touches that read and write the card), then EXIT. It checks the
run did **not**:

- hang (a 180 s timeout per run),
- crash (a non-zero exit status; and, with `--san`, any AddressSanitizer or
  UBSan report),

and that every screen is **laid out** (no key off the screen, no text over
text — the AIS radar ring the baseline already tolerates excepted) and **not
blank** (a plain message, never an empty page), and that EXIT hands back to
ShackBox once.

`badcard` boots `-c` a copy of `sim/card` whose data files are made empty,
huge (8 MB, bigger than any app's read buffer) or damaged (random, non-UTF-8,
truncated) — spread over the files the apps read (`DAMAGE` in the tool). The
sanitizer run disables ASan's odr-violation detector, because the per-app
simulators link the mode files with `-Wl,-z,muldefs` (merging their tentative
`dv_voice` globals as the ARM build's common symbols do); that merge is a
build choice, not a runtime bug, but ASan reports it at start-up.

## The one bug found and fixed

**FOX, `fox_log.c` — undefined left shift of a negative position.**
`fox_dist` and `fox_bearing` scaled the east/north offsets up by 2^20 with a
left shift, but east (or the sign-flipped north) can be negative, and shifting
a negative value left is undefined in C. The SAN=1 run of the FOX app caught
it (`fox_log.c:174, 187, 188`). Fixed by multiplying by 2^20 instead — same
value, no undefined behaviour (the same fix the repo made for `dig_half.c`).
It is in FOX's receive-only distance/bearing maths; no transmit, safety or
card path is touched.

Failing-test-first: `test_fox_log` now builds with AddressSanitizer and UBSan
(`TEST_SRC_fox_log` in `src/Makefile`) and a new `test_signs` case exercises
`fox_dist`/`fox_bearing` over every sign of east and north. It aborts on the
old code (UBSan error at line 188) and passes on the fix.

This UB is not card-fault-specific — it fires on normal FOX use too — but the
card-fault run under the sanitizer is what surfaced it, and the repo's rule is
to fix a negative-shift UB found by SAN=1 with a SAN test.

## Screens (what a fault looks like)

- SAT with an 8 MB `TLE.TXT`: `W sat TLE.TXT: 8388534 bytes, past 49152`, the
  page stays, no hang.
- NAVTEX with the card pulled: `W navtex \SHACKBOX\NAVTEX not made (card
  error)` and `W set not saved: card error`; it keeps decoding, EXIT clean.
- MORSE with a damaged/empty book: its own "file refused" note; no crash.
- Every app under every scenario: a laid-out, non-blank page and a clean EXIT.

## Files

- `firmware/src/tests/host/host.c`, `host.h` — the two failure hooks.
- `firmware/src/sim/sim_common.c` — the `card` line and `-c none`.
- `firmware/src/apps/fox/fox_log.c` — the UB fix.
- `firmware/src/tests/test_fox_log.c` — the failing-first SAN test.
- `firmware/src/Makefile` — `TEST_SRC_fox_log` sanitizers.
- `firmware/tools/test_sim_card_faults.py` — the per-app card-fault test.
- `firmware/docs/SIMULATOR.md`, `docs/MANUAL.md` — documentation.

No app, settings byte, kit call, icon, menu section, page number, language
file or any shared list changed. No transmit path, `tx_guard`, power cap, SWR
trip, PA protection, band plan, watchdog, `RAM_MARGIN` or stack margin
touched. `test_tx_paths` is as strict as before.

## Exact test results (in this machine)

The 18 card apps on `beta4` (`src/apps/pages.mk`): ACARS, AIS, ARDOP, DPMR,
FOX, HELL, MORSE, NAVTEX, OLIVIA, POCSAG, PSK, RTTY, SAT, SSTV, TEMPLATE,
WEATHER, WINLINK, WLGW.

Normal build (`make -C src sim`), per scenario — all `385 checks, 0 failed`:
nocard, out, writefail, readfail, badcard.

Sanitizer build (`make -C src sim SAN=1`), per scenario — after the FOX fix,
all `385 checks, 0 failed`: nocard, out, writefail, readfail, badcard. (Before
the fix: FOX reported the negative-shift UB under every scenario that runs its
log.)

Regression checks that ran and passed here:

- `test_fox_log` under AddressSanitizer + UBSan: `1513 checks, 0 failed`.
- Card C tests (they use the host card heavily, so prove the host.c hooks are
  safe): `test_fat` 1473/0, `test_sd` 4/0, `test_recfile` 309/0,
  `test_log_card` 167/0, `test_fox_card` 135/0.
- Transmit/safety C tests, unchanged by this work: `test_tx_enable` 1477/0,
  `test_guard` 42/0.
- `tools/test_sim_apps.py` (every app opens normally, after the sim changes):
  `437 checks, 0 failed`.

## Not done / not tested (honest)

- **No radio.** Everything is in the PC simulator. Not tried on a radio.
- **ARM build, Rust workspace, clippy, rustfmt, `test_stack_depth`, the
  sim all-pages `--san` run and the whole `make -C src test` did NOT run in
  this machine**: there is no `arm-none-eabi-gcc` and no `cargo`/`rustc` here,
  and the full `make test` target also runs network/tool tests that hang
  here. I ran the C tests directly instead (above). A check that did not run
  is not a pass; the host C tests I ran, and the card-fault suite, did run.
- **The cloud/b4-* feature apps are not covered.** NETS, MAP, CUBESAT,
  P25TRUNK, PACKET, AWARDS, PROP, MESSAGES, ROUTE and DX CLUSTER live on their
  own branches and are **not merged into `beta4`**, so they are not in this
  simulator build and I did not merge them (the rules keep each session to its
  own branch). `test_sim_card_faults.py` reads `src/apps/pages.mk`, so it
  covers each of those apps automatically the moment it lands on `beta4`.
- **A genuine FAT `E_FULL` (every cluster used) is approximated** by
  `card writefail` (every write fails). The write-failure message is the same
  an app shows for a truly full card; I did not exhaust the FAT's free
  clusters in RAM. The apps' save paths are exercised and report the error.

## Steps to test on the radio (for Bruce)

Card faults themselves are hard to force by hand, but the behaviour to confirm:

1. Start ShackBox with **no SD card** in the slot: the start screen and the
   menus come up with a plain "no card" note, nothing freezes.
2. Open each app that reads a card file (SAT, MORSE, WEATHER, the DV/code-plug
   pages) with a card whose file is **missing or damaged** (rename or truncate
   it on a PC): each shows its own note, never a blank page or a crash.
3. With a **write-protected** card (the micro-SD adapter's lock tab), run an
   app that saves (NAVTEX/ACARS/AIS/POCSAG logging, FOX logging, a settings
   change): it should say it could not save and keep running.
4. Put a good card back and open the same page: it works again.
5. FOX: run a hunt and read the distance and bearing to a made-up fox at a
   point south and west of you (negative east/north); the numbers are sane
   (this is the path the UB fix is in).
