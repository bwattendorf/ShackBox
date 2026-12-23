# cloud/hamclock-app: HamClock as a standalone app, with online lookups

Built by a cloud session on 2026-12-22 with **no radio** and no network to
the lookup services (no request was ever sent, no credentials used). On a
PC only: host tests, the screen simulator, `cargo` and the ARM library
build. **Nothing ran on a radio**, and the ARM firmware link of the app
could not be built here (no `arm-none-eabi-gcc` in this environment; see
"What was NOT done"). Item: "Hotspot on HamClock and HamClock as an app"
(Bruce, 2026-12-18) and its "Online lookups" (QRZ, HamQTH, RadioID.net).

Bruce allowed `firmware/` edits for this task only. Branch
`cloud/hamclock-app`; not merged (no PR). The laptop reviews, runs the ARM
build and the RAM/stack checks, then loads it on the radio.

## What was built

A new ShackBox app, **HAMCLOCK.BIN**, loaded exactly as XARA.BIN is
(`docs/APPS.md`): BOOT.BIN starts it from `\IC-705\APPS\HAMCLOCK.BIN` in
ShackBox's place, with the app image's header, app block and CRC checked,
never flash; **EXIT** (the key or the on-screen button) returns to
ShackBox on the same band, frequency, mode and page (the hand-over). It
keys nothing (no `--app-tx`, no `gen_tx`, no `radio_tx_ask`): receive and
display only.

Files (all new unless noted):

- `firmware/src/apps/hamclock/hamclock_app.c` — the `app_def` (apps/kit):
  `gui_build`/`gui_tick`/`input` drive the screen; `card_ready` reads the
  two card files **once, heap-free** (an app has none of ShackBox's
  FreeRTOS heap: static buffers + `fat_load`, via `sdp_find`/`fat_find_in`);
  `leaving` closes the screen; a `hc` console command; `info`.
- `firmware/src/apps/hamclock/hc_ui.c`/`.h` — the screen (pure LVGL on the
  pure helpers, no ShackBox pages): a full-size world map with the gray
  line, the sun, the moon, the operator's place and the stations; and a
  LOOKUP view. Also used by the simulator.
- `firmware/src/apps/hamclock/hc_stations.c`/`.h` — STATIONS.CSV parsing
  into the map's station list (pure; host-tested).
- `firmware/src/app/moon.c`/`.h` — the sublunar point (where the moon is
  overhead), integer-only like `sun.c` (Meeus ch.47 main terms; host-tested
  and provenance in `docs/PROVENANCE.md`).
- `firmware/src/tests/test_moon.c`, `test_hc_stations.c` — host tests.
- `firmware/src/fs/sd_paths.{h,c}` — a new `SDF_STATIONS` entry (additive)
  so the app reads `\SHACKBOX\CONFIG\STATIONS.CSV` through the common path
  table.
- `firmware/src/Makefile` — the `HAMCLOCK.BIN` image target (receive-only),
  the two new host tests, and `-Iapps/hamclock`.
- `firmware/src/sim/*` — the simulator renders the app (below).

### (1) The app, through the app loader

The app is built from `apps/kit` like XARA: `make apps` produces
`build/apps/HAMCLOCK.BIN`. The image is BOOT.BIN's format with the app
block (`SBXAPP1`, name `HAMCLOCK`, version `0.1`, **no TX flag**). Because
an app has no FreeRTOS heap (apps/kit keeps `heap_5.c` but drops
`rtos/heap.c`, which is what defines the heap regions), the app uses no
`world_file.c`/`cfg_file.c` (both allocate): it reads STATIONS.CSV and
LOOKUP.BIN straight into its own static buffers with `fat_load`.

### (2) The full-screen map

`hc_ui.c` draws the 360x180 world map (the rest of the 480x272 screen is a
panel and the keys), reusing the pure firmware helpers the CLOCK page uses:
`world_map.c` (the equirectangular projection and the day/gray-line/night
shading from the sun's place), `sun.c` (the subsolar point and the gray
line), `moon.c` (the sublunar point), `world_st.c` (the station list). It
plots:

- the **gray line** / day / twilight / night, shaded from the sun now (the
  GPS's UTC);
- the **sun** (a filled yellow disc at the subsolar point);
- the **moon** (a gray ring at the sublunar point);
- the operator's **own place** (a white cross: the GPS's fix, else
  SET > My Station's grid);
- the **stations** the card places (dots), from
  `\SHACKBOX\CONFIG\STATIONS.CSV` ("CALL,GRID" or "CALL,LAT,LON" lines, the
  operator's and the hotspot's own saved positions, `hs_pos.h`'s format),
  fading with age.

The land outline (`WORLD.MAP`, `\SHACKBOX\MAPS` else `\IC-705`, as the
CLOCK page finds it) is read once at the app's card start into the app's
own static buffers (`app/world_card.c`: the 16 KB file buffer and the
32,400-byte pixel map; no heap, world_file.c is not used) with the same
checks as ShackBox's reader (`wmap_parse`: size, header, palette, runs,
CRC-32; a file longer than the buffer or WMAP_MAX refused unread), and
drawn with the CLOCK page's projection and colours (`world_map.h`, a
degree a pixel, the file's palette shaded by the sun). A missing, bad or
unreadable map leaves the grid, the gray line and the markers, with a
short note over the map ("WORLD map file missing", "WORLD.MAP: bad CRC",
...).

### (3) Online call lookups (QRZ, HamQTH, RadioID)

The LOOKUP view shows a heard station's cached call record from the card
(`\SHACKBOX\CONFIG\LOOKUP.BIN`, `lookup_view.c` on `crates/lookups`'
`sbx_lookup_cache_*`): service, name, town, state, country, grid, DXCC, CQ
and ITU zones, and the age. **Every service is OFF by default and nothing
is fetched**, for two reasons that both hold on today's radio:

- the operator has not entered credentials (QRZ and HamQTH need the
  operator's own login; RadioID has no login but is still off until turned
  on), and
- **this radio has no HTTPS/TLS client** (`http_req.c` is plain HTTP for
  the LAN only). The lookup library's own gate (`sbx_lookup_check_in`,
  `have_tls = 0`) returns `SBX_LOOKUP_NO_TLS`.

So the view shows the card's cached records offline and says plainly that
online lookups are off and need HTTPS. When a TLS client lands, the
firmware (which owns the socket) would send
`GET https://<sbx_lookup_host()><path>` with the library's User-Agent,
over TLS only, within each service's published terms, only for stations
actually heard, caching the answer; passwords, session keys and API keys
are kept in the library's `Secret` and logged only through
`sbx_lookup_redact`. No lookup code runs unattended.

The services' terms, URLs and the dates they were read are already in
`docs/PROVENANCE.md` (rows for `crates/lookups/src/qrz.rs`,
`hamqth.rs`, `radioid.rs`, `aprsfi.rs`) and `docs/cloud/lookups.md`.
Two are marked **unverified** there and must be checked before being
turned on (they are OFF): QRZ's **current** XML spec (the 1.12 page was
read; 1.32/current refused automated reading) and RadioID's API shape
(its API page refused automated reading). aprs.fi is a fourth service the
library supports (position/weather); it is not shown in the app's LOOKUP
view yet.

## The simulator

`make -C src sim` then
`build/sim/shackbox-sim sim/scripts/hamclock.txt` writes three PNGs into
`sim/out/`:

- `hamclock_map.png` — the map: the gray-line terminator, the sun (filled),
  the moon (ring), the operator (cross) and seven made-up stations
  (K1ABC/W1AW/VK3ABC/JA1ABC/G0ABC/ZL1ABC/LU1ABC), with the panel (UTC,
  date, grid, sun elevation, the moon's sub-point, the station count).
- `hamclock_lookup.png` — the LOOKUP view with a made-up cached QRZ record
  for K1ABC and the "online lookups off / need HTTPS" line.
- `hamclock_after_exit.png` — ShackBox's main screen, i.e. **EXIT returned
  to ShackBox**.

The simulator does not run the real BOOT.BIN -> app path (that is the
radio's). It mounts the app's screen on a fresh LVGL screen with made-up
data (the `hamclock` script command in `sim/sim_main.c`), which exercises
the same `hc_ui_*` screen code the app uses and shows EXIT returning.

The made-up station CSV and the made-up cached lookup record use fictional
calls and places only (repo convention: K1ABC, N0CALL, FN42, ...).

### A pre-existing sim break I had to fix

Master's simulator did **not** link before this work: `app/update.c`
references `sbx_upd_*` (the `cloud/update-radio` merge) with no simulator
stand-in. I added `firmware/src/sim/fake_update.c` (idle, do-nothing
stubs) so the simulator links again. Flagging it for Bruce: it is only a
simulator fix; the real update engine is `crates/update` with its own
tests.

## Checks that ran (PC only; nothing on a radio)

- Host tests `test_moon` (107 checks, 0 failed — validated against Meeus'
  example 47.a and reference sub-points) and `test_hc_stations` (31 checks,
  0 failed). `test_sd_paths` still 158/0 after the `SDF_STATIONS` addition.
- Full host suite `make -C src test`: the only failures are the
  card-image tests (`test_fat`, `test_transfer`, `test_replay`,
  `test_log_card`) and `test_update`, which need `mkfs.vfat`/`mtools` and
  the modes host library — neither is installed in this container; they
  fail the same way on master. `test_tx_paths` (37906/0), `test_tx_fp`
  and `test_task_fp` pass, confirming the app transmits nothing.
- `cargo clippy --workspace --all-targets -- -D warnings`: clean.
- `cargo test -p hamclock -p lookups --release`: pass (the two crates the
  app uses).
- `cargo build -p shackbox-ffi --release --target armv7a-none-eabihf`: ok
  (the FFI the app links against builds for ARM).
- Simulator: builds and renders the three screenshots above; EXIT returns
  to ShackBox.
- `hamclock_app.c` host syntax-check: clean.

## What was NOT done (for the laptop / radio)

- **The ARM firmware link of HAMCLOCK.BIN could not be built here**: this
  container has no `arm-none-eabi-gcc` (and the toolchain fetch is blocked).
  The Makefile target is in place and a `make -n apps` dry-run shows the
  app's objects compiling with the right flags, but the real link,
  `tools/app_room.py` (the RAM/room report) and `tools/stack_depth.py`
  were **not** run. The laptop must `make apps`, confirm HAMCLOCK.BIN
  fits and the room is reported, and that it links against
  `libshackbox_modes.a`.
- **Nothing ran on a radio**: load it on the card (`put APPS\HAMCLOCK.BIN`
  or a card reader), open MENU > DIGITAL > APPS > HAMCLOCK, check the map
  (gray line, sun, moon, our place, stations from a STATIONS.CSV),
  LOOKUP with a real LOOKUP.BIN, and EXIT returning to ShackBox.
- The **WORLD.MAP land outline** (issue #101) is drawn on the PC only:
  test_world_card (the loader on a card image), test_hc_app (the app's
  card read handing the land or the note to the screen) and
  test_sim_hamclock (the simulator drawing the repository's WORLD.MAP and
  the note without it). Not yet seen on a radio.
- **No live online lookup** (no TLS on the radio): the view is cached-only.
  Turning any service on waits for a firmware TLS client and for the
  unverified terms (QRZ current spec, RadioID) to be checked.
- The hotspot is **not** run inside this app (the APPS note mentions a
  HamClock "that also runs the hotspot"); that is a separate, much larger
  piece. Stations here come from the card's STATIONS.CSV, not a live
  hotspot/decoder feed.
- aprs.fi is not shown in the LOOKUP view yet (QRZ/HamQTH/RadioID only).
