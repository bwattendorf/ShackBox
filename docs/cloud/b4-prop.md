# cloud/b4-prop: the PROP card app (HF propagation estimate)

Beta.4 cloud item 3 (docs/cloud/BETA4_APPS.md): the PROP app. Built with no
radio, from `beta4`, on branch `cloud/b4-prop`. **Not tried on a radio.**

Branch `cloud/b4-prop`, last commit: see the branch tip (the push after this
file). The library it draws on, `crates/propagation` and its C interface
`sbx_prop_*` (docs/cloud/propagation.md), was already on beta4; this item
is the firmware card app that uses it.

## What it does

MENU > DIGITAL > PROP (the operator's tools section). A band-by-hour chart
of where the HF bands are likely open from the operator's grid to a region
or a typed grid. Receive and display only: it never tunes or keys, never
asks `gen_tx`, and the page adds no transmit path (`test_tx_paths` is
unchanged, still 0 failed).

- The chart is 10 bands (160 m at the bottom, up to 10 m at the top) by 24
  UTC hours. A cell is green (open, between the LUF and the MUF), amber
  (absorbed, below the daytime LUF) or grey (closed, above the MUF). A cyan
  frame marks the current UTC hour; an hour axis (0/6/12/18, UTC) runs under
  it.
- **FROM** key: the operator's grid, from SET > My Station's grid, or the
  GPS fix when none is set, or typed (the shared keypad, `ui_entry`).
- **TO** key / **MAIN** dial: steps through the regions (NE US, W US,
  Europe, UK, Japan, Australia, S America, Africa, Caribbean, Pacific, S
  Asia — our own representative grids) and a Custom choice that opens a grid
  keypad. 
- **SFI** and **Kp** keys (and **MULTI** for SFI): the 10.7 cm solar flux
  and the K index, typed in, shown under the chart with how long ago they
  were entered ("entered N min ago") or "default values" until set. No
  internet fetch (no Wi-Fi in this item).
- **PATH** key: short or long path.
- The line under the chart also gives the hour's MUF/LUF (MHz) and day or
  night at the path mid-point.

It is an estimate, labelled so on the page ("estimate" in the header, and
the manual spells it out). The real numbers come from `crates/propagation`
on the radio; see docs/cloud/propagation.md and docs/PROVENANCE.md for the
relations and sources.

## Screens

The simulator's `tools/test_sim_apps.py` script `sim/scripts/app_prop.txt`:
`prop_1_open.png` (opens, the chart filling), `prop_2_region.png` (MAIN
steps the region to Australia), `prop_3_sfi.png` (MULTI raises SFI; the age
shows "entered 0 min ago"), `prop_4_long.png` (the PATH key, long path).
All laid out with `fit: 0 faults` (nothing off the screen or over text).

## Files

New: `firmware/src/apps/prop/prop_app.c`, `prop_ui.c`, `prop_ui.h` (the app
and its page); `firmware/src/include/shackbox_prop.h` (a byte-for-byte copy
of `crates/shackbox-ffi/include/shackbox_prop.h`, as the other library
headers are copied there for the firmware build); `firmware/src/sim/fake_prop.c`
(the simulator's stand-in for `sbx_prop_*` — the real crate is Rust and is
not linked into the simulator; it is never built for the radio);
`firmware/sim/scripts/app_prop.txt`.

Shared lists (one "Register PROP" commit, added lines only): `build.py`
APPS; `src/apps/pages.mk` (PAGE_APPS, PROP_PAGE, the include path);
`app/app_tiles.c`; `fs/sd_paths.h` (SDP_APP_PROP); `app/menu_nav.c`/`.h`
(P_PROP, MENU_DIGI_N 44->45, the DIGITAL tools-section tile, the page name);
`app/menu_ui.c` (its own `I_PROP` picture and the page->picture map); the
language files (`en.txt`, `ja.txt`, `apps.txt` PROP prefix) and the
regenerated `str_id.h`/`str_en.c`/`str_en_base.c`; `tests/test_menu_nav.c`
(the mode count and PROP's way back).

## Kit calls and settings

- **Kit calls added: none.** It uses only what the kit already offers:
  `kit_page_shell`/`kit_page.h` (the page), `kit_note`, the shared
  `ui_entry` keypad, `settings_get` (the My Station grid), `gps_grid` and
  the global `gps`, `handover_peek` + `rx_clock` for the UTC, and the
  FreeRTOS tick for the "now" clock.
- **Settings bytes added: none.** The page keeps its state (FROM/TO grids,
  SFI, Kp, long path) in RAM for the session; it writes no card file and no
  settings byte. (A future version could remember them in the app's own card
  file.)

## Tests run (PC only; nothing on a radio)

All on the last commit, host gcc / Python / cargo in the cloud:

- `cargo test -p propagation --release`: 31 passed, 0 failed.
- `cargo test -p shackbox-ffi --release --lib prop_if`: 4 passed, 0 failed.
- `cargo fmt --check`: clean (no Rust was changed).
- `make -C src sim SDL=0` (the screen simulator, host gcc): `shackbox-sim`
  and `PROP-sim` both build, 0 errors, 0 warnings on the new files.
- `tools/test_sim_apps.py --only PROP`: 24 checks, 0 failed (opens, named,
  laid out, EXIT hands back once, the script's 5 shots all drawn and not
  blank).
- `tools/test_sim_all_pages.py`: 1162 checks, 0 failed — PROP opens from the
  radio's own page list and EXIT goes back to DIGITAL.
- `tools/test_build_apps.py`: 67 checks, 0 failed.
- `tools/test_menu_tiles.py`: 461 checks, 0 failed (PROP has a tile in one
  DIGITAL section, its own picture shared with no other, drawn in
  `draw_digi_icon`).
- `tools/test_tx_paths.py`: 52430 checks, 0 failed (no new way to transmit).
- `tools/test_stack_depth.py`: 108 checks, 0 failed.
- `tools/test_lang.py`: 3403 checks, 0 failed; `lang.py gen --check`: 0
  failed; `ja.txt`: 2739 of 2739 translated, 0 skipped.
- `tools/test_lang_font.py`: 280 checks, 0 failed.
- `tools/test_sd_paths.py`: 192 checks, 0 failed.
- The host C tests touching the change, built and run by hand with gcc (the
  full `make -C src test` could not finish here, see below): `test_menu_nav`
  6710 checks, 0 failed; `test_app_tiles` 542 checks, 0 failed.

## Checks that did NOT run here (so, not a pass)

- **The ARM firmware build** (`python3 firmware/build.py`). There is no
  `arm-none-eabi-gcc` in this environment and it could not be installed, so
  `PROP.BIN` was never built for the radio. The real image's RAM and the
  gui-task stack depth were therefore not measured on the ARM ELF
  (`tools/test_stack_depth.py` passed, but without the ARM `.elf` it checks
  the Makefile wiring, not the real frame). The app has no decoder task and
  only the gui-task work, so the stack is the kit's `APP_KIT_GUI_STACK`, as
  the other page apps; this still needs the ARM build and the stack check on
  the real ELF.
- **The full `make -C src test` host suite.** It needs `mkfs.vfat`
  (dosfstools) and `mtools` to build FAT card images, which are not
  installed and could not be installed, and the suite is longer than the
  shell's window here. I ran the directly-affected host C tests by hand
  instead (menu_nav, app_tiles, above); the rest of the suite was not run.
- **A Japanese screen render.** The simulator loads a translation's font
  from a FAT card, which again needs `mkfs.fat`/`mtools` (absent), so a true
  Japanese shot could not be produced. The Japanese was checked another way:
  `ja.txt` validates (0 skipped, % conversions match) and `test_lang_font`
  passes (the glyphs are covered by the card font), and the Japanese labels
  were kept short (the longest region name is ヨーロッパ, 5 characters; the
  keys are 自局/相手/SFI/Kp/経路, 短/長) so they are shorter than the
  English, which laid out with `fit: 0 faults`.

## What is not done

- Nothing has run on a radio.
- No card persistence: the FROM/TO grids and the solar numbers are not
  remembered between launches (RAM only). A small app card file could add
  this later; it was left out to avoid a shared settings byte.
- The Sun is sampled only at the path mid-point (one control point), as the
  library documents; a path across the terminator is treated by its
  mid-point's day/night.
- The solar numbers are typed by hand; a later item could fill them from the
  WEATHER page's NOAA SWPC values (over Wi-Fi), but this item ships without
  any network.

## Radio test steps (for Bruce)

1. Build the release with the apps (`python3 firmware/build.py`), load the
   card, open MENU > DIGITAL > the tools section > PROP. Check the tile has
   its own picture (a sky-wave hop) and the page opens with the chart, the
   FROM/TO/SFI/Kp/PATH keys and the legend; EXIT returns to DIGITAL.
2. With SET > My Station's grid set, confirm FROM shows it; clear it and,
   with a GPS fix, confirm FROM fills from the GPS. Touch FROM and type a
   grid (e.g. FN42); a bad grid is refused with a note.
3. Turn MAIN (and touch TO) through the regions; pick Custom and type a grid
   (e.g. QF56). Confirm the chart redraws and the header/keys update.
4. Type SFI and Kp (and turn MULTI for SFI); confirm the line under the chart
   shows the values, the age ("entered N min ago"), and the hour's MUF/LUF
   and day/night. Toggle PATH short/long.
5. Confirm it never keys: watch the TX label stays off, and `prop` on the
   USB console prints the estimate and "nothing sent". With Transmit OFF and
   ON both, nothing on this page should key.
6. Sanity-check the estimate against reality: compare the open bands it shows
   now with what SCOUT actually decodes, and with a known propagation tool;
   it is an estimate, so expect agreement in the broad pattern, not exact
   frequencies.
7. Set the clock (GPS or SET > Time Set) and confirm the "now" column (cyan
   frame) sits on the right hour; with no time set, confirm the page says so
   and still draws a default day.
8. Check it does not stall the screen: the band table fills over a few
   passes after any change; the page should stay responsive (the scope and
   touch keep working) throughout.
9. Run the Japanese build (a card with a Japanese LANG) and confirm the
   labels fit and read correctly.
