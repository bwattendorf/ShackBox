# HamClock web page

A full-size HamClock-style page served by the radio's Wi-Fi web server and
drawn entirely in the browser: world map, grey line and night, the
sub-solar point, your position, the stations the radio decodes (FT8, FT4,
WSPR, APRS, digital voice), UTC and local time, frequency, band and mode,
and solar numbers. The radio only sends one small JSON document and the
map file, so its own screen stays free. Same design as the APRS web map
(`web/aprsmap.html`, `crates/aprs/src/json.rs`).

Since 2026-12-20 also a solar and propagation panel, a band-conditions
table (an estimate) and the hotspot's callers: endpoints and rules in
docs/HAMCLOCK_ENDPOINTS.md (that file supersedes the endpoint list below).

Status: library, C interface and page built and tested on a PC (see
docs/cloud/hamclock-web.md). Nothing is in the firmware yet; the web
server endpoints below are a proposal for the local session.

The idea follows the public descriptions of WB0OEW's HamClock. Its source
licence could not be confirmed, so none of its code, artwork or text was
used (docs/PROVENANCE.md).

## Pieces

| Where | What |
|---|---|
| `crates/hamclock` | `no_std`, no allocation, no floats: the station table (`spots`), the feed writer (`feed`), Maidenhead and band helpers, SWPC readers (`solar`) |
| `crates/shackbox-ffi/src/hamclock_if.rs`, `include/shackbox_hamclock.h` | `sbx_hamclock_*`: integers and pointers only |
| `web/hamclock.html`, `web/hamclock.js` | the page; `hamclock.js` holds the parts the node test checks |
| `web/test/hamclock.test.js`, `web/test/hamclock_feed.json` | node test; the feed example both sides check |

## Firmware wiring (proposal)

- Each decoder, when it places a station, calls `sbx_hamclock_spot_in(work, call,
  src, fix, grid, lat_e6, lon_e6, mode, khz, snr, now)`:
  FT8/FT4/WSPR with the grid from the message (`SBX_HC_AT_GRID`); APRS with
  the packet's position (`SBX_HC_AT_POS`); D-STAR DPRS / GPS data with
  `SBX_HC_AT_POS`; other DV callers with the prefix table's point
  (`SBX_HC_AT_PREFIX`, the CLOCK page's `prefix_tab.c`). `now` is any
  seconds clock (the same one given to `sbx_hamclock_json_in`).
- `sbx_hamclock_expire_in(work, now, 3600)` now and then (the page stops drawing a
  station after an hour anyway).
- Web server (Open705 `src/wifi/web.c` style):
  - `GET /hamclock` or `/hamclock.html` -> `web/hamclock.html`
  - `GET /hamclock.js` -> `web/hamclock.js` (same folder as the page)
  - `GET /hamclock/feed.json` -> `sbx_hamclock_json_in(work, now, utc, has_own,
    lat, lon, grid, hz, mode, buf, cap)`, `Content-Type: application/json`,
    `Cache-Control: no-store`. 4 KB holds the head and about 25 stations
    (about 135 bytes each); 8 KB about 55; 14 KB all 96.
    A smaller buffer gives fewer (the newest) stations, never
    broken JSON.
  - `GET /hamclock/world.map` -> the bytes of `\IC-705\WORLD.MAP` (5.6 KB,
    the CLOCK page's map). Without it the page draws a plain sea and
    graticule.
- RAM: 96 stations x 52 bytes = about 5 KB of `.bss`, plus the solar
  values; the writer needs about 1 KB of stack.

## Feed format (version 1)

One JSON object, integers written as decimals (no floating point on the
radio):

```json
{"v":1,"now":1000,"utc":1797600000,
 "own":{"lat":41.500000,"lon":-73.000000,"grid":"FN31mm"},
 "radio":{"hz":14074000,"band":"20m","mode":"USB"},
 "solar":{"sfi":86.0,"sfi_t":1797544800,"ssn":30,"ssn_t":1797465600,
          "a":5,"a_t":1797465600,"kp":1.33,"kp_t":1797589600,
          "xray":"B1.6","xray_t":1797593340},
 "stations":[
  {"call":"N0CALL-9","lat":41.250000,"lon":-72.750000,"grid":"FN31pg",
   "fix":"pos","src":"APRS","mode":"APRS","band":"2m","khz":144390,"age":10},
  {"call":"K1ABC","lat":42.500000,"lon":-71.000000,"grid":"FN42",
   "fix":"grid","src":"FT8","mode":"FT8","band":"20m","khz":14075,"snr":-12,"age":30},
  {"call":"K1ABC","lat":39.000000,"lon":-98.000000,
   "fix":"prefix","src":"DV","mode":"DMR","age":50}]}
```

(`web/test/hamclock_feed.json` is the full example, byte for byte what the
library writes.)

| Field | Meaning |
|---|---|
| `v` | format version, 1 |
| `now` | the radio's seconds clock the ages are measured on |
| `utc` | UTC, seconds since 1970; left out if the radio does not know it (the page then uses the device's clock) |
| `own` | your position (degrees, six places) and 6-character locator (the one given, else worked out); left out without a position |
| `radio` | tuned frequency in Hz, its band name when inside an amateur band, the mode text; left out when `hz` is 0 |
| `solar` | each value with the UTC time it is for (`_t`); left out entirely when nothing is known. `sfi` 10.7 cm flux (sfu, one decimal), `ssn` sunspot number, `a` planetary A, `kp` planetary K (two decimals), `xray` GOES 0.1-0.8 nm class |
| `stations` | newest first. `call`; `lat`/`lon` where to draw it; `grid` (left out for prefix-placed); `fix` how the place is known: `pos` (sent a position), `grid` (middle of its locator), `prefix` (a point in its call's country: approximate); `src` FT8/FT4/WSPR/APRS/DV; `mode` (DMR, D-STAR...; the source's name if none); `band` and `khz` (left out when unknown); `snr` dB (left out when unknown); `age` seconds since heard |

Rules the writer keeps (tested at every buffer size): the output is always
whole, valid JSON; stations that do not fit are left out from the oldest
end and the list stops at the first that does not fit, so it never holds
half a record; strings hold only letters, digits, `/` and `-` (checked when
the station is added), so nothing needs escaping.

## The page

- Map: `WORLD.MAP` (360 x 180, a degree a pixel) scaled smoothly to the
  window, 2:1, with a 30 degree graticule. "Centre on me" puts your
  longitude in the middle (kept in the browser's local storage).
- Day and night: for each point of a 720 x 360 overlay, the sun's elevation
  from the sub-solar point (Astronomical Almanac low-precision formulas,
  about 0.01 degree); clear in daylight, darkening through civil and
  nautical twilight, full night below -12 degrees; the grey line (sun
  within 6 degrees of the horizon) tinted. Redrawn every minute. The
  sub-solar point is drawn as a sun.
- Stations: colour by source (FT8 blue, FT4 cyan, WSPR magenta, APRS green,
  DV orange); a dot for a sent position, a square for a grid, a hollow ring
  for a prefix guess; full strength for 15 minutes, fading to a quarter at
  an hour, then gone. Calls labelled on wide screens. Tap one: call, mode,
  band, SNR, grid, age, distance and bearing from you. The legend buttons
  hide or show each source.
- Header: UTC (big), local time and date (the device's time zone), grid,
  frequency/band/mode, solar line (values over two days old marked "old").
- Station list: under the map on a tall screen, beside it on a very wide
  one; none when the map needs all the room.
- Polls the feed every 5 s (`?poll=` seconds); `?feed=` and `?map=` point
  elsewhere (tests, a copy on a PC).
- The page talks to the radio only (since 2026-12-20). The earlier
  "NOAA from here" button (the browser fetching SWPC itself) was removed:
  the radio now serves space weather from the WEATHER cache record
  (`/hamclock/space.json`). The JS SWPC readers stay in `hamclock.js` and
  its tests.

## Solar and propagation data: research (2026-12-18)

### Sources

All from NOAA's Space Weather Prediction Center data service,
`https://services.swpc.noaa.gov/` (formats read on 2026-12-18):

| What | File | Format | Update |
|---|---|---|---|
| Planetary K (Kp), 3-hourly | `products/noaa-planetary-k-index.json` | Array of objects `{"time_tag":"2026-12-17T21:00:00","Kp":1.67,"a_running":6,"station_count":8}`, oldest first, a week. Older copies were an array of arrays with a header row and quoted numbers; the reader takes both | 3 h (provisional values sooner) |
| 10.7 cm solar flux (SFI) | `json/f107_cm_flux.json` | Array of objects `time_tag`, `frequency` (2800), `flux`, `reporting_schedule` (Morning/Noon/Afternoon), `ninety_day_mean` (Noon only); newest first | 3 a day |
| GOES X-ray flux | `json/goes/primary/xrays-6-hour.json` (also `-1-day`, `-3-day`) | Array of objects per minute and band: `time_tag` (with `Z`), `satellite`, `flux` (W/m^2, exponent form), `energy` `"0.05-0.4nm"` or `"0.1-0.8nm"`; the class comes from the long band | 1 min |
| Daily flux and sunspot number | `text/daily-solar-indices.txt` | Text, `:` and `#` header lines, then `YYYY MM DD flux SSN area new-regions mean-field xray-bkgd C M X S 1 2 3`, 30 days | daily |
| Daily A and K | `text/daily-geomagnetic-indices.txt` | Text, then `YYYY MM DD` and three groups (Fredericksburg, College, Planetary) of A and eight K; planetary K with two decimals; `-1` not yet known; columns run together when negative (`1-1-1-1`) | daily, filled through the day |

`crates/hamclock/src/solar.rs` reads all five (the newest usable values,
each with its time) and `Solar::merge` keeps the newer of two sources.
Tested on made-up samples in those layouts, every cut and flipped byte,
and once (ignored test, files not committed) on the real files of
2026-12-18: all five read (Kp 0.33, SFI 86.0, X-ray B1.2, SSN 30, A 4), and
the page's JS readers gave the same Kp, flux and X-ray.

Also seen, not used: N0NBH's HamQSL `solarxml.php` (one XML with band
condition estimates). Its page asks for credit, at most hourly updates,
and says the feed lasts "as long as I do not hear grief from my ISP";
the site is "All Rights Reserved". Ask before using it.

### Terms

- SWPC data are US Government work; NOAA/NWS pages say their information is
  in the public domain unless noted, may be used free of charge, must not
  be presented as your own or as altered official material, and must not
  imply NOAA endorsement (weather.gov/disclaimer, read 2026-12-18; SWPC's
  own disclaimer page returned 404 that day). The page shows
  "Solar: NOAA SWPC." as the credit.
- Automated access: NWS asks clients to match requests to the data's
  update rate, request only what they need, and retry no faster than once
  a minute; it may block clients that load its servers. Suggested here:
  K-index and flux every 3 hours at most, X-ray every 10-15 minutes when
  shown, daily files twice a day; the page's own NOAA option fetches three
  files every 15 minutes. No published hard rate limit was found.

### HTTPS

`http://services.swpc.noaa.gov/...` answers `301` to the `https://` URL
(CloudFront), and HTTPS answers send `Strict-Transport-Security`
(checked 2026-12-18). So any client must do TLS. The radio's Wi-Fi module
(Open705 drives it through the `sl_` SimpleLink-style API) is not known to
be set up for TLS client connections in ShackBox, and certificate handling
on the radio would be new work: until that is checked on the radio, the
options are, in order:

1. The browser fetches SWPC itself (built 2026-12-18 as "NOAA from here", removed 2026-12-20 so the page talks to the radio only; needs
   internet on the viewing device).
2. An ESP32 companion (or a PC) fetches the files over HTTPS and hands each
   whole file to the radio, which calls `sbx_hamclock_solar_file_in(work, kind, buf,
   len)`; the radio's CLOCK page then shows the same values
   (`sbx_hamclock_solar_get_in`) and the feed carries them to every browser.
3. The radio itself, only if its Wi-Fi module can do TLS: fetch the five
   files at the rates above and call the same function. No network code is
   in the library either way.

Propagation beyond these numbers (band condition estimates, MUF maps) is
not built: HamClock's own propagation maps come from VOACAP runs on a
server, which is out of reach here; a simple day/night band hint from
SFI, Kp and the grey line could be added later and labelled as a rough
guide.
