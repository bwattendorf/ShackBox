# RC1 job 11: street map behind the APRS radar

Branch `cloud/rc1-11-street-map`, from `cloud/b4-rc-next`. Receive only:
nothing in this branch keys the radio or touches transmit. `tx_guard`,
`radio.c`'s keying, the watchdog, the time-out, the SWR/heat/battery
protections and the band plans are untouched; `tools/test_tx_paths.py` is
not affected.

## What the job asked

"Street map behind the APRS radar. The MAP app's reader behind the APRS
page, without slowing it, within the RAM that is free."

So: show the offline OpenStreetMap street map (the same `\SHACKBOX\MAPS`
`*.O7M` files the MAP app and the website's map maker already use) behind
the dots on DIGITAL > APRS's **RADAR** view, in the same window the radar
draws (our place at the centre, north up, the same metres a pixel), so a
road and a station dot fall on the same ground.

## What is built

**Reuse, not a new reader.** The map is read with the MAP app's reader
(`sbx_mapfile_*`, `include/shackbox_mapfile.h`), placed with the APRS map
geometry (`sbx_map_*`, `include/shackbox_map.h`) and rasterised with the MAP
app's line drawer (`apps/map/map_draw.c`). No new map format, geometry or
rasteriser.

- `firmware/src/app/aprs_map.c` + `aprs_map.h` — the render **core**, pure
  (no RTOS, LVGL or card). `aprs_map_draw(work, work_len, srcs, infos, n,
  fix, lat, lon, m_per_px, fb, out)` clears an RGB565 buffer to the map
  background, sets the radar's window with `sbx_map_set_view`, picks the
  file covering our place (`sbx_mapfile_pick2`), draws the clipped line
  pieces into the buffer through `sbx_mapfile_draw_in` + `map_draw_map_seg`,
  and fills the ODbL credit. No fix, or no map over the place: the buffer is
  left as the dark background and `has_map` is 0. A damaged tile (`-5`) is
  reported (`out->damaged`), not drawn as garbage. The host test runs all of
  it.

- `firmware/src/app/aprs_map_card.c` + `aprs_map_card.h` — the **card and
  buffer glue** (remote task, the card's owner; `main.c` `card_poll` calls
  `aprs_map_card_poll()`). While the overlay is wanted it scans
  `\SHACKBOX\MAPS\*.O7M`, lends one RGB565 buffer from the heap
  (`page_mem_take`, ~`w*h*2` + a small index), opens each file, and renders
  with `aprs_map.c` whenever the radar's view moves. **Nothing is held when
  the overlay is off** — only pointers and a tiny index live in `.bss`; the
  buffer, the reader's read-ahead and the per-file sectors are all in the
  lent block, freed when the GUI closes the overlay. If the heap cannot
  spare the block the overlay simply does not show and the radar is
  unchanged. Also the saved setting: `aprs_map_overlay_on/set` (settings
  byte 1012, `pad_j11[0]`: 1 ON, every other value OFF).

- `firmware/src/app/aprs_ui.c` — an `lv_canvas` created as the **first**
  child of the radar box (so the rings and dots sit over it). Each update it
  feeds the remote task the radar's own view (GPS fix, our place,
  `scale`), points the canvas at the buffer once the remote task has taken
  it, invalidates it on each redraw, and shows "(c) OpenStreetMap
  contributors" (from the file). On the list view, the overlay off, or the
  page closing it drops the canvas's buffer to a 1×1 dummy first, then tells
  the remote task to free the block (so the canvas never points at freed
  memory).

- `firmware/src/app/ui_cmd.c` — `aprs map on|off` turns the overlay on/off
  (saved); the `aprs` status line and help show it. Off by default.

## Tests

- New `firmware/src/tests/test_aprs_map.c` (TESTS += `aprs_map`), over the
  committed tiled fixture `tools/mapbake/tests/ocean-tiles.o7m` through the
  **real** reader and geometry in the host library: no fix → dark background
  only; a fix over the map → pixels painted, `has_map`, `which`, the 30-byte
  ODbL credit carried out, and our place at the window centre
  (`sbx_map_to_screen(centre) == (w/2, h/2)`); a place no file covers →
  nothing drawn, background kept; `aprs_map_pick` smallest-covering / −1 /
  skips an unopened entry; work too small → −9; a damaged first tile → −5
  and `damaged`, then clean again after the byte is restored.
  **`aprs_map 27 checks, 0 failed`.** It fails without `aprs_map.c` (the file
  it `#include`s).
- `test_map_draw` (the rasteriser it reuses) still **48 checks, 0 failed**.
- Run here (host gcc, the host library built with
  `cargo build --release -p shackbox-ffi`):
  `make -C firmware/src test TESTS=aprs_map SBX_MODES_HOST_LIB=<repo>/target/release/libshackbox_modes.a`
  (the recipe's `-DAPRS_MAP_FIXTURE="$(abspath ...)"` + host library form,
  the same as `test_cp_card`). `aprs_map_card.c` was host-syntax-checked
  (every firmware API it uses resolves); the only diagnostics are the known
  host-only `size_t`-width `mem*` artifact (identical to `aprs_rx.c`, which
  builds for ARM) and implicit `vPortFree`/`xPortGetFreeHeapSize` from the
  host FreeRTOS stub (the ARM headers declare them; same includes as
  `rptdir_file.c`).

## What is NOT done (and why)

- **No ARM build, not on a radio** (the cloud cannot build ARM). `aprs_ui.c`
  (LVGL) and `aprs_map_card.c` (RTOS/card) are not compiled here beyond the
  syntax check.
- **Not** the full MAP-app behaviours *for the overlay*: no pan/zoom of the
  map by touch (the radar's own IN/OUT set the range, and the map follows
  it), no map recentre, no station-tap on the map (the radar's dot tap is
  unchanged), no attribution-label kind. Those stay in the separate "APRS
  offline street map" / MAP-app item in `docs/IDEAS.md`.
- The settings byte is only `pad_j11[0]`; `pad_j11[1..3]` stay spare (0).

## What must be seen on the radio (laptop + bench)

1. ARM build of APP.BIN with the three new sources in `APP_SRC`
   (`app/aprs_map.c app/aprs_map_card.c apps/map/map_draw.c`;
   `apps/map/map_draw.c` is the same shared object MAP.BIN already builds) —
   no new warnings, `stack_depth.py` and the RAM floor still pass.
2. With a `\SHACKBOX\MAPS\*.O7M` for your area and a GPS fix, `aprs map on`:
   the street map shows behind the radar dots, aligned with them (a station
   on a road sits on that road), the credit visible, and **the radar does
   not slow down** (it renders in the remote task, not the GUI). `aprs map
   off` hides it; the list view and no-fix cases look as before.
3. Heap: the lent block is about `404*204*2 + ~7 KB ≈ 166 KB` (the radar is
   `RADAR_W×RADAR_H`), close to the SSTV page's buffer, taken only while the
   overlay is on. Confirm the heap has the room after the memmap change
   (and, if not, that the overlay is refused cleanly with the radar still
   working — the code already handles that). Card-failure recovery and
   BOOT.BIN must still be reached.
4. A damaged `.O7M` tile: the overlay shows what it could and does not
   crash.

## What the merge needs

- Build APP.BIN for ARM; add the new host test to the nightly list; run it
  on the radio per step 2–4 above before marking the item Added. The
  website's map-maker / `\SHACKBOX\MAPS` path (the MAP-app item) is the
  source of the `.O7M` files and is unchanged by this branch.
