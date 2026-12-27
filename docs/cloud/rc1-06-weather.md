# cloud/rc1-06-weather: job 06 (Weather)

Branch `cloud/rc1-06-weather`, from `cloud/b4-rc-next`. Job 06 of
docs/cloud/RC1_JOBS.md: "A source outside the US, hourly forecast, a
FUNCTION key, a radar picture if a free source allows it (read its terms
and say so)."

PC/host tested only. The cloud cannot build for ARM or run a radio, so the
library and FFI are checked with `cargo test`, the firmware formatters and
the fetch glue with the host-test harness (the fake library stands in for
shackbox-modes), and the LVGL files are reviewed but not compiled here.

## What was already there (so it was not rebuilt)

- The WEATHER card app, the NWS + SWPC fetch, the units keys, the cache
  record, the "why no data" reasons and the planner (firmware/docs/WEATHER.md).
- The Open-Meteo and MET Norway **readers** in `crates/weather`
  (`openmeteo.rs`, `metno.rs`) from the earlier cloud passes
  (docs/cloud/weather-world.md, weather-metno.md). They were parsers only:
  nothing fetched them, and the page could not show them. Job 06 wired
  Open-Meteo through the planner, the request builder, the FFI and the
  page, and added the hour-by-hour forecast.

## Built (this branch)

### A source outside the US (Open-Meteo), end to end

- `crates/weather/plan.rs`: a new resource `Res::World` and a `Planner.world`
  flag. When `/points` answers 404 (outside NWS coverage) the planner no
  longer gives up: it switches to the world source and fetches `Res::World`
  (Open-Meteo: current + daily + hourly in one answer), hourly. It re-checks
  NWS coverage on a far move (an RV driving back into the US returns to the
  NWS). Space weather (SWPC) is fetched either way. The "why no data" line
  follows whichever source gives the page's forecast.
- `crates/weather/request.rs`: `Host::World`, `url_for(Res::World)` building
  the Open-Meteo URL from the position, and `WORLD_DAYS`/`WORLD_HOURS`.
- `crates/weather/fetch.rs`: `WORLD_KEYS` (the Open-Meteo member names) and
  `keep_for(World)`, so the answer is reduced into the 16 kB buffer like the
  others. `PATH_CAP` 240 -> 512 (the Open-Meteo path is ~480 bytes).
- The firmware fetch loop (`app/wx_fetch.c`) is **unchanged** for the source:
  the URL and host come from the library, so the generic loop fetches
  Open-Meteo as it fetches the NWS. Only its buffers grew: `req[400]`->`[640]`
  and the local `url[256]`->`[560]` (the Open-Meteo request is the longest).

### The hour-by-hour forecast

- `crates/weather/openmeteo.rs`: `Hour`/`Hourly<H>`, `parse_hourly`,
  `Hourly::parse_into` (reads the `hourly` block of the same answer), the
  `HOURLY_VARS` list, and a `forecast_hours` parameter on `url()`.

### The FFI surface and the page

- `crates/shackbox-ffi/src/weather_if.rs`: `Res::World` is parsed into the
  FFI state (`world_fc` + `world_hr`, **not** in the cache record, refetched
  after a restart). The getters draw from it when the planner is on the
  world source: `sbx_wx_current_in` returns the world current; new
  `sbx_wx_day_in` (daily high/low) and `sbx_wx_hour_in` (hour-by-hour);
  `sbx_wx_status_in` gains `source` (0 NWS / 1 world) and `hours`, and its
  `periods`/`have_current`/`age` follow the source.
- `include/shackbox_weather.h`: `SBX_WX_RES_WORLD`, `struct sbx_wx_day` /
  `sbx_wx_hour` and their getters, `source`/`hours` in `sbx_wx_status`, and
  the doc (Open-Meteo as the outside-US source, the bigger buffers).
- `apps/weather/wx.c`: `wx_day_text` ("Wed  7/-3F  60%  NW 18 mph  Light
  rain", high/low) and `wx_hour_text` ("12z 5F  20%  SW 15 mph  Overcast",
  the hour in UTC).
- `apps/weather/wx_ui.c`: outside NWS coverage the forecast rows show the
  next few hours then the daily outlook, and the credit line switches to
  "Weather data by Open-Meteo.com" (CC BY 4.0 asks for it). The NWS view is
  unchanged.
- `sim/fake_weather.c`: the two new symbols so the simulator and the
  WX_FAKE_LIB test build link (the stand-in keeps the NWS view).

### A FUNCTION key

- `app/radio_ui.c`: a **WX** tile on the FUNC popup (ShackBox's FUNCTION
  screen) opens the WEATHER page, like the LOG/HISTORY launcher tiles. The
  popup reaches at most ~10 tiles (FM), under the 12 cap.

### Words and docs

- `lang.py`: `WX_CREDIT_WORLD`, `RADIO_WX`, `RADIO_OPEN` (English and
  Japanese), `str_id.h`/`str_en.c`/`str_en_base.c` regenerated.
- `docs/SERVICES.md` + `site/services/index.html` (an Open-Meteo row, status
  "Not needed", CC BY 4.0, credited); `docs/PROVENANCE.md` (the hourly block
  and `world.http`); `firmware/docs/WEATHER.md`; `docs/MANUAL.md`;
  `docs/IDEAS.md` (the weather item's RC1 status).

## Settings bytes

None used. The job's four bytes `pad_j06` (SETTINGS.BIN 972..975) are left
free: the units byte (860) already covers the page, and the world forecast
is transient (not saved), so no new setting was needed. `firmware/docs/
SETTINGS_MAP.md` is unchanged (pad_j06 stays reserved for job 06).

## Radar: read the terms, and the recommendation

The job asks for "a radar picture if a free source allows it (read its
terms and say so)."

- **A free source does allow it: RainViewer** (api.rainviewer.com). Its
  public weather-maps API needs no key and no registration, and the FAQ
  says there is no paid tier. But its Terms say the API is "available for
  **personal and educational use only**" (the FAQ widens this to "personal,
  educational, and small-scale community use"); it is "not intended for
  high-volume commercial applications", has no SLA, and the radar data's
  owners can have data removed. **Attribution is mandatory**: "Weather data
  by RainViewer" with a link to https://www.rainviewer.com/. It asks callers
  to "cache aggressively and avoid hammering endpoints." The radar is PNG
  map tiles (256 or 512 px, Web-Mercator x/y/z, max zoom 7), the past two
  hours at 10-minute steps, indexed by a `weather-maps.json`. (Terms, FAQ
  and the Weather Maps API page read 2026-12-26; see Sources below.)
  So a free, global source would permit it for a free beta radio, with the
  attribution and caching above.

- **Why it is not built for RC1.** A radar "picture" from RainViewer is
  PNG map tiles that must be decoded and composited onto a Web-Mercator map
  with the station centred, then drawn on the 480x272 screen. The radio has
  no PNG decoder or map-tile compositor in the WEATHER path, the Wi-Fi
  module's TLS fetch and the 16 kB answer buffer are sized for small JSON,
  and the RAM for tile bitmaps is not there while the page is open. The
  honest verdict: the terms allow it, the engineering does not fit RC1.
- **Where it could live later.** The radio's Wi-Fi web page (a browser
  renders the tiles, so no on-radio PNG/compositing) is the natural home,
  with the RainViewer credit, OFF by default, caching as the terms ask;
  or an on-radio radar once a tile decoder/compositor exists (beta.4+).
  NOAA's RIDGE radar is US-only, so it does not help outside the US; MET
  Norway's radar is Norway-only. RainViewer is the one free global option.
- Nothing connects to RainViewer in this branch (no code, no test), so it
  is **not** in docs/SERVICES.md yet; add its row when the web-page radar is
  built.

## Tests (PC/host only; nothing contacted a live service)

- `cargo test -p weather --release`: 110 pass, 0 fail (openmeteo 8 -> 11
  with the hourly tests; new planner world tests; a request/path/buffer
  size guard; the `world.http` answer driven through the reduce->parse loop
  in every piece size).
- `cargo test -p shackbox-ffi --release --lib weather`: 7 pass, 0 fail,
  including `outside_coverage_the_world_source_fills_the_page` (an Open-Meteo
  answer fed through `sbx_wx_done_in` fills the current, days, hours and the
  status source end to end) and `world_counts_match_the_request`.
- `cargo clippy` on both crates (`--all-targets` for weather, `--lib` for
  the ffi): clean. `cargo build -p weather --target armv7a-none-eabihf`:
  builds `no_std` for the radio's target.
- Host tests (the fake library stands in): `test_wx` 92/0 (the day and hour
  formatters, the RES_WORLD name), `test_wx_fetch` 308/0.
- `lang.py gen --check` 0 failed; `test_lang.py` 1211/0; `test_tr_choice`
  282/0; `test_services.mjs` 115/0; `test_tx_paths.py` 81021/0 (the weather
  app still names nothing that transmits and no new network call).

## Not compiled in the cloud (the merge/laptop must build)

- `app/radio_ui.c` and `apps/weather/wx_ui.c` are ARM + LVGL; there is no
  host build for them here. They were written to the existing patterns
  (`menu_ui_show(P_WEATHER)` and the LOG/HISTORY launcher tiles already in
  radio_ui.c; the new strings are generated), and reviewed, but the laptop's
  ARM build is the first compile.

## Must be seen on the radio

- Outside NWS coverage: a real Open-Meteo answer (field names, the daily
  bare-date format, the hourly block), the page showing the hours then the
  days, and the "Weather data by Open-Meteo.com" credit.
- An RV move from outside to inside the US returning the page to the NWS.
- The **WX** tile on the FUNCTION popup opening the WEATHER page, and EXIT
  coming back.
- The units keys on the world view (F/C, mph/km/h), and the reason line with
  Wi-Fi off/on.
- The work area grew by the world forecast (`world_fc` + `world_hr`, a few
  hundred bytes): check the page still opens with the heap it is lent.

## What the merge needs

- Build shackbox-modes for ARM (the new `Res::World`, the FFI getters, the
  bigger `PATH_CAP`) and relink the WEATHER app; run the firmware's
  `make test` (this branch ran the weather host tests and the crate tests,
  not the full suite) and the screen self-test.
- Consider persisting the world forecast in the cache record later (a
  WEATHER.BIN version bump), so a restart outside the US shows the last
  forecast at once instead of re-fetching.

## Sources (radar terms, read 2026-12-26)

- [RainViewer Weather Maps API](https://www.rainviewer.com/api/weather-maps-api.html)
- [RainViewer API overview and FAQ (terms, attribution, free tier)](https://www.rainviewer.com/api.md)
- [RainViewer data-source attribution](https://www.rainviewer.com/sources.html)
