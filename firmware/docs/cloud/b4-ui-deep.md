# b4-ui-deep: a deep regression test of the whole UI

Branch `cloud/b4-ui-deep`, from `cloud/b4-integration`. No radio: everything
here is in the screen simulator (docs/SIMULATOR.md). Nothing transmits.

## What it is

A deep pass over the whole ShackBox user interface, to run on a release
candidate. It extends the simulator tests rather than keep a list of its
own: the pages come from the radio's `nav` line (`app/menu_nav.c`), so a
page added to the radio is covered the next run and a page no name opens
fails. The new tool is `tools/test_sim_ui_deep.py`; it reuses
`tools/test_sim_all_pages.py`'s PNG reader, blank rule and sim runner so the
two stay in step.

It runs in parts so several run at once:

    python3 tools/test_sim_ui_deep.py --part inputs --out /tmp/ui_in
    python3 tools/test_sim_ui_deep.py --part fit --ja-card JA --out /tmp/ui_fit
    python3 tools/test_sim_ui_deep.py --part states --out /tmp/ui_st
    python3 tools/test_sim_ui_deep.py --part walk --san --seed 1 --steps 500
    python3 tools/test_sim_ui_deep.py --part report --baseline APPROVED \
            --new /tmp/ui_fit --report /tmp/ui_diff.html

`--part all` runs inputs, fit, states and walk one after another.

- **inputs** — on every page the radio knows (107 names, 96 pages): `fit`
  (text off the screen, covered or overlapping), then every hardware key,
  each dial both ways, and a grid of 49 touches (the four corners, the edge
  mid-points, the gaps between buttons and a coarse interior grid), then
  `fit` again, then EXIT from every depth until the radio's screen is
  reached. A crash, a refused script line or a page EXIT cannot leave is a
  fault; each `fit:` line is collected as a finding. 75 inputs a page.
- **fit** — every page in each built-in theme (Classic, Night, Contrast,
  Phosphor): `fit` and a shot of each, so a label that fits in one theme but
  not another is seen. The theme is stepped on SET > Display as
  `sim/scripts/themes.txt` does and applies live. Japanese: see "Not run".
- **states** — a page set (FT8, CLOCK, SET, DISPLAY, SCAN, MEMORY, APPS,
  DIGITAL, CW, RTTY, DMM, RPT DIR, BATTERY, GPS) under the states a script
  can set: no card (an empty card folder), no GPS (`gps off`), receiving
  (`busy all` and a digital call), a long call sign (`ft8 call
  K1ABCDE/QRP`, 11 chars), and the dials at their extremes. Each: open,
  `fit`, not blank, no crash.
- **walk** — random walks from a printed seed, each step a random key, touch
  or dial, under the AddressSanitizer/UBSan build (`--san`). A crash or a
  sanitizer report fails; the walk's inputs are written to
  `walk_seed<seed>.txt` so a fault repeats.
- **report** — one HTML page (`--report FILE`) with, for each shot that
  differs from an approved baseline (`--baseline DIR`), the old, the new and
  their per-pixel difference side by side. The baseline is kept outside the
  repository (a full set of the 107 shots is ~41 MB), so it is not committed;
  the maintainer approves an RC's shots once and compares later runs to them.

## A fix this needed: the simulator did not link on the base branch

`cloud/b4-integration` did not build the simulator: `app/aprs_tx.c` calls the
SmartBeaconing library (`sbx_sb_update`, `sbx_sb_reset`, a Rust crate FFI,
`shackbox_smartbeacon.h`) and no simulator stand-in defined them, so the link
failed. Added `src/sim/fake_smartbeacon.c`, the smallest stand-in (the same
mechanism `tools/test_sim_link.py` exists for): it returns "never due" from
`sbx_sb_update`, which matches the simulator's rule that nothing transmits.
The real decision maths stay in the crate and are tested there
(`src/tests/test_aprs_tx.c`). This is a simulator-only file (`sim.mk` globs
`sim/*.c`); it is not in the ARM or host build and changes no radio behaviour.

## Exact results (2026-12-25, this machine)

Simulator built: `make -C src sim` → 0; `make -C src sim SAN=1` → 0.
Card: `dosfstools`/`mtools` installed, so the FAT card image is built and the
card pages show their canned data.

| run | checks | failed |
|---|---|---|
| `test_sim_ui_deep --part inputs` (107 pages, 8025 inputs) | 429 | 0 |
| `test_sim_ui_deep --part fit` (107 pages x 4 themes) | 10 | 0 |
| `test_sim_ui_deep --part states` (5 states x 14 pages) | 196 | 0 |
| `test_sim_ui_deep --part walk --san --seed 1/2/3 --steps 500` | 2 each | 0 |
| `test_sim_all_pages` (the existing reach/EXIT/blank test) | green | 0 |
| `test_sim_all_pages --san` (every page, ASan/UBSan) | 1281 | 0 |
| `test_tx_paths` (unchanged by this branch) | 56113 | 0 |
| `test_stack_depth` (unchanged by this branch) | 132 | 0 |

Covered: **107 page names (96 pages), 8025 inputs, 5 states, 4 themes, 3
sanitised random walks of 500 steps.** `fit` reported **0 faults** on every
page in every built-in theme. No page crashed, no EXIT failed to reach the
radio's screen, no script line was refused, and no AddressSanitizer or UBSan
report was raised on any page or walk.

The `report` part was checked end to end on a demonstration (Classic as the
approved set, Night as the candidate): 9 of 107 shots flagged as changed, the
HTML written with old/new/difference for each.

## UI faults found

None. This pass found no cut-off or overlapping text (0 `fit` faults), no
dead or crashing page, no EXIT that could not return, and no sanitizer
report. There is therefore nothing to list-and-not-fix for this pass. (A
future run that does find a fault prints it as `[page] fit: ...` and leaves a
`_open.png`/`_after.png` pair in `--out` to repeat it; the random walks leave
`walk_seed<seed>.txt`.)

## Not run, and why (never counted as a pass)

- **Japanese layout.** The simulator cannot show Japanese. The language
  applies only at the next start (`app/display_ui.c`) and the simulator
  remakes the card at every start with no persistent restart
  (docs/SIMULATOR.md), so a `LANG.TXT`/`LANG.FNT` card alone leaves the UI in
  English (checked: the SET page stayed English). `ja.txt`'s strings and
  their `%` conversions are checked at load by `src/ui/lang.c`; the Japanese
  layout itself is a radio step (below). The `--ja-card` option is kept and
  reports this rather than passing an English tour as Japanese.
- **Settings kept across a restart.** Same reason: the simulator's card is
  fresh each start and is never written back. A radio step.
- **The card apps' own input storm.** The 27 card apps (19 `PAGE_APPS`, 7
  `TX_PAGE_APPS`, `TEMPLATE`) each have their own `*-sim` and are opened,
  layout-checked and EXIT-checked by `tools/test_sim_apps.py`; the deep input
  storm over each app is future work, not done here.
- **Real touch-target sizes, the LCD's gamma and viewing angle, low
  battery, a full or fake-capacity card, Wi-Fi join, and the states the
  hardware fakes fix** (`src/sim/fake_hw.c`: Bluetooth on, Wi-Fi off,
  7.8 V): not drivable from a script. Radio steps.
- **Swipes and drags** on the map and scope: only point touches here (the
  script's `ui touch` is a down-and-up at one point).
- **The ARM build** (`python3 firmware/build.py`): no `arm-none-eabi-gcc` on
  this machine, so it did not run. This branch adds only a simulator file, a
  Python tool and docs, none of which the ARM build compiles.

## Files

- `src/sim/fake_smartbeacon.c` — the SmartBeaconing stand-in (the sim-link fix).
- `tools/test_sim_ui_deep.py` — the deep test (parts inputs/fit/states/walk/report).
- `docs/SIMULATOR.md` — a "Deep UI regression" note points at the tool.
- No new settings bytes, no new card data in the repo. The Japanese test card
  (a `LANG.FNT` built from a system Noto CJK face) is made locally and not
  committed.

## The same walk on a real radio, over USB, receive only

Bruce at the radio; **Transmit OFF** (SET > Function > Transmit) and PTT Lock
on for the whole run; antenna or dummy load, never an open port; nothing
keys. Drive it over USB with `tools/ic705_update.py --cmd "..."` (the console
takes the same `ui ...` words as the simulator). "Receive still works" below
means: `smeter` moves on a known signal, `scope` returns a line that is not
all one value, and `info` shows the DSP running and the heap not shrinking.

1. **Start and baseline.** Power on (transmit starts OFF whatever was saved).
   Tune a known signal (e.g. WWV, or a local FM/NOAA channel). Record
   `smeter`, `scope`, `info` (heap free). This is the receive baseline.
2. **Every page, in turn.** For each name `ui open` knows (get the list with
   `ui open` help or the simulator's `nav`): `ui open NAME`; wait; on the
   radio's own screen check the title is right, no text is cut off or
   overlapping, the keys are fully on the screen and reachable by finger,
   and every key does something or is clearly disabled (no dead key). Press
   EXIT until the main screen is back. **After each page, re-tune the known
   signal and confirm receive still works** (`smeter`/`scope`), so a page
   that left the radio in a bad receive state is caught.
3. **Every input on a page.** On a sample of busy pages (FT8, SCAN, MEMORY,
   DISPLAY, the DV pages), press every key short and long, turn every dial
   both ways, and touch the corners and the gaps between buttons. The radio
   must not freeze or drop to BOOT.BIN; EXIT must always return.
4. **Themes and language.** SET > Display: step every built-in theme and
   confirm each page is still readable and nothing is cut off; set Language
   to the card's (Japanese), restart, and walk the main screens (main, MENU,
   DIGITAL, SET, SET > Display, FT8) confirming the Japanese text fits and no
   label overruns its box — **this is the Japanese check the simulator cannot
   do.** Set it back to English and restart.
5. **States.** No card (pull the SD): every card page shows a plain "no
   card"/"no file" message, never a crash or an empty page, and EXIT
   returns. No GPS (indoors or GPS off): the CLOCK, POTA and APRS pages say
   so and still draw. Low battery (run it down, or on a bench supply near
   6.8 V): the battery warning shows and the radio powers off cleanly before
   brown-out, not a lock-up. Receiving a digital call: the call display and
   SCANNER show the IDs.
6. **Settings kept across a restart.** Change a setting on a page (a filter,
   a display option, a mode default), note it, power off and on, and confirm
   it is kept **and nothing else changed with it** — the simulator cannot
   test this.
7. **Random walk.** Replay one of the committed walk scripts
   (`walk_seed1.txt`...) over USB with short waits, receive only, and confirm
   the radio never freezes, never keys, and returns to a normal screen; after
   it, re-check receive.
8. **Finish.** Confirm Transmit is still OFF, receive still works, and
   `info` shows the heap no smaller than the baseline (a page that leaks is
   caught across the whole run).
