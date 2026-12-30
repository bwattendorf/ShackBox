# HamClock page: the endpoints the firmware serves

The HamClock web page (`web/hamclock.html` + `web/hamclock.js`) is drawn
entirely in the browser. The radio's web server only serves the two page
files, the world map file and three small JSON documents, each filled by
one `sbx_hamclock_*` call (`include/shackbox_hamclock.h`). The page makes
no request to anything but the radio (no CDN, no outside feed, no
tracking; the screenshot test checks this).

Status: library, C interface and page built and tested on a PC
(docs/cloud/hamclock-web.md), and all of it in the firmware since
2026-12-29 (rc.4; firmware/docs/HAMCLOCK_WEB.md). The panels and the
hotspot's callers have **not run on a radio yet**.

| Path | Method | Type | Filled by | Page polls |
|---|---|---|---|---|
| `/hamclock` (also `/hamclock.html`) | GET | `text/html; charset=utf-8` | the file `web/hamclock.html` | once |
| `/hamclock.js` | GET | `application/javascript` | the file `web/hamclock.js` | once |
| `/hamclock/world.map` | GET | `application/octet-stream` | the bytes of `\IC-705\WORLD.MAP` (5.6 KB) | once |
| `/hamclock/feed.json` | GET | `application/json` | `sbx_hamclock_json_in` | every 5 s |
| `/hamclock/space.json` | GET | `application/json` | `sbx_hamclock_space_json_in` | every 60 s |
| `/hamclock/hotspot.json` | GET | `application/json` | `sbx_hamclock_hotspot_json_in` | every 5 s |
| `/hamclock/heard.json` | GET | `application/json` | the firmware's `heard_json` (app/heard.c) | every 30 s |

All three JSON answers: `Cache-Control: no-store` (they change every
poll), `Content-Length` set, no cookies, `Connection: close` is fine. The
page and map files may be sent with `Cache-Control: max-age=3600`. Any
other method: `405`. A missing map: `404` (the page then draws a plain sea
and graticule).

What the page does when an answer is missing or does not read (an error
status, no answer, cut or broken JSON, `"v"` other than 1, a missing list):
it keeps showing the last good copy, says "radio not answering" for that
part, and polls that endpoint again after 2, 4, 8 ... times its period, at
most every 5 minutes, back to normal after the first good answer. With no
good copy at all it shows "no data" with the reason (below), never a blank.

The page's query parameters `?feed=`, `?space=`, `?hotspot=`, `?map=` and
`?poll=` (seconds) point it elsewhere for tests or a copy on a PC.

## Shared rules

- Numbers are written from integers (no floating point on the radio):
  positions with six decimals, the flux with one, Kp with two.
- Strings hold only what was checked when the item was added (calls:
  `A-Z 0-9 / -`; modes: `A-Z 0-9 -`; room names: letters, digits, space
  and `-_./#`); reason texts are fixed ASCII. Escaping is still applied to
  any text that is not a call, grid or mode.
- Every writer gives whole JSON at any buffer size or nothing (0): lists
  stop at the first record that does not fit, newest first, so a smaller
  buffer gives fewer records, never half a record (tested at every size).
- Ages (`age`) are seconds on the radio's own `now` clock; times with
  `_t` (and `t`, `fetched`, `utc`) are UTC seconds since 1970.
- **Age fade** (`fade`, percent, `crates/hamclock/src/fade.rs`): 100 for
  15 min, then straight down to just above 25 at 1 hour; at 1 hour and
  older a station or caller is not sent at all. The page draws with
  `fade / 100` as its opacity and uses the same rule when `fade` is
  missing.

## `/hamclock/feed.json`: decoded stations

```c
int sbx_hamclock_json_in(void *work, uint32_t now, uint32_t utc, int has_own, int32_t own_lat_e6,
                      int32_t own_lon_e6, const char *grid, uint32_t hz,
                      const char *mode, char *out, uint32_t cap);
```

Filled from the stations the decoders add with `sbx_hamclock_spot_in` (FT8,
FT4, WSPR, APRS, DV; 96 kept). Format version 1 as in
docs/HAMCLOCK_WEB.md, now with `"fade"` after each station's `"age"` and
stations an hour old left out. Example (`web/test/hamclock_feed.json`,
byte for byte what the library writes; one station shown):

```json
{"v":1,"now":1000,"utc":1797600000,
 "own":{"lat":41.500000,"lon":-73.000000,"grid":"FN31mm"},
 "radio":{"hz":14074000,"band":"20m","mode":"USB"},
 "solar":{"sfi":86.0,"sfi_t":1797544800,"ssn":30,"ssn_t":1797465600,"a":5,"a_t":1797465600,
          "kp":1.33,"kp_t":1797589600,"xray":"B1.6","xray_t":1797593340},
 "stations":[{"call":"K1ABC","lat":42.500000,"lon":-71.000000,"grid":"FN42","fix":"grid",
   "src":"FT8","mode":"FT8","band":"20m","khz":14075,"snr":-12,"age":30,"fade":100}]}
```

Size: about 135 bytes a station plus a head of at most 512: a 4 KB
buffer holds about 25 stations, 14 KB all 96. Refresh: every 5 s.
No data: `"stations":[]` and the parts the radio does not know left out.

## `/hamclock/space.json`: solar and propagation panel

```c
#define SBX_HC_SPACE_MAX 1536
int sbx_hamclock_space_json_in(void *work, const uint8_t *rec, uint32_t rec_len, uint32_t utc,
                            uint32_t now, int wx_why, char *out, uint32_t cap);
```

- `rec`, `rec_len`: the WEATHER page's cache record (crates/weather
  `cache` format, version 1, 3164 bytes): the bytes `sbx_wx_cache_save`
  writes into a buffer, or `\SHACKBOX\CONFIG\WEATHER.BIN` as read from the
  card. NULL/0 for none. A record that does not check out (magic, version,
  size, CRC, fields) is ignored as a whole. Only the space-weather part is
  used (flux, sunspot number, A, Kp, X-ray, NOAA scales, the time it was
  fetched). SWPC files handed to `sbx_hamclock_solar_file_in` are merged in
  (the newer value wins), so a companion that fetches them also fills it.
- In two steps, as the firmware does: `sbx_hamclock_space_rec_in` keeps the
  record's space weather (the task that reads the card), and
  `sbx_hamclock_space_kept_json_in` answers from it.
- `utc`: seconds since 1970, 0 when the radio does not know (then ages are
  not judged and everything known is used).
- `now`: the clock the stations were added on (for "heard").
- `wx_why`: the WEATHER page's reason (`sbx_wx_status(...).reason`,
  `SBX_WX_WHY_*`), 0 if none. Position and NWS-coverage reasons (3, 7) do
  not apply to NOAA SWPC and are ignored.
- The record's CRC is checked and only its space weather read, so it takes
  little stack. The output always fits in 1536 bytes (`SBX_HC_SPACE_MAX`, tested with
  every field at its widest); the usual answer is about 1 KB.

Example (`web/test/hamclock_space.json`, written by
`crates/hamclock/tests/space.rs`):

```json
{"v":1,"utc":1797600000,"src":"NOAA SWPC","ok":true,"fetched":1797598800,"age":1200,
 "sfi":142.0,"sfi_t":1797580000,"kp":2.33,"kp_t":1797594600,"a":8,"a_t":1797556800,
 "ssn":96,"ssn_t":1797556800,"xray":"C1.2","xray_t":1797599400,
 "scales":{"t":1797598200,"r":0,"s":0,"g":0,"days":[
   {"t":1797556800,"r_minor":35,"r_major":5,"s":5,"g":0},
   {"t":1797643200,"r_minor":30,"r_major":5,"s":5,"g":1},
   {"t":1797729600,"r_minor":25,"r_major":1,"s":1,"g":0}]},
 "bands":{"kind":"estimate","basis":"sfi kp a r g","window":1800,"groups":[
   {"band":"160-80m","day":"poor","night":"good","heard":0},
   {"band":"60-40m","day":"fair","night":"good","heard":0},
   {"band":"30-20m","day":"good","night":"fair","heard":3,"heard_age":100},
   {"band":"17-15m","day":"good","night":"poor","heard":0},
   {"band":"12-10m","day":"fair","night":"poor","heard":1,"heard_age":50}]}}
```

| Field | Meaning |
|---|---|
| `v` | 1 |
| `utc` | the radio's UTC (left out when unknown) |
| `src` | always `NOAA SWPC` (the page credits it) |
| `ok` | true when any value is known |
| `fetched`, `age` | when the space weather was last fetched (UTC) and how long ago, seconds (left out if never / UTC unknown) |
| `why`, `why_text` | only when nothing is known, or all of it (the fetch, Kp and the X-ray class) is more than 12 h old: the reason code and its line (below) |
| `sfi`, `sfi_t` | 10.7 cm solar flux, sfu, one decimal, and its time |
| `kp`, `kp_t` | planetary K, two decimals |
| `a`, `a_t` | planetary A (daily) |
| `ssn`, `ssn_t` | sunspot number (daily estimate) |
| `xray`, `xray_t` | GOES 0.1-0.8 nm class, e.g. `C1.2` |
| `scales` | NOAA scales: `t` issued, `r` radio blackout, `s` solar radiation storm, `g` geomagnetic storm, 0..5 each (left out when null); `days`: up to three days of forecast, `r_minor` chance of R1-R2 %, `r_major` of R3+ %, `s` of S1+ %, `g` the expected G |
| `bands.kind` | always `estimate`: ShackBox's own rule, never measured data |
| `bands.basis` | which inputs the estimate used (space-separated; empty: no estimate) |
| `bands.window` | how recent a decode must be to count as heard, seconds (1800) |
| `bands.groups[]` | `band` the row, `day` / `night` `good`, `fair`, `poor` or `unknown`, `heard` how many decoded stations on those bands in the window, `heard_age` the newest one's age |

`why` codes: 1 no space weather fetched yet, 2 Wi-Fi off, 3 Wi-Fi not
joined, 4 no internet, 5 NOAA busy (rate limit), 6 NOAA refused,
7 answer could not be read, 8 old (open the WEATHER page on Wi-Fi),
9 getting it now. Values that are old are still sent with their times
(the page marks them "(old)": Kp, A, X-ray and the scales after a day,
the flux and sunspot number after three).

No data (`web/test/hamclock_space_nodata.json`): `"ok":false`, `why` and
`why_text`, no values, every band row `unknown`, `basis` empty. Refresh:
the page asks every 60 s; the data itself changes at most every few
minutes (the WEATHER planner fetches the scales hourly, Kp and the flux
every 3 h).

### Band conditions: the rule (an estimate)

There is no official per-band forecast in the sources ShackBox reads, and
third-party band-condition feeds (for example N0NBH's) have no terms that
allow automated use, so none is used. ShackBox applies its own simple rule
(`crates/hamclock/src/bands.rs`), labelled "estimate" in the JSON and on
the page:

1. Start level by flux (SFI, sfu), ShackBox's own round thresholds:

   | Row | Day | Night |
   |---|---|---|
   | 160-80m | poor (daytime D-layer absorption) | good |
   | 60-40m | fair | good |
   | 30-20m | good from 80, else fair | fair from 100, else poor |
   | 17-15m | good from 120, fair from 90, else poor | fair from 150, else poor |
   | 12-10m | good from 150, fair from 110, else poor | fair from 200, else poor |

2. Geomagnetic storm, both columns: G1-G2 one level down, G3 and up two
   (G from NOAA's scale, else from Kp: G1 = Kp 5 ... G5 = Kp 9); A index
   30-49 one level, 50 and up two; the larger of the two counts. From
   NOAA SWPC's published scale explanations (public domain): storms make
   HF fade at G2, intermittent at G3, sporadic at G4, impossible at G5;
   SWPC's usual words for A: 30-49 minor storm, 50+ major.
3. Radio blackout, day column only: R1-R2 one level down, R3 and up two.
   From NOAA's R scale: R1-R2 degrade or briefly cut HF on the sunlit
   side, R3 blacks it out over wide areas for about an hour.

   The NOAA wording in 2 and 3 is from memory of SWPC's scales table
   (swpc.noaa.gov/noaa-scales-explanation): this session found the page
   by search but could not open it to re-read it. Only the direction of
   each effect (worse, day side only for R) is used, not any number from
   it, apart from G1 = Kp 5 ... G5 = Kp 9. Check before relying on it.
4. Never below poor. No flux (or flux older than 3 days): no estimate
   (`unknown`). Kp, A and the scales older than a day are left out of the
   estimate (they still show in the panel).
5. "Heard": the decoders' stations (any source with a frequency) on the
   row's bands in the last 30 min. The page shows "Heard" over the
   estimate in the column for the time of day now at the operator's
   position (sun above the horizon: day), and the count in its own column.

Tested by relation (`crates/hamclock/src/bands.rs`): more flux never makes
a row worse; a higher K, A, R or G never makes it better; R never touches
the night; G3 or R3 takes a good day to poor.

## `/hamclock/hotspot.json`: hotspot callers

```c
int sbx_hamclock_hotspot_caller_in(void *work, const char *call, const char *mode, int dir,
                                uint32_t tg, const char *room, int fix,
                                const char *grid, int32_t lat_e6, int32_t lon_e6, uint32_t now);
int sbx_hamclock_hotspot_json_in(void *work, uint32_t now, int on, const char *mode,
                              uint32_t tg, const char *room, char *out, uint32_t cap);
```

The hotspot calls `sbx_hamclock_hotspot_caller_in` at the start of each over
(and may again as a position arrives): the call, the mode text, `dir`
`SBX_HC_DIR_RF` (a radio heard by the 705) or `SBX_HC_DIR_NET`, the talk
group (`tg`) or room name, and the place if known: `SBX_HC_AT_POS` a
position the station sent (YSF GPS, D-STAR DPRS, DMR GPS, M17), 
`SBX_HC_AT_GRID` a grid it sent, `SBX_HC_AT_PREFIX` its call prefix's
point (approximate), or `SBX_HC_NO_PLACE`. 16 callers kept; the same call
replaces its entry (a place already known is kept when the new over has
none); `sbx_hamclock_hotspot_expire_in(work, now, 3600)` now and then. No
account-based online lookups are made for this.

Example (`web/test/hamclock_hotspot.json`, made-up stations; two shown):

```json
{"v":1,"now":5000,"on":true,"mode":"DMR","tg":3100,"callers":[
 {"call":"W1BAW","mode":"DMR","dir":"rf","tg":3100,"lat":42.500000,"lon":-71.000000,
  "grid":"FN42","fix":"grid","approx":true,"age":5,"fade":100},
 {"call":"N0CALL-7","mode":"YSF","dir":"net","room":"America-Link","lat":39.250000,
  "lon":-104.500000,"grid":"DM79sg","fix":"pos","approx":false,"age":2000,"fade":70}]}
```

| Field | Meaning |
|---|---|
| `on` | the hotspot is running |
| `mode`, `tg` / `room` | its network mode and where it is linked (left out when none) |
| `callers[]` | newest first: `call`, `mode`, `dir` `rf`/`net`, `tg` or `room`, and when a place is known `lat`, `lon`, `grid` (not for prefix places), `fix` `pos`/`grid`/`prefix`, `approx` (true unless a sent position); `age` and `fade` |

Size: head at most 160 bytes, a caller at most 256 (about 180 usual): 4 KB
holds all 16. Refresh: every 5 s. No data: `"callers":[]` (the page says
"Nobody on the hotspot in the last hour"); hotspot off: `"on":false`.

## `/hamclock/heard.json`: who heard our own call

Written by the firmware (`heard_run_json`, app/heard_run.c) from the reports
SET > Function > Heard Map fetched (PSKReporter and wspr.live; OFF by
default). Asking for it never starts a fetch. Example:
`web/test/hamclock_heard.json` (made-up stations).

| Field | Meaning |
|---|---|
| `state` | `off`, `waiting` (for Wi-Fi, the call sign or the time) or `on` |
| `asof` | Unix seconds: when the reports were fetched (left out when never) |
| `own` | our place, the lines' other end (left out when not known) |
| `spots[]` | newest first, the last two hours: `call`, `grid`, `lat`, `lon`, `src`, `km`, `deg`; `band`, `snr` (dB) and `t` (Unix seconds) when given |

At most 8704 bytes; with less room the oldest are left out, the JSON whole.

## RAM

The stations, solar values and callers live in a work area the caller
lends (`sbx_hamclock_work_size()` bytes, made with `sbx_hamclock_work_init`,
given back after `sbx_hamclock_work_done`), not in a static: the firmware
takes it from its heap while Wi-Fi is on. 6140 bytes on the PC (x86-64);
the ARM figure is in docs/cloud/hamclock-web.md. The JSON writers use fixed
scratch on the stack (at most 512 + 256 bytes) and no heap; the space
answer reads only the cache record's last 81 bytes.
