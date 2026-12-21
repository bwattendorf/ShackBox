# cloud/weather: weather and space-weather data for the WEATHER page

Built by a cloud session on 2026-12-20 with no radio. PC-tested only. Not
merged into master; the laptop session reviews and merges it. Ideas item:
"Full-screen APRS map, weather and propagation pages", parts (2) and (3),
with the 2026-12-20 "Weather display, more" list (a)-(g).

No network code anywhere: the firmware does the HTTPS request and hands
the bytes in. No radar or precipitation map (as asked).

## What was built

`crates/weather` (`no_std`, no allocation; depends on `crates/hamclock`
and `libm`, both MIT):

| Module | What |
|---|---|
| `nws` | Readers for the NWS API answers: `/points/{lat},{lon}` (office, grid, the forecast / hourly / stations URLs, nearest town and state), the forecast (daily 12-hour periods; the hourly answer has the same shape and reads with the same code), the stations list (nearest station id), the latest observation, and problem+json errors (`Error::Problem(status)`). Both JSON layouts (GeoJSON `properties`, JSON-LD top level) and both number forms (plain `"temperature": 34` + `temperatureUnit`, `"windSpeed": "5 to 10 mph"`, and quantitative values `{"unitCode": "wmoUnit:degC", "value": -1.1}` with `value` or `minValue`/`maxValue`). Units handled: degC, degF, km_h-1, m_s-1, mph, kt, Pa, hPa, m, km, percent, degree_(angle). URLs from an answer are kept only if they start with `https://api.weather.gov/` and are plain (so an answer cannot point the radio at another host). |
| `alerts` | `/alerts/active?point=` readers; kept most important first: severity (Extreme > Severe > Moderate > Minor > Unknown), then urgency, certainty, earliest onset. Only `status: Actual` (no Test/Exercise), `messageType: Cancel` dropped. Up to 8 kept; the rest counted (`dropped`). `is_red()` = Moderate and worse. `active(now)` by `ends`, else `expires`. |
| `swpc` | Space weather: Kp, 10.7 cm flux and planetary A through the `hamclock` crate's existing SWPC readers (reused, not copied), plus a new reader for `products/noaa-scales.json` (R, S, G now; R1-R2 / R3+ chances, S1+ chance and G for today and the next two days). That file is the "simple band-condition data" SWPC publishes: the R scale is the radio-blackout scale. |
| `units` | °F/°C, mph/km/h, inHg/hPa, miles/km from fixed-point values (tenths of °C, tenths of km/h, tenths of hPa, metres), integer arithmetic, rounded. One settings byte (bit 0 °C, 1 km/h, 2 hPa, 3 km); 0 = the US default (°F, mph, inHg, miles), so an old settings file reading 0 gives the US default. |
| `why` | The "why no data" reason: Wi-Fi off, not joined, no position, no internet, rate-limited, refused, outside NWS coverage (404 from `/points`), answer could not be read, stale, waiting. Fresh data is shown as OK whatever else is wrong (except "outside"). `position()`: GPS fix, else the grid square's centre, else none. Each reason has a one-line ASCII text. |
| `plan` | The fetch planner (rules below). |
| `request` | `USER_AGENT` (`"ShackBox"`), `Accept` per resource, URL building (coordinates to at most 4 decimals, trailing zeros dropped, as the NWS wants), `Cache-Control: max-age` and `Retry-After` header readers. |
| `store` | `Weather`: everything the page shows and when each part was fetched. |
| `cache` | The cache record (fixed layout below). |
| `text`, `time` | Inline ASCII strings (escapes undone, other characters become `?`, cut to size); ISO 8601 times with UTC offsets. |

`crates/shackbox-ffi`: `src/weather_if.rs`, `include/shackbox_weather.h`
(`sbx_wx_*`), `c/test_weather.c` (in the Makefile). Integers and pointers
only; `abi_guard` lists the new file and header.

### The fetch planner

- Nothing is fetched unless the page is open, or the background setting is
  ON (`sbx_wx_set_background_in`, OFF by default).
- Page open, refresh intervals: alerts 5 min, current conditions 20 min,
  forecast 1 h, NOAA scales 1 h, Kp and flux 3 h, the daily geomagnetic
  file (A index) 12 h, `/points` and the station list daily. Background:
  each at most once an hour (or its interval if longer), moving or not.
- Never before the answer's `Cache-Control: max-age` ends (capped at a
  day); never the same resource twice within 60 s; never two requests
  within 2 s; one request at a time (90 s time-out).
- Rate limit (429, or 503 with Retry-After): every request to that service
  waits for `Retry-After` (at least 5 s, as the NWS suggests), or a
  back-off when none is given. Other failures back off 1, 2, 4 ... 60 min.
- RV use (page open): moving more than 5 km from where `/points` was asked
  looks it up again at once; the forecast, station list and current
  conditions for the new grid follow, and alerts are asked for the new
  position. Moving less, or sitting still, asks nothing early.
- `/points` 404 (outside the US): not asked again until moved, or a day.
- Order when several are due: points, alerts, forecast, stations, current
  conditions, then SWPC (scales, Kp, flux, A). So alerts come right after
  the grid, for the page to show first.
- After a cache load, what the record holds is not fetched again until due.

### Cache record (version 1, 3164 bytes, little-endian)

`SBWX`, version 1, 0, size (u16), then: position (source u8: 0 none,
1 GPS, 2 grid; lat, lon i32 microdegrees); point (present u8; office
T4; grid x, y u16; forecast URL T96; hourly URL T104; stations URL T96;
city T24; state T4); point time u32; forecast updated u32, count u8, 14
periods (start, end u32; day u8; temp i16; chance u8; wind low, high,
direction u16; name T16; text T64); forecast time u32; station T8;
current conditions (present u8; time u32; station T8; text T32; temp,
dew point, feels-like i16; wind direction, speed, gust, pressure u16;
humidity u8; visibility u32); its time u32; alerts count u8, dropped u16,
8 alerts (severity, urgency, certainty u8; onset, ends, expires u32; event
T40; headline T96); alerts time u32; flux, sunspot number, A, Kp (each
present u8, value u16, time u32); X-ray (present u8, letter u8, tenths
u16, time u32); scales (present u8; 4 days of time u32 and six u8: R, S,
G, R minor %, R major %, S %); space-weather time u32; CRC-32 (IEEE) of
all before it. `Tn` = length byte + n bytes. Missing numbers: `i16::MIN`,
`u16::MAX`, `0xFF`, `u32::MAX`. Reading checks magic, version, size, CRC
and every field (string length and printable ASCII, counts, codes,
scale and percent ranges) and gives all or nothing.

## RAM

- `sbx_wx_*` state: in memory the caller lends (branch lib-lent; before it
  3660 bytes of static): `sbx_wx_work_size` / `_work_init` / `_work_done`, and
  an `*_in` call for each stateful one (3660 bytes on the ARM build before the fetch merge; with the request in
  progress about 4.75 kB, see "RAM and code" below).
- Cache record: 3164 bytes; the firmware needs a buffer that size to save
  or load it (or streams it from the heap while saving).
- The answer buffer is the firmware's: NWS forecasts are a few kB to
  ~15 kB (the hourly forecast is much larger, ~100 kB: it is not in the
  planner), alerts can run to tens of kB in a big storm. The readers walk
  the whole buffer with no copies and no recursion; nesting limited to 32.
- Stack: the readers use small frames; `Alerts::parse_into` builds one
  empty list (about 1.3 kB) on the stack. Not measured on the ARM.
- Code size on the ARM: not measured.

## Terms and limits of the sources (read 2026-12-20)

- **NWS API** (weather.gov/documentation/services-web-API and the API's
  FAQ pages): "All of the information presented via the API is intended to
  be open data, free to use for any purpose"; no fees. A User-Agent that
  identifies the application is required ("this string can be anything");
  contact details are recommended, not required. ShackBox sends
  `User-Agent: ShackBox` and nothing else about the operator, as Bruce
  asked. If NWS ever blocks that string, adding the project's web address
  (`ShackBox (shackbox.app)`) would still name no person; Bruce's call. An
  API key is planned by the NWS "in the future"; nothing to do yet.
- Rate limits: "reasonable rate limits ... not public information"; an
  over-limit request gets an error and "may be retried after the limit
  clears (typically within 5 seconds)". The NWS sends `Cache-Control`
  headers "to advise how long to hold on to a response" and asks clients
  not to use cache-busting query strings (the planner honours max-age and
  never adds any). Grids "may occasionally change", so `/points` should be
  looked up again now and then (daily here). Coordinates with more than 4
  decimals are refused with an error naming the nearest valid point (the
  URL builder rounds to 4). The earlier HamClock research
  (docs/HAMCLOCK_WEB.md) also noted the NWS asks for retries no faster
  than once a minute; the planner's 60 s floor follows it.
- Alerts by point (`/alerts/active?point=lat,lon`) is a parameter of the
  NWS OpenAPI description; the main documentation page only shows
  `?area=`. Not tried against the live API from here.
- **NOAA SWPC** (services.swpc.noaa.gov): US Government work, public
  domain; no published rate limit or usage terms on the data-access page.
  The intervals above (1-12 h) are well under the files' update rates.
  Credit on the page: "Weather: NWS. Space weather: NOAA SWPC." and never
  shown as altered official material (NOAA's disclaimer, see
  docs/HAMCLOCK_WEB.md).
- SWPC changed several JSON products on 2026-03-31 from header-row arrays
  to objects with unquoted numbers (Service Change Notice 26-21); the Kp
  reader takes both layouts. `noaa-scales.json` was not in that notice.
- Outside the US the NWS has no data (`/points` 404): the page says so.
  Another open source for other countries was not chosen here.

## Tests that ran

- `cargo test -p weather --release`: unit tests (text cleaning, ISO times
  with offsets, unit conversions against known values: 0/100/-40 °C,
  37 °C = 98.6 °F, 100 km/h = 62.1 mph, 1013.3 hPa = 29.92 inHg, 1 mile,
  1000 km = 621.4 mi; settings byte; compass; wind strings; why-no-data
  every reason and the order of causes; the planner by relations:
  page closed + background OFF fetches nothing, every resource once in
  order then nothing, intervals never beaten, background at most hourly,
  moving 20 km refetches, 1 km does not, a larger move threshold ignores
  the same move, max-age honoured and capped, rate limit holds one
  service only, back-off grows, outside-US not asked again until moved,
  one request at a time, a restored planner does not refetch), reader
  tests on the hand-made fixtures, robustness (every cut of every fixture,
  ~18,000 random byte changes, a 5000-period forecast, a 100 kB string, a
  5000-digit number, 10,000-deep nesting, 100 kB of `{`), cache round
  trip, every single-bit flip and every truncation refused, 3000 random
  field changes under a re-made CRC never panic.
- `crates/shackbox-ffi`: `abi_guard` (no float in any `sbx_wx_*`
  prototype), the reason lines match the crate.
- `make -C crates/shackbox-ffi/c test_weather && ./test_weather`: the whole
  loop through the C interface (planner URLs and order, every answer,
  status, a period and the current conditions in US and metric units,
  alerts in order and red, space weather, cache save / damaged load
  refused / load / offline age / no refetch, a 429 holding NWS but not
  SWPC, a 404 outside the US).
- Workspace, clippy, ARM build and the other C tests: see the end of this
  file.

Not tested: any real NWS or SWPC answer (no network from the tests; the
fixtures are hand-written from the documented layouts); anything on the
radio; ARM timing, stack and code size.

## What the firmware still needs

1. The TLS connection only (the Wi-Fi module's TLS, or the TLS the
   Winlink/POTA work brings): the request, the HTTP reading and the
   redirects are now in the library (see "2026-12-21: fetching" below).
   Call `sbx_wx_set_net_in` from the Wi-Fi state and
   `sbx_wx_set_position_in` from the GPS and the My Station grid.
2. The MENU **WEATHER** tile and a FUNCTION screen key opening the page.
3. The page: alerts first in red (`sbx_wx_status.alerts_red`,
   `sbx_wx_alert_in`), current conditions, today and the next 3 days from the
   12-hour periods, the place name, the reason line and the age of the
   data when not OK (`sbx_wx_reason_text`), "position from grid" when
   `pos_src` is 2, and the credit line.
4. SET: the units (one settings byte, renumbered at the int16 merge with
   the other new bytes) and the background switch (OFF by default).
5. The cache file (e.g. `\SHACKBOX\CONFIG\WEATHER.BIN`, a new `sd_paths`
   entry): load at start, save after each good answer.
6. The CLOCK page's solar panel: flux, Kp, A and the R/S/G scales from
   `sbx_wx_space_in` (the HamClock feed could take them too).
7. Add WEATHER to the nightly UI test and the site's workbench.

## Checks run at the end

All run 2026-12-20 on this branch (toolchain 1.97.0):

- `cargo test --workspace --release`: 1633 passed, 0 failed, 30 ignored
  (267 test binaries). The weather crate (48 tests) and the ffi library
  tests (123) were run again after the last planner change: all pass.
- `cargo clippy --workspace --all-targets --release -- -D warnings`: clean.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:
  builds.
- `make -C crates/shackbox-ffi/c test` (against a fresh clone of Open705
  develop for its `modes.h`): every C test passes, `test_weather`
  included.

## 2026-12-21: fetching (branch cloud/weather-fetch)

Built by a cloud session with no radio, on Bruce's go-ahead for weather
fetching over Wi-Fi (2026-12-20). Still no network code: the firmware
opens the TLS connection and moves the bytes; everything else is here.

### Built

| Module | What |
|---|---|
| `request` | `USER_AGENT` stays `"ShackBox"` (the branch had made it `"ShackBox/<version>"`; the merge into master put it back to the product name only, Bruce's rule). `build_request`: `GET path HTTP/1.1`, `Host`, `User-Agent`, `Accept` (`application/geo+json` for the NWS, `*/*` for SWPC), `Connection: close`, and nothing else (no cookies, no call sign, no e-mail, no other header; a test lists the header names). `split_url` takes only `https://` on `api.weather.gov` or `services.swpc.noaa.gov` (port 443 at most, no user info, no `.`/`..` segments, no unsafe characters). `http_date`: IMF-fixdate (`Retry-After` as a date). The position in the `/points` and `/alerts` URLs is rounded to 4 decimals (about 11 m) as the NWS asks, and **it is sent to the NWS**: that is how a local forecast is asked for. |
| `http` | Streaming HTTP/1.1 answer reader, any piece size (1 byte works): status line (`HTTP/1.0` or `1.1`, 100..599; 101 refused; up to 4 interim 1xx answers skipped), headers matched case-insensitively, obs-fold refused, a space before the colon and control characters refused, `Content-Length` (one value, a repeated equal value allowed, two different ones refused, with `Transfer-Encoding` refused), `Transfer-Encoding: chunked` only (gzip or any list refused; we never ask for it), `Content-Encoding` other than identity refused, chunk sizes (at most 7 hex digits), extensions (1 kB), trailers (checked and dropped), CRLF or bare LF (a lone CR refused), body up to the close. Limits: head 16 kB, body as sent 1 MB. Keeps `Cache-Control: max-age` (smallest of several), `Retry-After`, `Location` (256 bytes; two of them or a longer one = no usable Location), whether the type is problem+json. State about 650 bytes. |
| `jsonr` | Streaming JSON reducer into a fixed buffer: keeps only object members whose names a reader uses (per resource, at any depth; array elements kept), drops whitespace, cuts strings at 256 bytes without splitting an escape, refuses literals over 48 bytes, nesting over 32, a buffer overflow, and anything that is not JSON (also inside dropped values). The output is valid JSON and reads exactly as the whole body does (tested on every real answer). State about 120 bytes. |
| `fetch` | One request with its redirects: `begin(res, url)`, `request()` bytes, `feed(data, work)` (More / Complete / Failed), `finish(how, now, work)` -> `Redirect` / `Answer{status, body, max_age, retry_after}` / `NoAnswer` / `Unreadable` / `BadRedirect`, and `Reply::outcome` for the planner. Redirects: 301/302/303/307/308 only, at most 3, `https` and the **same host** only (http downgrade, other hosts, ports, user info, other schemes refused), relative `Location` resolved (absolute path, path relative to the current directory, `//host/...`), fragment dropped, loops (back to any URL already asked in this request) refused. The body of a redirect is not read. Error answers (4xx/5xx) count by their status once the head is in; their bodies are read for framing only and dropped. A text answer (the geomagnetic file) without a length is refused (a cut one would look whole); a JSON one running to the close is taken only if the document is whole. State about 1.1 kB. |
| `plan` | **Fix**: the planner now takes the Wi-Fi state (`set_net(wifi_on, joined)`, down until told) and asks for nothing while Wi-Fi is off or not joined. Before the fix the new test `nothing_is_asked_for_while_wifi_is_down` failed (`wifi false joined false`: the planner asked for every resource with Wi-Fi off); `sbx_wx_set_net` used to feed only the why-no-data line. |

Mapping to the existing reasons (no new reason was needed): no
connection, or nothing received at all -> `NoInternet`; time-out, reset or
close after some bytes but before the answer was complete, bad HTTP,
JSON that is not JSON, an answer too big for the work buffer -> `ParseError`
("Weather answer could not be read"); 429, or 503 with `Retry-After`
(seconds or a date) -> `RateLimited`, the wait handed to the planner;
`/points` 404 -> `OutsideCoverage`; any other 3xx not followed, 4xx and
5xx (NWS problem+json included) -> `Refused`.

### Firmware call order (C)

Merged into master on the lent-memory API (lib-lent): the request in
progress lives in the page's lent state (`work`, `sbx_wx_work_size()`),
and the answer is reduced into a second buffer lent for the request
(`buf`, `sbx_wx_fetch_buf_size()` = 16 kB). On the branch these calls
were `sbx_wx_request` / `_feed` / `_finish` on the old static state, and
its `sbx_wx_work_size` named the answer buffer; on master that name is
the page state's size, so the answer buffer's is `sbx_wx_fetch_buf_size`.

```
sbx_wx_set_net_in(work, wifi_on, joined);  sbx_wx_set_position_in(work, ...);  // as they change
res = sbx_wx_next_in(work, now, page_open, url, sizeof url);       // planner: what, if anything
while (res) {
    n = sbx_wx_request_in(work, host, sizeof host, req, sizeof req); // "api.weather.gov", request bytes
    TLS connect host:443 (SNI = host); send req[0..n)                // firmware
    if it failed: how = SBX_WX_END_NO_CONNECTION
    else for each piece received:
        if (sbx_wx_feed_in(work, piece, len, buf, buf_len) != SBX_WX_FEED_MORE) break;
    close; how = SBX_WX_END_CLOSED / _TIMEOUT / _RESET
    r = sbx_wx_finish_in(work, now, how, buf, buf_len);              // result + why-no-data + planner
    if (r != SBX_WX_DONE_REDIRECT) break;                            // redirect: send again
}
sbx_wx_status_in(work, now, &st);                                    // reason line, age, getters
```

`sbx_wx_finish_in` returns `SBX_WX_DONE_*` (unchanged codes) or
`SBX_WX_DONE_REDIRECT` (1). The planner then decides the next time
(intervals, `max-age`, `Retry-After`, back-off). `sbx_wx_done_in` is still
there for a firmware that has its own HTTP client (it ends any request in
progress). The planner's 90 s
in-flight time-out covers a request and its redirects; the firmware
should give up a connection after about 30 s of silence
(`SBX_WX_END_TIMEOUT`).

### Tested (2026-12-21, all ran)

- Sample answers: real NWS and SWPC answers fetched once (2026-12-21
  ~02:37 UTC) for a made-up position, 40.5 N 75.5 W (and 51.5 N 0.12 W for
  the 404), stored with their HTTP heads in `crates/weather/tests/data/http`;
  the station list and a statewide alert list were trimmed (8 stations,
  12 alerts) and re-chunked. Sources in docs/PROVENANCE.md. The NWS's
  precision redirect (`/points/40.123456,-75.5` -> 301 `Location:
  /points/40.1235,-75.5`) is one of them; the station list and the big
  alert list came chunked from the NWS.
- `crates/weather/tests/fetch.rs`: every answer in every piece size (all
  sizes for answers up to 6 kB, 1..300 plus larger ones for the rest), the
  reduced body read by the existing readers gives exactly what the whole
  body gives; `Cache-Control` reaches the planner; the request has only
  the four headers and no call sign; redirects (real one, relative forms,
  limit of 3, loops, other host/scheme/port, http downgrade, user info,
  `javascript:`, dot segments, missing or double `Location`, a redirect
  cut after its head); 429 with seconds, with a date, without; 503 with
  and without `Retry-After`; 404 on `/points` and elsewhere; 500 with a
  problem+json body; HTML where JSON was expected; gzip; no connection,
  time-out and reset before and after bytes; every truncation of every
  answer (never taken as data; an error answer whose head arrived counts
  by its status); bodies to the close (JSON whole/cut, text refused); a
  64-byte work buffer (refused, never overrun); 9,000 random garbage
  inputs never taken for data; mutated answers never panic and whatever
  is taken is whole JSON.
- Unit tests: `http` (headers, chunking, every refusal, interim answers,
  head-only reading, the body callback refusing), `jsonr` (members kept
  at any depth, commas, cuts, small-number names, 28 malformed documents,
  depth, a full buffer, 20,000 mutations: accepted output re-reduces to
  itself), `request` (dates, request text, URL splitting), `plan` (Wi-Fi).
- C: `test_weather` now also runs the whole loop through
  `sbx_wx_request_in` / `sbx_wx_feed_in` / `sbx_wx_finish_in` on the saved answers
  (redirect then points, then every resource in order in pieces of 1 to
  1460 bytes, status, space weather), a cut answer, no connection, a 429,
  Wi-Fi off and not joined, the User-Agent ("ShackBox" only), and every
  new call refused on a work not made or after `sbx_wx_work_done`.
- On the branch (before the merge, static state): `cargo test --workspace --release`: 2034 passed, 0 failed, 31 ignored.
- `cargo clippy --workspace --all-targets --release -- -D warnings`: clean.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:
  builds.
- `make -C crates/shackbox-ffi/c test` (Open705 develop clone for
  `modes.h`): every C test passes.

### RAM and code

On the branch (static state, ARM symbols): `weather_if::G` grew 3660 ->
4748 bytes (+1088, the fetch state). After the merge into master there is
no weather static: the fetch state is inside the lent page state
(`sbx_wx_work_size()` 4791 bytes on the PC, x86-64, measured by test_weather;
about 4.75 kB on the ARM, from the branch's ARM figure for the same fields, not
measured after the merge). Branch figures that still hold:

- Answer buffer: lent by the firmware, `sbx_wx_fetch_buf_size()` = 16 kB,
  needed only during a request (heap is fine). Reduced sizes
  seen: points 359 B, forecast 4.4 kB, station list 0.7 kB (8 stations;
  the full 106 kB list reduced to about 6 kB in a Python trial of the same rule), observation
  0.8 kB, alerts: 12 statewide alerts 5.2 kB (all 130 kB of Alaska's
  alerts about 13 kB in a Python trial of the same rule), Kp 2.5 kB, flux 10.1 kB, scales 0.8 kB,
  geomagnetic text 3.9 kB (kept whole).
- The answer itself is never held: before this, the firmware needed a
  buffer for the whole answer (up to 110 kB for the station list).
- Code: symbols with `weather` in their name grew from about 47.9 kB to
  64.6 kB on the ARM (inlined code elsewhere not counted). Stack not
  measured on the ARM; no recursion anywhere.

### Terms (read 2026-12-21)

- NWS (weather.gov/documentation/services-web-API): "A User Agent is
  required to identify your application"; "This string can be anything";
  contact information is optional ("If you include contact information
  ... we can contact you"). So `ShackBox` with no contact meets it:
  no conflict with Bruce's "no call sign or e-mail". The page asks for
  nothing more; rate limits are "not public", over-limit requests "may be
  retried after the limit clears (typically within 5 seconds)" (the
  planner waits at least 5 s). "All of the information presented via the
  API is intended to be open data, free to use for any purpose." It says
  `/alerts/active` "redirects internally" (no HTTP redirect seen).
- SWPC (spaceweather.gov/content/data-access): no terms, licence or rate
  guidance stated on the page (it links a disclaimer without text); the
  files are US Government work. Intervals unchanged (1-12 h).

### Not done

- Anything on the radio: TLS, real Wi-Fi, ARM timing and stack.
- The firmware side (TLS connection, the answer buffer, a 30 s silence
  time-out), the WEATHER page and its settings (unchanged from the list
  above).
- `Content-Type` is not checked (an HTML body fails as JSON anyway).
- Answers larger than the work buffer once reduced (none seen) are
  refused as unreadable rather than kept in part.
