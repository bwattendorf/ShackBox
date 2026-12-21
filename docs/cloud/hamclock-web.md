# cloud/hamclock-web: HamClock web page (library and browser side)

## Second run, 2026-12-20: solar panel, band table, hotspot, age fade

Built by a cloud session on 2026-12-20 (Bruce's task: "Extend
web/hamclock.* and crates/hamclock: a solar and propagation panel from the
radio's weather cache record; live hotspot and decoded stations with age
fade; a band-conditions table by day and night"). Branch
`cloud/hamclock-web` again (the 12-18 branch was already merged). No radio,
PC-tested only, **nothing in the firmware, nothing run on a radio**.
Endpoints the firmware must serve: docs/HAMCLOCK_ENDPOINTS.md.

### Built

- `crates/hamclock` (still `no_std`, no allocation, no floats):
  - `fade`: one age rule for both sides: 100 % for 15 min, straight down to
    just above 25 % at 1 h, then not sent. The station feed now carries
    `"fade"` after `"age"` and leaves out stations an hour old (format stays
    version 1; one field added; the fixture was regenerated).
  - `hotspot`: callers table (16; call, mode, RF/net, talk group or room
    name, optional place: sent position, grid or prefix point with an
    `approx` flag) and `hotspot_json` (whole at every buffer size).
  - `bands`: ShackBox's own band-condition rule by day and night for five
    HF rows (160-80, 60-40, 30-20, 17-15, 12-10 m) from SFI, Kp, A and
    NOAA R/G, always labelled "estimate", plus "heard" counts from the
    decodes of the last 30 min. The rule and its sources:
    docs/HAMCLOCK_ENDPOINTS.md, "Band conditions".
  - `space`: the panel document (SFI, Kp, A, SSN, X-ray, R/S/G now and the
    next days, ages, source, a why-no-data code and text, the band table).
  - `jstr`: escaping for text that is not a checked call/grid/mode.
- `crates/shackbox-ffi`: `sbx_hamclock_space_json` (reads the WEATHER cache
  record with `weather::cache::load`, read only; crates/weather was not
  changed; merges SWPC files given to `sbx_hamclock_solar_file`),
  `sbx_hamclock_hotspot_caller/_json/_clear/_count/_expire`,
  `sbx_hamclock_state_size`; header and `c/test_hamclock.c` extended.
- `web/hamclock.js`: `fadeAlpha`, `callerStyle`, `checkDoc`/`parseDoc`
  (refuses anything that is not a version 1 document with its list),
  `nextDelay` (back-off), `isDayAt`, `bandRows` ("Heard" over the estimate
  in the column for the time of day at the operator's position),
  `solarTiles` (value plus a word and a colour class), `spaceLine`,
  `hotspotRows`.
- `web/hamclock.html`: a panel column (beside the map from 640 px wide,
  under it on a phone): sun and geomagnetic tiles, NOAA scales for the next
  days, the reason line, the band table (colour plus words: Good, Fair,
  Poor, Heard, ?), the hotspot list, the station list; hotspot callers on
  the map as pink diamonds (hollow when approximate) with the same fade;
  each document polled on its own with back-off, keeping the last good
  copy. **Removed: the opt-in "NOAA from here" button** (the browser
  fetching SWPC): the task asked for no outside requests, and the radio now
  serves space weather itself. Browser storage use is wrapped in try/catch.
- `web/test/hamclock_panels.test.js` (node), `web/test/hamclock_shots.js`
  (Playwright, dev only), screenshots in `docs/images/hamclock/` (168 KB,
  256 colours): phone 380x800, desktop 1366x768, the phone panels in full,
  and the no-data state.

### Tests that ran (2026-12-20, this container, Linux x86-64)

- `cargo test -p hamclock --release`: unit tests plus `tests/feed.rs`
  (now also the fade and gone stations), `tests/hotspot.rs` (fixture byte
  for byte, every buffer size, replace/keep place/oldest out/expiry, 16
  longest records), `tests/space.rs` (fixtures, every buffer size gives
  all or nothing, widest document fits 1536, every no-data reason, old
  values shown but not used, a storm lowers the table). The JSON parser
  used by all three was moved from feed.rs to `tests/common/json.rs`
  unchanged. Band rule by relation over 35,280 input sets: more flux never
  worse; higher K, A, R or G never better; R never touches the night.
- `cargo test -p shackbox-ffi --release --lib hamclock`: the space panel
  from a real cache record written by `weather::cache::save` (and a
  corrupted one ignored), hotspot callers through the C calls.
- `cargo test --workspace --release`: 2026 passed, 0 failed, 31 ignored
  (the ignored ones are the existing real-recording tests).
- `cargo clippy --workspace --all-targets -- -D warnings`: clean.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`: ok.
- `make -C crates/shackbox-ffi/c test` (gcc 13, Open705 develop clone for
  `modes.h`): every C test passes, `test_hamclock: ok (state 6140 bytes)`.
- `node web/test/hamclock.test.js firmware/card/WORLD.MAP`,
  `hamclock_panels.test.js` (fixtures read and checked; bad, cut, HTML,
  wrong-version and list-less documents refused; fade from the radio and
  the page's own rule agree; band table with heard by day, night and no
  position; tiles, levels and old marks; hotspot rows; back-off; day or
  night), and the other web tests (fieldday, mapmake, o7map, webmic,
  webptt): all ok.
- `node web/test/hamclock_shots.js` (Playwright's headless Chromium) at
  380x800 and 1366x768 with the fixtures, the no-data documents and broken
  JSON: no script errors, no request outside the local server, no sideways
  scrolling, panels filled as expected. The screenshots were read by eye;
  two layout faults were fixed after the first look (the hotspot table cut
  off on the right, the map stuck to the top on a desktop).
- Not run: `cargo fmt --check` (the repository is not rustfmt-clean
  already; new code follows the existing wide style).

### RAM

- ARM (`armv7a-none-eabihf`, `nm`): `hamclock_if::G` 5052 -> 6140 bytes
  (+1088, the 16 hotspot callers; it sits in `.data`, as before). Whole
  library: text +12,313 bytes, data +1,088, bss unchanged (`size -t`
  against master d6e7714).
- PC (x86-64): `sbx_hamclock_state_size()` 6140.
- Stack: the space writer reads the cache record into a `Weather` (about
  3.6 KB) plus ~1.5 KB of output; the feed/hotspot writers at most 768 bytes
  of scratch. Not measured on the ARM (no `stack_depth.py` run here).

### Not done / not tested

- Nothing in the firmware: no `/hamclock/space.json` or `/hamclock/hotspot.json`
  handlers, no calls from the hotspot to `sbx_hamclock_hotspot_caller`, no
  `sbx_wx_cache_save` buffer passed to the space call. Never on a radio;
  the page's load on the radio's web server (three polls) is unmeasured.
- The band rule is an estimate never compared with real band openings; the
  NOAA scale wording behind its direction was from memory (the SWPC scales
  page was found by search but could not be opened here). The flux
  thresholds are ShackBox's own round numbers. Scout/decode "heard" is the
  only real evidence it shows.
- 6 m and up are not in the table (sporadic E is not predictable from these
  numbers).
- Hotspot positions only as given: no talker-alias/DPRS parsing here, no
  online lookups.
- Map labels crowd where many stations sit close together (seen in the
  desktop screenshot over New England); not addressed.
- Tried only in headless Chromium (Playwright), not Firefox, Safari or a
  real phone.

## First run, 2026-12-18

Built by a cloud session on 2026-12-18 with no radio. PC-tested only.
Not merged into master; the local session reviews and merges, and adds
the firmware endpoint. Item: "HamClock web page (Bruce, 2026-12-18)".
Design and formats: docs/HAMCLOCK_WEB.md.

## What was built

- `crates/hamclock` (no_std, no allocation, no floating point):
  - `spots`: heard stations, one entry per call and source (FT8, FT4,
    WSPR, APRS, DV), placed by a sent position, a grid centre or a call
    prefix's point; the newest report kept; the oldest given up when full;
    expiry.
  - `feed`: the page's JSON (own position and grid, UTC, frequency, band
    and mode, solar values each with its time, stations newest first).
    Always whole JSON, never half a record, at any buffer size.
  - `grid` (Maidenhead 2-8 characters, both ways), `band` (names 2200 m to
    70 cm), `time` (UTC dates and ISO time tags).
  - `solar`: readers for NOAA SWPC's planetary K JSON (2026 object layout
    and the older header-row layout), 10.7 cm flux JSON, GOES X-ray JSON,
    daily solar and daily geomagnetic text files; `Solar::merge` keeps the
    newer value. With them a small JSON walker (`jscan`) and an integer
    decimal parser (`num`).
- `crates/shackbox-ffi`: `src/hamclock_if.rs`, `include/shackbox_hamclock.h`
  (`sbx_hamclock_clear/count/expire/spot/solar_file/solar_clear/
  solar_get/json`), `c/test_hamclock.c` (in the Makefile). 96 stations,
  about 5 KB of `.bss`. Integers and pointers only; `abi_guard` lists the
  new file and header.
- `web/hamclock.html` + `web/hamclock.js`: the page (map from the radio's
  `WORLD.MAP`, day/grey line/night and sub-solar point computed in the
  browser, own position, stations by source/fix/age, clocks, radio and
  solar header, station list when there is room, tap for distance and
  bearing, centre on own longitude, optional "NOAA from here" fetch by the
  browser). Responsive from phone portrait to ultra-wide.
- Docs: docs/HAMCLOCK_WEB.md (feed format, wiring proposal, page, solar
  research: sources, terms, HTTPS), docs/PROVENANCE.md rows.

## Tests that ran

All on 2026-12-18, on this branch (master 8561dde2 plus these commits):

- `cargo test -j 2 --workspace --release` (Windows host): 1228 passed,
  0 failed, 27 ignored (the ignored ones are real-recording tests,
  including the new `real_swpc_files`).
- `crates/hamclock`: 28 unit tests (number parser, time tags against
  Python's datetime, every day 1970-2105, Maidenhead both ways through
  every subsquare pattern, bands, the table, the JSON walker on broken,
  deep and cut input); `tests/feed.rs` (the feed parsed by an independent
  strict JSON parser at every buffer size from 0 up: whole JSON or
  nothing, the newest first, never fewer stations in a bigger buffer; the
  documented example byte for byte; unknown parts left out; 64 longest
  records); `tests/solar.rs` (each reader on made-up SWPC files in both
  K-index layouts, merging, wrong files refused, every cut of each file,
  every flipped byte of the text files).
- Ignored test run by hand on the real SWPC files of 2026-12-18 (not
  committed): all five read; the page's JS readers gave the same values.
- `cargo clippy -j 2 --workspace --all-targets`: no warnings.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`: ok.
- `make -C crates/shackbox-ffi/c test` in WSL (gcc, Open705 clone for
  `modes.h`): all C tests pass, `test_hamclock: ok` included.
- `node web/test/hamclock.test.js firmware/card/WORLD.MAP`: ok (also
  `node web/test/o7map.test.js`: ok). `web/test/webptt.test.js` fails on
  this Windows checkout only because `core.autocrlf` gives its vectors file
  CRLF endings: not from this branch, not changed.
- Headless Chrome screenshots against a mock radio (a node script serving
  a made-up feed and the real WORLD.MAP; not committed) at 1600x900,
  2560x1080, 800x480, 600x1000 and with no map and no radio: map, night
  and grey line, sun, stations, labels, header, list placement and the
  fall-backs looked right. (A 390-pixel-wide window could not be tested:
  headless Chrome lays out wider than that.)

## Not done / not tested

- Nothing in the firmware: no web server endpoints, no decoder calls to
  `sbx_hamclock_spot`, no solar fetching. Never run on a radio; the
  feed's size and the page's load on the radio's web server are unmeasured.
- The radio's Wi-Fi module was not checked for HTTPS (TLS) client support;
  SWPC requires HTTPS, so the radio cannot fetch it until that is known.
  The ESP32 companion path is documented, not built.
- The page's "NOAA from here" fetch was not run live in a browser (its
  readers were run in node on real SWPC files, and SWPC's CORS header was
  checked with curl).
- The "Centre on me" view was checked by the node projection test only,
  not in a screenshot (it needs a click or local storage).
- No propagation estimates (MUF, band conditions): only the raw solar
  numbers.
- The map is the 1-degree `WORLD.MAP`: blocky on a large screen (smoothed
  when scaled). A finer map would be a second, larger file.
- Prefix-placed DV stations need the firmware's prefix table; the library
  only stores the point it is given.
