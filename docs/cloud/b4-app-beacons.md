# cloud/b4-app-beacons — NCDXF/IARU HF beacon monitor card app

Branch `cloud/b4-app-beacons`, from `beta4`. A receive-only card app that
wraps the NCDXF/IARU beacon schedule library from `origin/cloud/beacons`.
No radio was available: everything below is **PC-tested, not tried on a
radio**.

## What it does

`BEACONS.BIN`, a ShackBox page as a card app on the kit's page
(docs/APP_PLATFORM.md), modeled on the shape of `apps/navtex`. It monitors
the NCDXF/IARU International Beacon Project: eighteen beacons share five HF
bands (20/17/15/12/10 m); every ten seconds one beacon is on each band, and
the set steps round a 180-second cycle aligned to the top of the UTC hour.

The page shows, for each band, the beacon transmitting on it now (callsign
and location) and the great-circle distance and bearing to it from the
operator's place — the GPS fix, else SET > My Station's grid. A line gives
the selected band's beacon frequency, the UTC clock and the slot in the
cycle. Without a UTC time from the GPS the schedule is unknown and the page
says so; without a place the distance/bearing columns are left blank.

Interaction: a touch on a band row (or MULTI) chooses a band; TUNE sets the
**receive** frequency to that band's beacon (14.100 / 18.110 / 21.150 /
24.930 / 28.200 MHz) in CW. It never transmits — there is no transmit path.
A console `beacons` command prints the same schedule. English and Japanese
labels throughout.

The schedule and great-circle geometry are the library's integers
(`shackbox_ncdxf.h`, crate `ncdxf`); the app itself holds no station table.

## Screens (simulator, 480 x 272)

From a fixed UTC (2026-12-17 15:04) and place (Greenwich), rendered by
`tools/test_sim_apps.py` (shots in the report):

- `beacons_1_open.png` — the five bands with the beacon on each
  (JA2IGY / VK6RBP / ZL6B / KH6RS / W6WX), their QTH, distance (km) and
  bearing (deg); the selected-band detail, "from the GPS fix", the UTC
  clock and slot, and "Receive only; nothing transmits".
- `beacons_2_sel.png`, `beacons_3_tuned.png` — MULTI moves the selection
  (20m → 17m → 15m), TUNE sets 21.150 MHz CW (receive only).

## Files

New:

- `crates/ncdxf/` and `crates/shackbox-ffi/{src/ncdxf_if.rs,
  include/shackbox_ncdxf.h, c/test_ncdxf.c}` — the library and its C
  interface, brought in from `origin/cloud/beacons` and registered in the
  workspace, in shackbox-ffi (dep, `ncdxf_if` module, the C Makefile) and
  in `.gitignore` (the C test binary).
- `firmware/src/include/shackbox_ncdxf.h` — the FFI header mirrored into
  the firmware include dir (as the other `shackbox_*.h` are).
- `firmware/src/apps/beacons/{beacons_app.c,beacons_ui.c,beacons_ui.h}` —
  the card app and its page.
- `firmware/src/sim/fake_ncdxf.c` — the simulator's C stand-in for the
  `sbx_ncdxf_*` symbols (the ARM links the Rust crate; the sim does not).
- `firmware/sim/scripts/app_beacons.txt` — the simulator script.
- `docs/PROVENANCE.md` — two rows for the schedule and the geo formulae
  (sources cited; no program's code read).

Shared lists ("Register BEACONS" commit, added lines only):
`firmware/build.py` (APPS), `firmware/src/apps/pages.mk` (PAGE_APPS,
BEACONS_PAGE), `app/app_tiles.c`, `app/menu_nav.{c,h}` (the page enum, the
DIGITAL modes list, the card-apps tile section, `menu_nav_name`,
`MENU_DIGI_N` 44→45), `app/menu_ui.c` (a distinct `I_BEACONS` icon),
`fs/sd_paths.h`, the language files (`ui/lang/{apps,en,ja}.txt` and the
generated `str_id.h`, `str_en.c`, `lang/str_en_base.c`),
`tests/test_menu_nav.c` (the count), and a `docs/MANUAL.md` section.

## Settings and kit calls

- No new settings bytes; the app writes none of its own (it reads SET > My
  Station's grid through the existing settings, and the clock through the
  GPS).
- Kit calls used, all already in the kit: `kit_rx_tune`, `kit_rx_can`
  (receive tuning only), `timeset_unix`/`timeset_utc` (in PAGE_KIT),
  `settings_get`, the `gps` state. No new kit call was needed.

## Tests — exact results

Run on this machine (no radio, and **no `arm-none-eabi-gcc`**, so the ARM
firmware build could not run):

- `cargo test -p ncdxf` — 18 passed, 0 failed.
- `cargo test -p shackbox-ffi --lib` — 210 passed, 0 failed (the 6
  `ncdxf_if` tests and `abi_guard` among them).
- `cargo clippy -p ncdxf --all-targets -D warnings`, `cargo clippy -p
  shackbox-ffi --lib -D warnings` — clean.
- `cargo fmt -p ncdxf --check`, `rustfmt --check` on `ncdxf_if.rs` — clean.
- `cargo build -p ncdxf --target armv7a-none-eabihf` — clean (the library
  builds for the firmware's ARM target).
- `make -C crates/shackbox-ffi/c test_ncdxf` → run → `PASS ncdxf: 18
  beacons, 5 bands, schedule, range/bearing, heard table`.
- `python3 tools/test_sim_apps.py --only BEACONS` — 21 checks, 0 failed
  (the page builds, nothing off screen (`fit`), the shots are not blank,
  EXIT hands back, the script's lines all understood).
- `python3 tools/test_menu_tiles.py` — 461 checks, 0 failed (the tile, its
  DIGITAL section, and its own distinct icon).
- `python3 tools/test_build_apps.py` — 67 checks, 0 failed.
- `python3 tools/lang.py gen --check` — 0 failed; `python3
  tools/test_lang.py` — 3403 checks, 0 failed (ja.txt: all 2716 strings
  translated, 0 skipped, so the printf conversions match).
- `python3 tools/test_tx_paths.py` — 52422 checks, 0 failed (no transmit
  path added).
- `python3 tools/test_stack_depth.py` — 108 checks, 0 failed.
- `test_menu_nav` (host, built with the lang sources) — 6709 checks, 0
  failed, after bumping its pinned `MENU_DIGI_N` to 45.
- The host suite `make -C firmware/src test` otherwise passes; the two
  failures seen here are **not** from this change: `test_settings` and
  `test_lang_card` fail only because `mkfs.vfat` is not installed on this
  machine ("mkfs.vfat made an image").

## Not done / not run

- **Nothing has run on a radio.** No `arm-none-eabi-gcc` here, so
  `python3 firmware/build.py` (the ARM build, BEACONS.BIN, the real stack
  depth and RAM check) was not run, and no `BEACONS.BIN` is on the site
  card. These need the firmware toolchain.
- `tools/test_sim_all_pages.py` (the main-sim, every ShackBox page) was not
  run here (it needs the whole main simulator built); BEACONS is a card app
  and is covered by `tools/test_sim_apps.py`, which passed. It is
  registered exactly as the other card apps (NAVTEX, SAT, …) that pass the
  all-pages test.
- The schedule does not model a beacon that is temporarily off the air
  (e.g. 4U1UN): it reports who is *scheduled*, as the library does.
- A Japanese-language render was not captured; the ja strings are validated
  by `test_lang` (0 skipped) but were not shown on screen in the sim.

## To test it on the radio

1. Build with the ARM toolchain: `python3 firmware/build.py` (BEACONS.BIN
   is built from `pages.mk`'s `BEACONS_PAGE` on the page kit). Confirm the
   RAM floor and `tools/test_stack_depth.py` against the real ELF.
2. Copy `BEACONS.BIN` to `\IC-705\APPS` on the card.
3. MENU > DIGITAL, the "card apps' decoders" tile page → BEACONS (or
   DIGITAL > APPS). With a GPS fix or SET > My Station grid and the clock
   set, check the five bands step every 10 s, the callsigns and distances
   look right for your place, and the slot/clock line advances.
4. Pick a band and press TUNE: the receiver goes to that beacon frequency
   in CW (it must never key — Transmit stays as it was). Listen for the
   beacon's CW ident at the top of its 10-second turn on 20 m.
5. EXIT returns to the section it was opened from, on the frequency TUNE
   left (keep_tune).
