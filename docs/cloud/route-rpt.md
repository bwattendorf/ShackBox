# cloud/route-rpt: repeaters along a route

Library (`crates/route`) + C interface
(`crates/shackbox-ffi/src/route_if.rs`, `include/shackbox_route.h`). Given a
route and the user's repeater directory, list the repeaters near the route
**in travel order**, each with its distance from the route and its position
along it. No firmware, no `site/`, no `CLAUDE.md`; nothing transmits.

PC-tested only. Nothing ran on a radio.

## What was built

- **Route parsing.**
  - `route::gpx::parse` — minimal GPX reading (own byte scanner, no XML
    dependency): the `lat`/`lon` of every `<trkpt>`, `<rtept>` and `<wpt>`
    element (namespace prefixes like `gpx:trkpt` allowed, single or double
    quotes), in file order. It always moves forward, so a malformed file is
    skipped past, never looped on. Bad or off-globe coordinates are skipped
    and counted.
  - `route::waypoints` — a plain `lat,lon` per line list (decimal degrees,
    `#` comments and blanks skipped, bad lines counted).
  - Points are integer 1e-7 degrees (as the GPS and the directory use).

- **Nearest approach to the route.** `route::nearest_approach` returns the
  shortest distance from a point to the route and the along-route position
  of that nearest approach. The distance is the great-circle **cross-track**
  distance to each leg (the foot of the perpendicular, clamped to the leg's
  ends), not just the distance to a waypoint, using the same spherical
  `aprs::stations::distance_bearing` the radar view uses — so it is right
  across the date line and near the poles. A one-point route is just that
  point; an empty route (or a point off the globe) gives `None`.

- **Collecting in travel order.** `route::Collector` (memory the caller
  lends for the route points and the result buffer) reads the directory CSV
  via the existing `repeaters::Reader`, keeps repeaters within `N` metres of
  the route (0 = no limit), and holds them sorted by along-route position.
  Each CSV line yields at most one hit at its single nearest approach, so a
  repeater that comes close to two legs is listed **once**. Duplicate rows
  (same output frequency, mode and call) fold to whichever copy is nearer
  the route. When the buffer is full the ones earliest in travel order are
  kept ("the next N coming up"). `route::insert_hit` is the shared
  travel-ordered insert used by both the Collector and the C interface.

- **Optional presets output.** `route::to_presets` turns the kept repeaters
  into one-tap presets, and the C side's `sbx_route_preset_line_in` writes
  one as a preset-file line — both through the shared `presets::rpt`
  builder, so a preset only tunes to the repeater's output with its offset
  and tone and opens the right page. There is no transmit, PTT or power
  field anywhere in the path.

- **C interface** (`route_if.rs`, `shackbox_route.h`): caller-lent work area
  (`sbx_route_work_size/_init/_done`, about 21 kB), build the route
  (`sbx_route_point_in`, `sbx_route_gpx_in`, `sbx_route_waypoints_in`), then
  `sbx_route_begin_in(max_m)`, feed the CSV with `sbx_route_line_in`, and
  read with `sbx_route_count_in` / `sbx_route_get_in` / `sbx_route_stats_in`
  / `sbx_route_len_m_in` / `sbx_route_preset_line_in`. Integers and pointers
  only; no float crosses the ABI (`along_m` is `uint64_t`). Caps:
  `SBX_ROUTE_MAX_PTS` 2000 route points (the caller decimates a longer
  track), `SBX_ROUTE_MAX` 64 kept repeaters.

## Formats: documented vs from an unmerged crate

Everything used is on **master**, read from its documented format, not from
an unmerged branch:

- Repeater CSV: `crates/repeaters` + `docs/REPEATERS.md` (on master). This
  crate depends on `repeaters` directly (its `Reader`, `Repeater`, `Found`,
  `fixed`).
- Preset file: `crates/presets` + `docs/PRESETS.md` (on master). This crate
  depends on `presets` and reuses `presets::rpt::from_found` and
  `Preset::write`.
- GPX: read by this crate's own scanner from the public GPX 1.1 element
  names (`trkpt`/`rtept`/`wpt` with `lat`/`lon` attributes); no third-party
  code.

## Tested

Made-up repeaters and a made-up route only (no real positions):
`crates/route/tests/route.rs` (16 tests) and
`crates/shackbox-ffi/c/test_route.c`.

- A repeater just inside (~2.2 km) vs just outside (~5.6 km) `N`=3 km of a
  **leg** (its nearest approach is mid-leg, far from either waypoint, so the
  leg distance is what counts, not the waypoint distance — asserted).
- Travel order correct when repeaters are fed out of order (along positions
  strictly increasing).
- A repeater near the **corner** of an L-shaped route (close to two legs)
  listed once.
- Duplicate rows fold to the nearer copy.
- A route crossing the **date line** (short cross-track distance, not the
  long way round) and one **over the pole**.
- An **empty route** (no collector, no approach) and an **empty directory**
  (nothing kept); a point off the globe and a route with a bad point
  refused.
- A full buffer keeps the earliest in travel order.
- GPX: track points in order; a bad row (missing `lon`, unparseable number)
  skipped and counted; a namespaced `rtept`; GPX feeding the collector.
- Waypoint list with comments, spaces and a bad line.
- **Fuzz**: 40,000 mutated inputs through the GPX reader, the waypoint
  reader and the CSV collector — no panic, no endless loop, results bounded
  by the buffers.
- C: struct layout/offsets, bad-work refusal, waypoint + GPX + manual-point
  routes, travel order and leg distance, the preset line (contains the
  frequency and `;FM;`, no `tx`/`power`), the date line, and refusal after
  `work_done`.

Checks that ran (all passed):

- `cargo test -p route --release` (16), `-p presets` (15), `-p repeaters`.
- `cargo test -p shackbox-ffi --release --lib` (164, incl. the `abi_guard`
  no-float check and the `route_if` struct-layout test).
- `cargo clippy --workspace --release -- -D warnings`, and
  `cargo clippy --all-targets -p route -p shackbox-ffi -- -D warnings`.
- `cargo build --release --target armv7a-none-eabihf -p route -p
  shackbox-ffi`.
- C: `make test_route` → `test_route: ok`.

## Not done / not run

- The full `cargo test --workspace --release` did not finish inside this
  session's time budget (the workspace has many heavy suites). The crates
  this branch adds or touches (route, shackbox-ffi, presets, repeaters) were
  tested directly and pass. Note the two **pre-existing** master failures
  recorded in CLAUDE.md (an `ais` test-helper shift overflow and an `update`
  test stack overflow) are unrelated to this branch; the laptop should run
  the full workspace suite before merging.
- Nothing ran on a radio. No firmware page: the firmware would own the work
  area (heap while the route page is open), read the GPX/waypoint file and
  the directory from the card, draw the list and let a tap open a preset.
- Speed is O(points × repeaters) — each repeater is tested against every
  leg. Fine on a PC for a one-shot; not measured on the Cortex-A9. A long
  track should be decimated (the FFI caps at 2000 points).
- The elevation, time and other GPX fields are ignored (only lat/lon).
