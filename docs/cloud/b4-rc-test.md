# cloud/b4-rc-test: testing the beta.4 release candidate as a whole

Branch `cloud/b4-rc-test`, from `origin/cloud/b4-rc`. No radio here, so every
result below is on the PC (host tests, the screen simulator, the ARM build);
nothing was tried on a radio and no transmit path was touched. tx_guard, the
power cap, the SWR trip, PA protection, the band plan, the watchdog, Transmit
OFF at power-on, `RAM_MARGIN` and every stack margin are unchanged, and
`tools/test_tx_paths.py` stays as strict (it passes).

## Toolchain in this environment

- Rust 1.97.0 (the repo's `rust-toolchain.toml`), target `armv7a-none-eabihf`.
- ARM C: `arm-none-eabi-gcc` **13.2.1** from Ubuntu, not the pinned
  `9-2020-q2`: the pinned one is fetched from Arm's site, which the cloud
  proxy does not allow, so `build.py` ran with `--system-gcc`. gcc 13 clones
  functions (`refr_obj.part.0`) where 9-2020 did not; see the `stack_depth`
  fix below.
- `dosfstools` + `mtools` (the simulator's FAT card), `node` 22, Python 3.13.
- The SHARC compiler is **not** available: `build_dsp` tries to *compile the
  SHARC gcc from source* (va3bpf/sharc-toolchain), which needs 32-bit glibc
  headers (`gcc-multilib`); they are not installed, so `DSPPROG.BIN` can not
  be built here. Everything else built.
- The C-interface test needs `modes.h` from va3bpf's upstream Open705 (MIT),
  which CLAUDE.md says to clone at `../Open705`; it was shallow-cloned for the
  test. No GPL/Icom/decoded content was read.

## Results

| Check | Result | First cause of each failure | Fix commit |
|---|---|---|---|
| `cargo fmt --all --check` | **PASS** after fix | `crates/ale` + its ffi glue committed unformatted | `a50fced1` |
| `cargo test --workspace --release` | **3556 passed, 0 failed** (exit 0) | — | — |
| `cargo clippy --workspace --all-targets -- -D warnings` | **PASS** (exit 0, 0 warnings) | — | — |
| `make -C crates/shackbox-ffi/c test` | **PASS** (exit 0) | needed `../Open705` for `modes.h` (cloned) | — |
| `make -C firmware/src test` (fresh `SBX_MODES_LIB`+`SBX_MODES_HOST_LIB`) | **19,198,670 checks, 2 failed** — the 2 are environmental (below), the 8 real failures fixed | `test_menu_nav` (2): stale CODE PLUG slot/row after the tile repack; `test_sd_layout` (4) + `test_shackbox_setup` (1): `SHACKBOX/DSC` missing from the PC folder lists | `1b08ee16`, `e43d0ea2` |
| &nbsp;&nbsp;↳ `test_meter_draw`, `test_layout_mem` | env only (status 86) — **pass under `LD_PRELOAD=libasan.so`** | this container's gcc-13 links libasan second ("ASan runtime does not come first"); not a ShackBox defect | — (environment) |
| `make -C firmware/src soak` | **187 checks, 0 failed** (exit 0) | — | — |
| every `firmware/tools/test_*.py` | **all pass** | `test_app_exit`: regex missed apps whose image rule wraps `$(sort ...)` (5 apps silently skipped); `test_format_subset`: `ale_app.c` used `%-10s` (`-` flag absent from `vformat`) | `47141327`, `99327c3a` |
| every repo `tools/test_*.py` | **all pass** (`test_workflows` fixed on Bruce's go; 1 not-run below) | `test_manual_render`: committed `build/site/manual/index.html` stale after MANUAL.md edits | `a09ced6d` |
| &nbsp;&nbsp;↳ `tools/test_workflows.py` | **25/0 pass** (was 5 failed, PRE-EXISTING) | `ci.yml` used the third-party `Swatinem/rust-cache@v2` and three `actions/checkout` steps kept the token; present before the beta.4 merges. Fixed on Bruce's go (reply "do the suggested fix"): cache action → GitHub's own `actions/cache@v4`, `persist-credentials: false` on the three checkouts. Branch-only; `pages.yml` already passed and is untouched | `a73f95c1` |
| &nbsp;&nbsp;↳ `tools/test_site_real.mjs` | **not run** | needs a release zip and an Icom `.dat` package (off-limits / unavailable) | — |
| `node web/test/*.test.js` | **15/15 pass** | `mapmake.test.js` builds `mapbake` via cargo; ran once the workspace build freed the cargo lock | — |
| `tools/site_test/*.mjs` | **all pass** (`test_site_real` not run, as above) | — | — |
| `test_sim_all_pages.py` plain / `--san` | **1365 / 0** both | — | — |
| `test_sim_apps.py` plain / `--san` | **735 / 0** both | AWARDS had no script; DPMR's harmless ODR under `--san`; PACKET's 9600 note and ROUTE's tuned note too wide for the 280 px `kit_note` box | `8fa8d7d8`, `46b730d9`, `2a74b229`, `42b0895a` |
| `test_sim_card_faults.py` plain / `--san` | **PASS** (was 461 failed) — `--san` full run 3281/0 | two `card`-command handlers in `sim_common.c` (the first shadowed the fuller one → every fault "not understood: card", status 1); then MESSAGES needed more EXIT presses to unwind its modal views | `432785c2`, `ac00af9f` |
| `test_menu_tiles.py` (icons/sections/page numbers/tiles) | **615 checks, 0 failed** | — (no duplicate tiles, page numbers or icons; every app has an icon and a section) | — |
| `test_sim_fit / station / hamclock / link / theme_style / filters`, `test_label_fit`, `test_ui_open` | **all pass** | CWSKIM-fit did not link (`stn_touch`/`kit_station` undefined) — `make sim` failed there | `2859fad1` |
| `python3 firmware/build.py` (every app) | **BOOT.BIN + APP.BIN + all 40 app images built**; `DSPPROG.BIN` NOT built | APP.BIN first failed the `stack_depth` check (gcc-13 `refr_obj.part.0` not matched by `--deep refr_obj`); after that fix all 40 apps built. DSP needs the SHARC toolchain (unbuildable here) | `dd9def6b` |

The 40 apps built: ACARS, AIS, ALE, ARDOP, AWARDS, BEACONS, CUBESAT, CWSKIM,
DPMR, DSC, DXC, FOX, FREEDV, HAMCLOCK, HELL, JS8, JT9, MAP, MESSAGES, MORSE,
NAVTEX, NETS, NWRSAME, OLIVIA, P25TRUNK, PACKET, POCSAG, PROP, PSK, ROUTE,
RTTY, SAT, SELCAL, SSTV, WEATHER, WEFAX, WINLINK, WLGW, WWV, XARA (no app was
dropped for a missing library symbol).

## Merge-join problems found (≈45 branches joined into b4-rc)

Each was a join gone wrong, found and fixed:

- **CWSKIM used the station widget but its label-fit link list did not** —
  `cwskim_app.c` taps a spot to open the station page (`stn_touch`,
  `&kit_station`), so `make sim` failed at `CWSKIM-fit` (undefined symbols).
  Stood them in in `sim/label_fit.c` as the decoders already are (the station
  page has its own fit test). `2859fad1`
- **Two `card` script commands in `sim_common.c`** — a soak branch and the
  card-faults branch each added one; the first matched and fell to usage for
  anything else, so the fuller handler was dead and every fault scenario
  exited "not understood: card". Merged into one. `432785c2`
- **`SHACKBOX/DSC` in `sd_paths` but not the PC folder lists** — the DSC app
  added the folder to the firmware but not to `tools/card_folders.txt` or
  `shackbox_setup.py`, so `test_sd_layout` went off by one. Added to both.
  `e43d0ea2`
- **`test_menu_nav` not updated for the tile repack** — beta.4 added DIGITAL
  tiles, so the tools page now reads `… PRESETS, WWV, CODE PLUG`; WWV took
  slot `[3][6]` and CODE PLUG moved to `[3][7]` (flat row 44→60). The grid is
  internally consistent (`test_menu_tiles` passes); only the hardcoded test
  positions were stale. `1b08ee16`
- **`crates/ale` landed without the checks** — unformatted (`cargo fmt`
  failed) and `ale_app.c`'s `say()` used the unsupported `%-10s`/`%-5s`
  (a crash risk: `vformat` would misread later args). `a50fced1`, `99327c3a`
- **`test_app_exit` regex** missed the 5 own-screen apps whose image rule is
  `$(sort $(call objs,…))`, silently skipping their EXIT checks. `47141327`
- **MANUAL.md re-rendered output stale** — the merged apps added sections but
  `build/site/manual/index.html` was not regenerated. `a09ced6d`
- **AWARDS had no simulator script** (`app_awards.txt`), so `test_sim_apps`
  failed for it; added, with a made-up `APPLOG.ADI` (fictional calls). `8fa8d7d8`
- **PACKET and ROUTE notes too wide** for the 280 px `kit_note` box (EN + JA),
  wrapped. `2a74b229`, `42b0895a`

Things specifically looked for and **not** found: no app listed twice in
`build.py`/`pages.mk` (40 unique), no two apps on one page number or tile or
icon (`test_menu_tiles` 615/0), no app without an icon or section, no run-on
Makefile recipe, no list entry lost, and no obvious switch fall-through in the
sources read.

## Toolchain-robustness fixes (not RC code defects, but they blocked the build here)

- `stack_depth.py`: a `--deep` bound (e.g. `refr_obj=16` for LVGL's redraw
  recursion) now matches through gcc clone suffixes (`.part`/`.constprop`/
  `.isra`/`.cold`), so the gui task is bounded under gcc 13 as it was under
  9-2020. No margin or bound value changed; a genuinely unbounded recursion
  still fails. `dd9def6b`
- `test_sim_apps.py --san`: set `detect_odr_violation=1` (as
  `soak_apps.py` already does) so the deliberate identical-duplicate
  `dv_voice` (kit_voice + m17, linked `-z muldefs`) is not flagged. `46b730d9`
- `test_sim_card_faults.py`: press EXIT enough times to unwind a modal app
  (MESSAGES) before checking it handed back once. `ac00af9f`

## What was NOT run, and why (a check that did not run is not a pass)

- **`DSPPROG.BIN` / the SHARC build** — the SHARC toolchain compiles gcc from
  source and needs 32-bit glibc headers not present here. BOOT.BIN, APP.BIN
  and all 40 app images build; the DSP program does not. Needs a machine with
  the SHARC toolchain (or `gcc-multilib` to build it).
- **Anything on a radio** — no radio in this environment. Start-up, receive,
  transmit, the screen self-test on hardware: not done.
- **`test_meter_draw` / `test_layout_mem` inside `make test`** — they abort
  with "ASan runtime does not come first" (gcc-13 library order in this
  container), exit 86. They **pass under `LD_PRELOAD=$(gcc -print-file-name=libasan.so)`**
  (18/0 and 33/0), so this is the container, not ShackBox.
- **`tools/test_workflows.py` (was 5 failed — now fixed on Bruce's go)** —
  `ci.yml` used a third-party action (`Swatinem/rust-cache@v2`, twice) and
  the three `actions/checkout` steps kept the checkout token. Pre-existing
  (the beta.4 merges only added a test-run step to `ci.yml`). Bruce's reply
  "do the suggested fix" authorized the documented fix, so applied on this
  branch only: `Swatinem/rust-cache@v2` → GitHub's own `actions/cache@v4`
  (caching `~/.cargo/{registry,git}` and `target`, keyed on `Cargo.lock`),
  and `persist-credentials: false` added to the three `actions/checkout`
  steps (format, clippy, rust-and-c-tests). `test_workflows.py` now 25/0,
  both workflow files parse as YAML. `pages.yml` already passed and is
  untouched. CI only reads the repo and runs tests (never pushes), so
  dropping the persisted token is safe; caching is an optimization, so the
  action swap does not change what CI verifies. Not run on GitHub's runners
  from here (no CI trigger on this branch without a push to a watched ref).
- **`test_site_real.mjs`** — needs a release zip and an Icom `.dat` package
  (off-limits / not present).
- **The pinned `9-2020-q2` ARM toolchain** — not fetchable through the cloud
  proxy; used system gcc 13.2.1 instead (the reason for the `stack_depth`
  clone-suffix fix). The release should still be built on the pinned
  toolchain.

## How to reproduce on a full machine

1. `cargo test --workspace --release`, `cargo clippy --workspace
   --all-targets -- -D warnings`, `cargo fmt --all --check`.
2. Build the libraries from THIS branch: `cargo build --release -p
   shackbox-ffi` (host) and `--target armv7a-none-eabihf` (ARM); point
   `SBX_MODES_HOST_LIB` / `SBX_MODES_LIB` at them.
3. `make -C crates/shackbox-ffi/c test` (with `../Open705` cloned);
   `make -C firmware/src test`; `make -C firmware/src soak`.
4. `python3 firmware/build.py` with the SHARC toolchain present, to also
   build `DSPPROG.BIN`, then load the card on the radio for the real tests.
5. `make -C firmware/src sim` and `sim SAN=1`, then
   `test_sim_all_pages.py`, `test_sim_apps.py`, `test_sim_card_faults.py`
   (plain and `--san`).
6. `node web/test/*.test.js`; the `tools/` and `tools/site_test/` tests.
