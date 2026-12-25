# cloud/b4-map: the MAP card app (offline street map)

Beta.4 cloud session (docs/cloud/BETA4_APPS.md, item 5). Branch
`cloud/b4-map`, from `origin/beta4`. No radio in this session, no Wi-Fi,
nothing keys. All test data is made up (open water, the call K1ABC); no
real call, name, address, e-mail or position is in the repository.

Last commit: see `git log cloud/b4-map` (four commits: the `bearing_deg`
library call, the pure drawing core and its test, the app, and
`Register MAP`).

## What it does

`MENU > DIGITAL > MAP` (card app `APPS\MAP.BIN`): an offline street map
drawn from the SD card, with the operator's own place, the APRS and
decoded stations the card knows, a scale bar, and the distance and bearing
to the station in focus. Receive and display only: it never tunes or keys
the radio (no `gen_tx`, no `app_tx`), fetches nothing and writes nothing to
the card.

- **The map** is a baked street-map file in `\SHACKBOX\MAPS\*.O7M`, made on
  a PC from OpenStreetMap data by `tools/mapbake` (crates/mapfile's format,
  docs/MAP_FORMAT.md): roads in three widths, water and coastline. The app
  opens every `.O7M` on the card (header and index only), and draws the one
  that covers the window's centre. The **(c) OpenStreetMap contributors**
  credit (ODbL) is read from the file and kept on screen, as the licence
  and the C header require.
- **Our own place** is a white cross: the GPS fix, or the middle of the
  SET > My Station grid when there is no fix.
- **The stations** are dots, coloured by source (FT8, FT4, WSPR, APRS,
  digital voice), read once from `\SHACKBOX\CONFIG\STATIONS.CSV` — the same
  list and loader the HamClock app uses (`apps/hamclock/hc_stations.c`,
  `CALL,GRID` or `CALL,LAT,LON`). The station in focus gets a ring.
- **Controls:** MAIN zooms (a step a detent), a drag pans (the map follows
  the finger), MULTI steps the station in focus, and the keys **ZOOM+**,
  **ZOOM-**, **CENTRE** (back to our place) and **EXIT**. The panel shows
  the map file in use (or the reason there is none), the scale in metres a
  pixel, and the distance and bearing to the focus station (or the map
  centre).

## Screens

Not captured: the LVGL screen cannot be built in this container (no vendored
LVGL in `firmware/src/third_party/lvgl`, no SDL2, so `make -C firmware/src
sim` cannot run). The screen (`apps/map/map_ui.c`) is an `lv_canvas` over
the app's RGB565 frame buffer with the status/zoom/focus/credit labels and
the four keys, modelled on `apps/hamclock/hc_ui.c`.

## Files

New, under `firmware/src/apps/map/`:

- `map_draw.c`, `map_draw.h` — **pure** (no RTOS, LVGL, card or float): the
  line kinds' colours and widths, the station dots, our cross, the focus
  ring and the scale bar rasterised into an RGB565 buffer (all clipped), and
  the distance ("850 m", "12.3 km", "123 km") and bearing ("045 NE",
  8-point compass) text.
- `map_render.c`, `map_render.h` — the state and rendering on the one map
  window (one task, the card's): scan `\SHACKBOX\MAPS\*.O7M`, pick, draw,
  place the stations, verify one new file a pass, and the readout. The GUI
  only posts pan/zoom/recentre/focus intents and reads the frame buffer and
  readout.
- `map_ui.c`, `map_ui.h` — the LVGL screen.
- `map_app.c` — the `app_def`, the own-place from the GPS or the grid, the
  STATIONS.CSV load, the console's `map`.

New test: `firmware/src/tests/test_map_draw.c`.

Library (crates): `map::bearing_deg` and the C call `sbx_map_bearing_deg`
(crates/aprs/src/map.rs, crates/shackbox-ffi/src/map_if.rs,
include/shackbox_map.h), with tests. The firmware's own copies of the map
and mapfile C headers added under `firmware/src/include/` (as the firmware
keeps copies of the other `shackbox_*.h`), carrying `sbx_map_bearing_deg`.

Registered (all added lines, one `Register MAP` commit): `fs/sd_paths.h`
(`SDP_APP_MAP`), `app/menu_nav.h`/`.c` (`P_MAP`, `MENU_DIGI_N` 44->45, a
mode row, a tile, the name), `app/menu_ui.c` (the `I_MAP` icon, a folded
map with a route), `app/app_tiles.c`, `build.py` and `src/Makefile`
(`MAP.BIN`, `MAP_SRC`, its image rule), `ui/lang/en.txt` and `ja.txt`
(regenerated `str_id.h`, `str_en.c`, `str_en_base.c`). `docs/MANUAL.md` has
a MAP section.

## Kit calls and settings added

- One library call: `sbx_map_bearing_deg` (integers only; the bearing is
  worked out in a libm `atan2` that never crosses the C interface). No new
  app-kit call was needed; the app uses the existing kit (gps, settings,
  the card through `sdp_*`/`fat_*`, the screen).
- No new settings bytes. MAP reads the My Station grid and SET > GPS; it
  keeps nothing of its own (the station list and the map files are on the
  card).
- `tx_guard`, the SWR trip, the PA protection, the power cap, the band
  plan, the watchdog, `RAM_MARGIN` and the stack margins are untouched;
  `test_tx_paths` is unchanged and MAP adds no transmit path.

## Memory and stack

- The map frame buffer is `MAP_W * MAP_H` = 384 x 240 RGB565 =
  **184,320 bytes** static in the app image; the mapfile read-ahead work
  area is **8,192 bytes**; the per-file state (8 files x a 512-byte sector
  buffer, a FAT reader, the 132-byte `sbx_mapinfo2`) is about **5 KB**; the
  STATIONS.CSV buffer is **8,192 bytes** and the station list about
  **4.5 KB**. All the app's own static memory (an app has none of
  ShackBox's heap), well within what a card app has; not measured against
  the linker on the radio.
- Stack: **not measured** (no ARM toolchain here; see below). The render
  runs in the remote task; the deepest library call it makes,
  `sbx_mapfile_draw_in`, is about 0.9 KB per the street-map notes
  (docs/cloud/street-map.md), plus the app's callbacks.

## Tested (this container, x86-64, 2026-12-25)

- `cargo test -p aprs --release`: **all pass** (includes the new
  `bearings_point_the_right_way`: the four cardinals, a north-east, the
  same-point case, an in-range sweep, opposite-by-180).
- `cargo test -p shackbox-ffi --lib` (map_if): **pass**, including
  `bearing_call_matches_the_library`.
- `cargo fmt -p aprs -p shackbox-ffi -- --check`: clean.
- `cargo clippy -p aprs -p shackbox-ffi --all-targets -- -D warnings`: clean.
- `cargo build --release --target armv7a-none-eabihf -p shackbox-ffi`:
  builds (the bearing call compiles for the radio's target).
- `tests/test_map_draw.c` (built and run with the host `gcc` harness, as
  `make -C src test` builds it): **48 checks, 0 failed** — clipping on
  every edge, a highway wider than a minor road, the dot/ring/cross/scale
  shapes, and every distance/bearing/scale/compass boundary.
- `apps/map/map_render.c`: `gcc -fsyntax-only` clean (with the host
  FreeRTOS/`task.h` stubs; it uses no LVGL).
- Registration, all re-run green on the committed tree:
  `tools/test_menu_tiles.py` (461/0), `tools/test_build_apps.py` (67/0),
  `tools/lang.py gen --check` (0 failed), `tools/test_lang.py` (1086/0,
  ja.txt 2704/2704 translated), `tools/test_sd_paths.py` (192/0),
  `tools/test_apps_page.py` (6/0), and the C tests `test_menu_nav`
  (6710/0), `test_app_tiles` (542/0), `test_apps` (273/0), `test_app_cmd`
  (30/0).

## Checks that did NOT run here (not a pass)

- **The ARM firmware build** (`python3 firmware/build.py`): no
  `arm-none-eabi-gcc` in this container, so `MAP.BIN` and the rest of the
  firmware were **not compiled or linked**. `map_app.c` and `map_ui.c`
  (LVGL + the app kit) were therefore not compiled at all; they are written
  to the HamClock pattern. `map_render.c` was syntax-checked only.
- **`tools/stack_depth.py` / the app-image room and stage-mem checks**: need
  the ARM ELF; not run.
- **The simulator all-pages test** (`tools/test_sim_all_pages.py`): the
  simulator cannot be built here (no LVGL, no SDL2). MAP, like HamClock and
  JS8, is an own-screen app opened by a sim script, not part of the
  all-pages tile sweep, so no simulator page list changed; a `map` sim
  script was **not** added (it needs LVGL to verify).

## Not done

- MAP's own on-screen labels ("ZOOM+", "CENTRE", "No map on the card" ...)
  are English literals, as the HamClock app's are; only the menu tile name
  and description are in both languages. Routing the app's labels through
  `ui/lang/apps.txt` (a `MAP_` prefix) for Japanese is a follow-up.
- The tile sits on the **Tools** page because the **Maps and field** page
  (where a map belongs) is full (10/10). The hand-merger should move
  `P_MAP` into that section once it has room (beta.4 adds several card
  apps, so the DIGITAL pages will be re-flowed).
- **Live APRS stations** via `sbx_map_stations` (the map library's heard-
  station placement, which reads the APRS crate's table): not wired. That
  needs an APRS receiver running in the app (a `kit_disc` listener feeding
  `sbx_aprs_rx_samples`, as the AIS app does) and single-task coordination
  of the window and the table. For now the stations come from the card's
  STATIONS.CSV, exactly as the HamClock app plots them.
- The street-map **browser maker** (web/) still writes version 1 files;
  `mapbake --tiles` makes the version 2 (tiled) files the app reads best
  (docs/cloud/street-map.md). `ic705_update.py` does not yet take
  `SHACKBOX/MAPS/NAME.O7M`.
- No real OSM extract has been baked and drawn on a radio.

## Radio test steps (for the session with the radio)

1. Build the card with `MAP.BIN` (`python3 firmware/build.py`), copy it to
   `\IC-705\APPS\MAP.BIN`. Make a small version-2 map with
   `mapbake --tiles` from a real OSM extract (e.g. Rhode Island from
   Geofabrik) and copy it to `\SHACKBOX\MAPS\RI.O7M`.
2. `MENU > DIGITAL` (Tools page) > MAP. Check the map draws, the credit is
   on screen, and the panel shows the file name and the scale.
3. With a GPS fix, check the white cross is at your place; without a fix,
   set SET > My Station's grid and check the cross is at the grid's middle.
   CENTRE returns to it.
4. MAIN zooms in and out (watch the scale and scale bar change); a finger
   drag pans; the map re-reads the right tiles (check it is not slow, and
   the console `map` shows the file in use).
5. Put a few known stations in `\SHACKBOX\CONFIG\STATIONS.CSV` (made-up
   calls and nearby places). Check the dots appear in the right spots and
   in the source colours; MULTI steps the focus ring and the panel shows
   the call, distance and bearing (cross-check the distance against a map).
6. Card edges: no `\SHACKBOX\MAPS` or no `.O7M` → "No map on the card";
   pan far from any map → "No map for this place"; a truncated/corrupt
   `.O7M` → "map damaged", no crash, what drew stays. No STATIONS.CSV → no
   dots, the map still draws.
7. EXIT returns to ShackBox where it was (MAP does not tune). Confirm
   nothing keyed (console `map` says receive and display only; the TX
   counters do not move).
8. Measure the time per redraw on the Cortex-A9 and the SD-card reads
   (console), and the app's RAM against the linker.
