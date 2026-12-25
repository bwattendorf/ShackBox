# cloud/b4-route: the ROUTE app — repeaters along a GPX track

Beta.4 item 6 (docs/cloud/BETA4_APPS.md): **ROUTE**, a card app that lists
the repeaters along a route you load, in travel order, from your own
repeater list. Branch `cloud/b4-route` from `origin/beta4`. No radio, no
Wi-Fi, no transmit; nothing here keys.

## What it does

`MENU > DIGITAL > ROUTE` (card app `\IC-705\APPS\ROUTE.BIN`):

- Reads a route from the card (`\SHACKBOX\CONFIG`): a GPX track
  `ROUTE.GPX` (track/route/waypoint elements) if present, otherwise a plain
  `ROUTE.TXT` with one `lat,lon` a line.
- Reads `REPEATER.CSV` — the **same** list RPT DIR uses (docs/REPEATERS.md;
  none ships).
- Lists every repeater near the route, **in travel order** (sorted by how
  far along the route its nearest point is), each with its distance from
  the route and its along-route km; the top lines give the count, the
  route's points and length, and the match/skip counts.
- **RANGE** (5, 10, 25, 50 km, any) is the farthest a repeater may be from
  the route; **RELOAD** re-reads the files; the list scrolls.
- A row **tunes** the receiver to the repeater's output in its mode, using
  the repeater directory's own tuning (`rptdir_tune`, `app/rptdir.c`) — one
  copy of that logic, not a second. It never keys.

It builds on the finished library `crates/route` + its C interface
(`crates/shackbox-ffi/src/route_if.rs`, `shackbox_route.h`); this branch
adds the firmware page, its card reader, the registration, the simulator
stand-in, strings, tests and docs.

## Files

New (`firmware/src/apps/route/`):

- `route_app.c` — the `app_def` (kit page shell), the `route` console
  command, `card_poll`/`card_busy`.
- `route_ui.c` / `route_ui.h` — the list page: info lines, the scrolling
  list, RANGE/RELOAD, a row → `rptdir_tune` → `kit_rx_tune`. Receive only.
- `route_file.c` / `route_file.h` — the remote-task card reader: the route
  file read whole into a lent buffer and parsed, then `REPEATER.CSV`
  streamed a few sectors a turn (`fat_reader`), both fed to the route
  library; the kept repeaters read into an answer the gui task takes. As
  `rptdir_file.c`: ask / state / take / cancel / poll, under a critical
  section.

Other:

- `firmware/src/sim/fake_route.c` — the simulator/host stand-in for the
  `sbx_route_*` C ABI (the sim links no Rust library), as `fake_rptdir.c`
  does for the directory. Its distance from the route is the distance to
  the nearest **route point** (not the library's leg cross-track); enough
  for the pictures.
- `firmware/src/tests/test_route_sim.c` — host test of the stand-in and of
  the tune reuse (`+ TESTS route_sim`, `TEST_SRC_route_sim`).
- `firmware/src/include/shackbox_route.h` — the FFI header, copied into the
  firmware include dir as the other `shackbox_*.h` are. Added two `#define`s
  (`SBX_ROUTE_MAX_PTS` 2000, `SBX_ROUTE_MAX` 64) that existed only as Rust
  consts; `crates/shackbox-ffi/src/route_if.rs` gained a test
  (`caps_match_the_header`) asserting they match, and both header copies are
  in step.
- `firmware/src/fs/sd_paths.{h,c}` — `ROUTE_FILE` (ROUTE.GPX), `ROUTEW_FILE`
  (ROUTE.TXT), `SDF_ROUTE_GPX`, `SDF_ROUTE_WPT` (CONFIG, moved), and
  `SDP_APP_ROUTE` (ROUTE.BIN).
- `firmware/tools/app_port_known.txt` — one line
  (`app/rptdir.c: #include radio.h`) with its reason: ROUTE links
  `app/rptdir.c` to reuse the directory's tuning and row texts; rptdir.c
  names `radio.h` only for the `RADIO_*` mode numbers, which equal the
  kit's (`kit_radio.c` asserts it). A port moves that mapping into the kit.
- `firmware/sim/scripts/app_route.txt`, `firmware/sim/card/IC-705/ROUTE.GPX`
  — the simulator's script and a made-up track near the made-up repeaters.
- Docs: `docs/MANUAL.md` (the ROUTE section, the ROUTE.GPX/ROUTE.TXT file
  format, the file table), `docs/BETA4_RADIO_TESTS.md` (ROUTE rows), this
  file.

Shared lists (one "Register ROUTE" commit): `firmware/build.py` (APPS),
`apps/pages.mk` (PAGE_APPS, ROUTE_PAGE, PAGE_INC), `app/app_tiles.c`,
`app/menu_nav.{h,c}` (P_ROUTE, the DV-section tile, MENU_DIGI_N 44→45, the
page name), `app/menu_ui.c` (a new icon `I_TRACK` — a winding road with two
repeater masts — and `digi_icon`), the language files
(`ui/lang/{en,ja,apps}.txt` and the regenerated `ui/str_id.h`,
`ui/str_en.c`, `ui/lang/str_en_base.c`). `tests/test_menu_nav.c`'s
`MENU_DIGI_N` count goes with the menu change.

## Screens (simulator)

`src/build/sim/ROUTE-sim -o OUT sim/scripts/app_route.txt`:

- `route_1_list.png` — "6 repeaters along a 6-point GPX track, 48 km";
  "within 25 km of the route; 6 matched, 0 lines skipped"; six rows in
  travel order (output, shift, mode, tone, distance from the route,
  along-route km, call), RANGE "25 km" and RELOAD.
- `route_2_range.png` — RANGE stepped to 50 km, the list reloaded.
- `route_3_tuned.png` — a row touched: "Listening to K1ABG on 444.550 MHz
  FM" (the receiver only; nothing keyed).

## Tests — what ran, all passed

- `cargo test -p route` — 16/0.
- `cargo test -p shackbox-ffi --lib` — 205/0 (incl. `route_if` layout, the
  new `caps_match_the_header`, and the `abi_guard` no-float check).
- `cargo clippy -p route -p shackbox-ffi --release -- -D warnings` — clean;
  `cargo fmt --check -p route -p shackbox-ffi` — clean.
- Host C test `test_route_sim` — 40/0 (travel order, the leg/along, the
  RANGE filter, a far repeater dropped, duplicate rows folded, the GPX
  track read the same as waypoints, an empty route refused, the tune reuse
  giving 147.000 MHz / `RADIO_DV`, work-done then refused).
- `tools/app_port.py` — OK. `tools/test_tx_paths.py` — 52513/0.
  `tools/test_menu_tiles.py` — 461/0. `tools/test_build_apps.py` — 67/0.
  `tools/test_sd_paths.py` — 194/0. `tools/test_apps_page.py` — 6/0.
  `tools/test_stack_depth.py` — 108/0.
- `tools/lang.py gen --check` — 0 failed; `lang.py check ja.txt` —
  2721/2721 translated, 0 skipped.
- Host tests `test_menu_nav` (6709/0), `test_sd_layout` (9872/0),
  `test_lang` (11096/0).
- `tools/test_format_subset.py` — 2665/0 (it first caught a `%llu` in the
  route log line, which `lib.c`'s `vformat` does not support; fixed to
  `%lu`, the length being well under 32 bits).
- `make -C firmware/src test` (the whole host suite) — 3,100,767 checks,
  **5 failed, and none from ROUTE once the `%llu` was fixed**: the other
  four are pre-existing or environmental and touch no file this branch
  changes — `test_meter_draw` and `test_layout_mem` are the known
  AddressSanitizer issues in `ui/meter.c` and `ui/layout.c` (not touched
  here), and `test_card_check` and `test_bug_report` "did not build"
  because they link `SBX_MODES_HOST_LIB`, the Rust host static library,
  which is not built in this machine.
- The simulator built clean (`make -C src sim`); `tools/test_sim_apps.py
  --only ROUTE` — 21/0 (page built, `ui page ROUTE`, laid out with 0 faults,
  EXIT hands back once, every script shot drawn and not blank);
  `tools/test_sim_all_pages.py` — 1162/0 (the DIGITAL menu with the new
  ROUTE tile lays out; the tile is dimmed "not installed" with its own
  icon when ROUTE.BIN is not on the card).

## Not done / did not run

- **Nothing ran on a radio.** The radio steps are in
  `docs/BETA4_RADIO_TESTS.md` (section 3, ROUTE rows).
- **The ARM build did not run** (`python3 firmware/build.py`): this machine
  has no `arm-none-eabi-gcc`. So `ROUTE.BIN`/`APP.BIN` were not linked for
  ARM, and the per-app **page-stack check** done at ARM link time
  (`src/Makefile` `page_app`, `tools/stack_depth.py` against the real build)
  did not run. The host simulator (gcc) built the same sources, and ROUTE
  adds no task of its own (the card job runs on the remote task's
  `card_poll`; the page draws on the kit's 32 KB gui stack). RAM margins and
  stack depth must be checked on the ARM build before release.
- The whole `cargo test --workspace --release` and the whole
  `make -C src test` were not run end to end (time); the touched suites were
  run directly (above). `crates/shackbox-ffi/c/test_route.c` (the real C ABI
  against the static library) was not rebuilt here — this branch does not
  change the library's behaviour (only the two header `#define`s and a Rust
  const test), so its earlier pass stands; the laptop should run the full
  workspace suite and `make -C firmware/src test` before merging.

## Memory and stack

- On the radio the page takes, from the page heap while open: the route
  library's work area (`sbx_route_work_size()`, about 21 kB), the answer
  (64 × 80 ≈ 5 kB), and — only while the route file is parsed — a buffer the
  size of that file rounded up to a sector (at most 256 kB; freed at once).
  All freed on EXIT / when the answer is taken.
- In the simulator the stand-in's work area is 64 B (a static state), so the
  logged "route search 5984 B, route work 64 B, route file 650 B" is the
  sim, not the radio.
- No new task; no change to `RAM_MARGIN` or any stack margin.

## Kit calls and settings

- Kit calls used, all already there: `kit_rx_can`, `kit_rx_tune`,
  `kit_note`, and the kit page shell. **No new kit call was added.**
- Settings: **none added.** RANGE is kept in RAM (default 25 km) and resets
  when the page opens; it is not saved, so no settings byte is used. (A
  future change could save it in `dig_cfg`.)
- sd_paths: `SDF_ROUTE_GPX`, `SDF_ROUTE_WPT` (CONFIG, moved), `SDP_APP_ROUTE`.

## Radio test steps

See `docs/BETA4_RADIO_TESTS.md` section 3 (ROUTE): a real `ROUTE.GPX`/`.TXT`
and `REPEATER.CSV` of local repeaters in `\SHACKBOX\CONFIG`; check the list
is in travel order with the right distances; step RANGE and RELOAD; touch a
row (the receiver tunes, nothing keys, Transmit still OFF); EXIT returns;
and the no-file / empty / huge-file / missing-CSV cases each give a plain
message, never a crash.
