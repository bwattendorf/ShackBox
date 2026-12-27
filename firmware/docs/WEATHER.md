# MENU > DIGITAL > WEATHER: the forecast and space weather

The local forecast, alerts, the conditions now and the space weather (solar
flux, Kp, A, the NOAA R/S/G scales), drawn from shackbox-modes' weather data
(`sbx_wx_*`, docs/cloud/weather.md there). WEATHER.BIN, a card app
(docs/APP_PLATFORM.md; `src/apps/weather`). It fetches from the NWS
(api.weather.gov) and NOAA SWPC over the kit's Wi-Fi while it is open
(`wx_fetch.c`, which says what goes over the link), and shows the last data
from the card until then.

Outside NWS coverage (the NWS `/points` answers 404) the forecast comes
from Open-Meteo (api.open-meteo.com) instead: current conditions, a daily
outlook and an hour-by-hour forecast in one answer. The planner
(shackbox-modes `crates/weather/plan.rs`) switches to it on its own and
back to the NWS after a far move that lands back in the US; the fetch loop
here is the same (the URL and host come from the library). Space weather
is global and comes from SWPC either way. The page's status says which
source is in use (`source`); the credit line switches to "Weather data by
Open-Meteo.com" (CC BY 4.0). Open-Meteo has no alerts.

Status: PC-tested; the fetch and Wi-Fi in an app have not been checked on a
radio.

## The page

MENU 2 > DIGITAL > page 3 (Maps and field) > **WEATHER** (`ui open WEATHER`),
and a **WX** shortcut tile on the FUNCTION popup (`app/radio_ui.c`, the F_WX
tile) that opens the page from the main screen.

- The place (city, state) and how old the data is; `(grid square)` when
  the position came from the grid square set for FT8, not the GPS.
- The worst alert in force in red (Moderate or worse) or amber, with how
  many more.
- The conditions now (temperature, feels-like, wind and gusts, pressure,
  humidity, the words), then the 12-hour periods still to come (six). On
  the world source the rows show the next few hours (`wx_hour_text`, the
  hour in UTC) and then the daily high/low outlook (`wx_day_text`).
- Space weather: SFI, Kp, A, R/S/G now.
- **Why** there is no fresh data, never a bare "no data": the card (no
  `WEATHER.BIN`, no card, a record the library refused) and the library's
  reason: Wi-Fi off, not joined, no position (no GPS fix and no grid
  square), no internet, rate limit, refused, outside NWS coverage, an
  answer it could not read, old data, waiting.
- What is being fetched, or how the last fetch ended (only with Wi-Fi joined
  and GPS time).
- **TEMP**, **WIND**, **PRESS**, **DIST** switch that unit (F/C, mph/km/h,
  inHg/hPa, mi/km), kept in the settings at once. The return key and EXIT
  go back to DIGITAL.

## The file and the setting

- `\SHACKBOX\CONFIG\WEATHER.BIN` (`WEATHER_FILE`, `SDF_WEATHER` in
  src/fs/sd_paths.h): the library's own cache record (`sbx_wx_cache_save_in`
  / `sbx_wx_cache_load_in`, "SBWX" version 1, 3164 bytes). Read when the page opens,
  written after a good answer, once a minute at most;
  anything else is refused and changes nothing.
- SETTINGS.BIN byte 860 `wx_units` (docs/SETTINGS_MAP.md): the library's
  `SBX_WX_UNIT_*` bits, each set for metric; 0, and any older file, the US
  units. Unknown bits are dropped.

## Memory

The record's buffer (3.2 KB) comes from the heap when the page opens and
goes back once the library has read it (app/cfg_file.c, the remote task
reads the card). The library's state (`sbx_wx_work_size()`, 3.7 KB) is
no longer its own `.data`: the page lends it from the heap when it opens
(`sbx_wx_work_init`) and gives it back when it closes (`sbx_wx_work_done`),
so it costs nothing while the page is shut. No room: the page opens with
empty lines and says why. Each visit reads WEATHER.BIN again.

## Checks

- tests/test_wx.c on the library's PC build: units one at a time and the
  saved byte, the lines in each unit (the world-source day and hour lines
  too), every reason has words, the planner
  names only space weather with no position and the NWS grid point once a
  grid square is set, the record round-trips and a cut or damaged one is
  refused (and changes nothing).
- shackbox-modes: `crates/weather` (the Open-Meteo reader, the planner's
  world fallback, the request/path/buffer sizes) and `crates/shackbox-ffi`
  (`weather_if`: an outside-coverage end-to-end test that fills the page
  from an Open-Meteo answer).
- tests/test_settings.c `test_wx_units_byte`: older files (version 1, 2
  and int17's 860-byte version 3, full of 0xFF) read the units 0 and
  Transmit OFF; a unit saved is read back.
- tests/test_wx_fetch.c: the fetch against a made-up connection.
- tools/test_tx_paths.py: apps/weather/wx* name nothing that transmits and no
  network call (HTTP, sockets, the Wi-Fi module, `sbx_wx_done`) or card
  write.
- sim/scripts/app_weather.txt (stand-in data, src/sim/fake_weather.c).

## Not done

- Fetching while the page is closed; an alert's full text.
- The world forecast is not kept in the cache record (WEATHER.BIN): after a
  restart outside the US the page re-fetches it (one extra `/points` 404
  first). Persisting it is a later change (a cache version bump).
- Outside the US the place line shows no city name (Open-Meteo gives only a
  position); the grid note still shows when the position is from the grid.
- A radar picture: a free global source (RainViewer) allows it for personal
  use with attribution, but it is PNG map tiles that the radio cannot
  render; not built. See docs/cloud/rc1-06-weather.md for the terms and the
  recommendation.
- Radio check: the page with a real record on the card, the units keys and
  the setting kept over a restart, the reasons with Wi-Fi off and on, a real
  Open-Meteo answer outside the US (field names and the hourly block), and
  the FUNCTION WX tile opening the page.
