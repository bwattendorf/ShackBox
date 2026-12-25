# b4-merge-2: merging the finished beta.4 cloud branches

Branch `cloud/b4-merge-2`, from `origin/cloud/b4-integration`. One tested
branch that folds the finished beta.4 cloud branches together. Nothing here
has been tried on a radio. Commits are authored **and** committed as
`local <local@localhost>` (checked with
`git log --format='%ae %ce' origin/beta4..HEAD | sort -u` before each push:
only `local@localhost local@localhost`).

## What this session did

1. Built and tested `cloud/b4-integration` first (it had not been), and
   fixed the one real failure it carried.
2. Merged, one at a time with `git merge --no-ff` in the asked order, the
   finished branches that have a `docs/cloud/<name>.md` report.
3. After every change: resolved the shared-list conflicts by keeping both
   sides, regenerated the generated files, and checked the invariants
   (no two apps share a page number, line or file; every icon case ends in
   `break`; every app has a tile in its section and its own icon; the
   32,768-byte floor and the 64-app limit).

## Branches: merged or not

| Order | Branch | Merged | Conflicts | Notes |
|---|---|---|---|---|
| 1 | b4-notes | yes | none | release notes (docs only) |
| 2 | b4-manual | yes | docs/MANUAL.md | kept both: integration's CUBESAT/P25 sections + the overview |
| 3 | b4-languages | yes | none | de/es/fr card files only |
| 4 | b4-first-steps | yes | none | QUICK_START.md (docs only) |
| 5 | b4-site-apps | yes | none | site Apps page |
| 6 | b4-review-web | yes | none | report only |
| 7 | b4-review-aprs | yes | none | report only |
| 8 | b4-review-packet | yes | none | report only |
| 9 | b4-review-webmic | yes | none | report only |
| 10 | b4-review-coldstart | yes | none | report only |
| 11 | b4-fuzz-apps | yes | none | Rust fuzz tests + Cargo.lock |
| 12 | b4-app-status | yes | none | battery/Wi-Fi on the card-app status bar |
| 13 | b4-label-fit | yes | str_en.c (regenerated) | caption fit measuring/shortening |
| 14 | b4-card-faults | yes | none | sim SD-fault injection + fox_log fix |
| 15 | b4-app-time | yes | app registration (many) | WWV card app |
| 16 | b4-app-beacons | yes | app registration (many) | BEACONS card app (NCDXF) |
| 17 | b4-app-selcal | yes | app registration (many) | SELCAL card app |
| 18 | b4-app-same | yes | app registration (many) | NWRSAME card app |
| 19 | b4-app-ale | yes | app registration (many) | ALE card app |
| 20 | b4-build-speed | yes | Cargo.toml, Cargo.lock | 14 opt-in per-app FFI crates (default byte-identical) |
| — | **b4-app-dsc** | **NOT merged** | — | excluded by the task. Since then it HAS gained docs/cloud/b4-app-dsc.md (3 commits, finished ~13:21 today); ready for a follow-up pass. |
| — | **b4-reverse-modes** | **NOT merged** | — | excluded by the task. Now has docs/cloud/b4-reverse-modes.md (3 commits, ~13:34 today); ready for a follow-up pass. |
| — | **b4-rx-tool** | **NOT merged** | — | excluded by the task. Now has docs/cloud/b4-rx-tool.md (2 commits, ~13:17 today); ready for a follow-up pass. |
| — | b4-aprs-tx, b4-wifi-roots, b4-log-core, b4-log-rules, b4-log-tq8 | **NOT merged** | — | explicitly "do NOT merge" |

Note on the three flagged branches: the task names b4-app-dsc,
b4-reverse-modes and b4-rx-tool as "had just started" and says to leave them
out. They have **since** gained their reports (written 13:17–13:34 today,
minutes before this task fired at 13:35). I honoured the explicit by-name
exclusion and left them out, but they now look finished — a short follow-up
merge pass could add them.

## Older-version / duplicate check

The older branches the task asks about are `origin/cloud/ale-rx`,
`cloud/selcal`, `cloud/nwr-same`, `cloud/dsc`, `cloud/beacons`,
`cloud/time-signal`. None of their apps (SELCAL, SAME, ALE, BEACONS,
TIME/WWV, DSC) exists in the base `b4-integration`, so nothing was added
twice. The `b4-app-*` branches **are** the final versions: `b4-app-ale`
merges `cloud/ale-rx` and `b4-app-same` merges `cloud/nwr-same` inside
themselves (see their merge commits). I merged the `b4-app-*` branches and
not the older ones, so each feature lands once.

## Card apps after the merge

39 card apps in `firmware/build.py` APPS and 39 tiles in `app/app_tiles.c`
(both ≤ the 64 limit in `app/apps.h` and the `<= 64` static assert). The
five new ones — WWV, BEACONS, SELCAL, NWRSAME, ALE — each have their own
distinct icon and a tile in a DIGITAL section: WWV under the operator's
tools (tile page 4), BEACONS/SELCAL/NWRSAME/ALE under "more decoders"
(tile page 5). `MENU_DIGI_N` is 55→56→57→58→59 as each was added, matching
`menu_digi_modes[]`. `test_menu_nav` (0 failed) checks the back path and
tile page of every new app.

## How the app-registration conflicts were resolved

Every `b4-app-*` merge conflicted on the shared lists because the branch
(based on `beta4`) and the integration (many apps ahead) both appended to
the same place. Resolution, in all cases, kept both sides, with these
special cases handled by hand or by a small regenerate step:

- `MENU_DIGI_N`: set to the true total (not "both"), checked against the
  entry count of `menu_digi_modes[]`.
- `menu_digi_tiles[][]`: a tile-row conflict is a **row merge** (the new
  app goes into a free `P_NONE` slot of the integration's row), never two
  rows — two rows overran `MENU_DIGI_PAGES` and double-listed apps.
- `menu_ui.c` draw switch: a `break;` inserted between the integration's
  last case and the branch's new case so the earlier case does not fall
  through.
- `firmware/src/ui/str_en.c`, `str_id.h`, `str_en_base.c`: regenerated with
  `python3 tools/lang.py gen` from the merged `en.txt`/`apps.txt`
  (`gen --check` passes).
- `build/site/manual/index.html`: regenerated with
  `python3 tools/manual_render.py` from the merged `MANUAL.md`
  (`--check` passes).
- `Cargo.toml` members, the ffi `c/Makefile` test lists, `pages.mk`
  `PAGE_APPS`/`PAGE_INC`, `build.py` APPS, `test_build_apps.py` sets and nm
  stubs: token unions.
- `Cargo.lock` (b4-build-speed): resolved by taking the integration lock and
  re-resolving with `cargo metadata` after the members union, so the 14
  `sbx-ffi-*` crates and the 5 app crates are all present.

## Fixes made to the integration base ("fix what fails first")

- **test_menu_nav** (commit `5da7e454`): pre-existing — the test still put
  AWARDS/MESSAGES on tile page 3 and treated `DIGITAL 7` as past the last,
  but the integration placed them on page 6 and `MENU_DIGI_PAGES` is 7.
  Updated the expectations to the merged code (no behaviour change). Was
  `7947 checks, 4 failed` in the base; now `0 failed`.
- **sim SmartBeacon stand-in** (`firmware/src/sim/fake_smartbeacon.c`,
  commit `40cc3009`): pre-existing — `app/aprs_tx.c` calls the SmartBeaconing
  library (`sbx_sb_update/reset`), which the simulator does not link, so the
  simulator did not build. Added a stand-in like the other `fake_*.c`; it
  never keys or transmits. To reconcile with `cloud/b4-aprs-tx` when that
  merges.
- **sim.mk ordering** (commit `27d56264`): pre-existing (from the label-fit
  work) — `LABELFIT_APPS` was used in the `sim:` prerequisites before it was
  defined, so `make sim` never built `CWSKIM-fit`/`WEFAX-fit` and
  `test_label_fit.py` failed. Moved the definition above the target.

## Tests run, with results

Host tools present: gcc, make, python3, cargo/clippy/rustfmt. **No ARM
compiler** (`arm-none-eabi-gcc` absent), so `python3 firmware/build.py`
(the ARM/BIN build) **did not run** — not a pass. **`mkfs.vfat` is not
installable here** (`dosfstools` has no candidate), so every SD-card-image
test fails on `!"mkfs.vfat made an image"` — an environment limit, not the
code.

- **`make -C firmware/src test`** (with the shackbox-modes host library
  built so the library-glue tests link): **3,225,440 checks, 114 failed**.
  Every one of the 114 is environment: 162 `mkfs.vfat` lines across the
  SD-card tests (test_fat 57, test_transfer 15, test_memory, test_settings,
  test_sdcard, test_recfile, …) and two ASan-runtime-ordering failures
  (test_meter_draw, test_layout_mem). None is a code regression from the
  merges. `test_menu_nav` now passes (was the one real base failure).
  `test_lang_card` is in the set but fails here on `mkfs.vfat` before it
  can reach its `LANG_MEM(0) < LANG_ARENA/8` check — that check is owned by
  another chat (b4-lang-size); not touched.
- **`cargo clippy --workspace --all-targets -- -D warnings`**: **pass**
  (exit 0), including the 5 new app crates and the 14 new `sbx-ffi-*`
  crates.
- **`cargo fmt --check`**: **pass** (exit 0).
- **`cargo test`** (merge-relevant crates): the five new app crates
  **wwv, ncdxf, selcal, nwrsame, ale** — all pass, 0 failed; **fuzzkit**
  (b4-fuzz-apps' apps_b4/p25_phase2/packet_axsw) — 10 passed, 0 failed;
  **shackbox-ffi --lib** — 223 passed, 0 failed. The full
  `cargo test --workspace` did **not** finish within this session's wait:
  one **pre-existing** integration test,
  `shackbox-ffi/tests/xara_arena.rs::each_mode_runs_in_two_lent_spans_of_what_it_needs`,
  runs for many minutes in a debug build (it exercises the whole XARA PHY in
  lent memory, unoptimised). It is a base test, not from any merged branch,
  and it **compiles** cleanly (clippy `--all-targets` built it). Nothing
  reported a failure; the slow test was stopped, not failed. On a machine
  that can afford it, run `cargo test --workspace --release` to time it out
  of the way.
- **`cargo check -p shackbox-ffi`**: pass — the new ffi modules (ncdxf_if,
  selcal_if, nwrsame_if, ale_if, plus wwv's header) compile.
- **Simulator**: built (`make -C src sim`, after the two sim fixes above).
  `tools/test_sim_all_pages.py`: **1341 checks, 0 failed** — every page the
  radio's `ui open` knows opens in the simulator without a crash, the new
  app pages included. `tools/test_label_fit.py`: **99 checks, 0 failed**.
  `tools/test_sim_apps.py`: 684 checks, **2 failed**, both pre-existing and
  unrelated to the merged branches (see below).
- **Simulator pictures**: WWV, SELCAL and BEACONS each render with
  `fit: 0 faults` (no label off-screen or overlapping). The screens look
  right (receive-only, made-up calls, the new status bar). NWRSAME and ALE
  are Rust-library card apps the simulator cannot build (same limit as
  FreeDV/JS8: there is no `NWRSAME-sim`/`ALE-sim`), so their screens are
  covered by their host tests (`test_nwrsame_app`, `test_ale_app`) and are
  a radio step. The DIGITAL tile menu renders with the new tiles and icons.

## Pre-existing failures reported, not fixed here (unrelated to the merges)

These are in integration apps I did not merge; the real app branches
(e.g. `b4-packet`) are separate work, so I report rather than edit them:

- `tools/test_sim_apps.py` — **PACKET**: the caption `PKT_9600_NOTE`
  ("9600 needs a wide discriminator (not yet)") is too wide for its key.
  Pre-existing lang string; shorten it (and `ja.txt`) with the PACKET work.
- `tools/test_sim_apps.py` — **AWARDS**: no `sim/scripts/app_awards.txt`.
  Pre-existing gap; the AWARDS app needs its own sim script.
- `test_lang_card` LANG arena overflow: owned by b4-lang-size.

## Not run / not done

- The ARM build and the on-card BIN images (`python3 firmware/build.py`):
  no ARM compiler here.
- Nothing was run on a radio. Every new transmit path stays as the branches
  left it, behind `tx_guard`; `test_tx_paths` is unchanged. The new apps
  are all receive-only.

## To test on the radio (next)

A full ARM build of this branch, then on the radio: start-up, `put` over
USB, the screen self-test walking every page, and each new card app
(WWV, BEACONS, SELCAL, NWRSAME, ALE) opened from its DIGITAL tile — each
receive-only, EXIT back to its section. The per-app radio steps are in each
branch's own `docs/cloud/*.md`.
