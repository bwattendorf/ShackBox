# MENU > DIGITAL > WEATHER: the forecast and space weather from the card

The local forecast, alerts, the conditions now and the space weather (solar
flux, Kp, A, the NOAA R/S/G scales), drawn from shackbox-modes' weather data
(`sbx_wx_*`, docs/cloud/weather.md there). **This firmware fetches
nothing**: the page reads the library's cache record from the card and
shows why there is no fresh data and what the library's planner would
fetch.

Status (int17-pages): the page, its file, its units setting and its host
tests; tried in the simulator only (on a stand-in for the library), not yet
on a radio. With no fetcher, a real `WEATHER.BIN` has to be written by a
build or tool that has one: none in this repository does yet.

## The page

MENU 2 > DIGITAL > page 3 (Maps and field) > **WEATHER** (`ui open WEATHER`).

- The place (city, state) and how old the data is; `(grid square)` when
  the position came from the grid square set for FT8, not the GPS.
- The worst alert in force in red (Moderate or worse) or amber, with how
  many more.
- The conditions now (temperature, feels-like, wind and gusts, pressure,
  humidity, the words), then the 12-hour periods still to come (six).
- Space weather: SFI, Kp, A, R/S/G now.
- **Why** there is no fresh data, never a bare "no data": the card (no
  `WEATHER.BIN`, no card, a record the library refused) and the library's
  reason: Wi-Fi off, not joined, no position (no GPS fix and no grid
  square), no internet, rate limit, refused, outside NWS coverage, an
  answer it could not read, old data, waiting.
- What the planner would fetch next (asked once a visit, only with Wi-Fi
  joined and GPS time), or "Would fetch nothing now". It is never fetched.
- **TEMP**, **WIND**, **PRESS**, **DIST** switch that unit (F/C, mph/km/h,
  inHg/hPa, mi/km), kept in the settings at once. The return key and EXIT
  go back to DIGITAL.

## The file and the setting

- `\SHACKBOX\CONFIG\WEATHER.BIN` (`WEATHER_FILE`, `SDF_WEATHER` in
  src/fs/sd_paths.h): the library's own cache record (`sbx_wx_cache_save_in`
  / `sbx_wx_cache_load_in`, "SBWX" version 1, 3164 bytes). Read only here;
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
  saved byte, the lines in each unit, every reason has words, the planner
  names only space weather with no position and the NWS grid point once a
  grid square is set, the record round-trips and a cut or damaged one is
  refused (and changes nothing).
- tests/test_settings.c `test_wx_units_byte`: older files (version 1, 2
  and int17's 860-byte version 3, full of 0xFF) read the units 0 and
  Transmit OFF; a unit saved is read back.
- tools/test_tx_paths.py: app/wx* name nothing that transmits and no
  network call (HTTP, sockets, the Wi-Fi module, `sbx_wx_done`) or card
  write.
- sim/scripts/weather.txt (stand-in data, src/sim/fake_weather.c).

## Not done

- Fetching (HTTPS to api.weather.gov and services.swpc.noaa.gov), saving
  the record, background fetching; an alert's full text; a FUNCTION key.
- Radio check: the page with a real record on the card, the units keys and
  the setting kept over a restart, the reasons with Wi-Fi off and on.
