# HamClock web page (firmware side)

A full-size HamClock-style page on the radio's Wi-Fi web server: world
map, grey line and night, your position, UTC and local time, frequency,
band and mode, the stations the radio decodes, and solar numbers. The
browser draws everything; the radio sends one small JSON feed and the map
file, so its own screen stays free. The library side (station table, JSON
writer, SWPC readers, the page itself and its feed format) is in
shackbox-modes: `crates/hamclock`, `include/shackbox_hamclock.h`,
`web/hamclock.html`, `web/hamclock.js` and its `docs/HAMCLOCK_WEB.md`
(the feed format, the page, the SWPC research and terms). Built from
library commit c16635d2.

Receive and Wi-Fi only: nothing here transmits, and the radio fetches
nothing from the internet.

## Using it

Open the radio's web page (its address on your network, port 80) and
click **HamClock** in the top bar, or go straight to
`http://<radio>/hamclock`. The page asks for the console password once
(as the BBS and hotspot pages do), logs in with POST /login and is then
authorised by the session cookie the browser carries; the password is
never put in a request URL (web-audit M1). With no `CONSOLE_PASSWORD` in
`WIFI.TXT` the page says only "No console password is set, so this page
is closed..." and every request below is `403`.

Stations appear while their decoders run: FT8/FT4 (the FT8 page, or FT8
in the background), WSPR (its page), APRS (its page or the BBS), D-STAR
positions (GPS-A / D-PRS) and the digital voice calls of the RX HISTORY
(placed by their call's prefix: a hollow ring, approximate). They fade
after 15 minutes and are gone after an hour. Your place is the GPS's fix,
else the grid set in SET (FT8's grid); UTC is the GPS's time (without it
the page uses the device's clock).

Beside the map (under it on a phone): the sun and geomagnetic numbers with
NOAA's scales and their next days, a table of the bands by day and night
(an **estimate** by ShackBox's own rule, `docs/HAMCLOCK_ENDPOINTS.md`, with
what the radio really heard over it), the hotspot's callers, and the
stations heard. Tap a station or a row for what the radio knows of it.

The page asks one thing at a time, and again when the radio is busy with
another browser. A wrong password, or Cancel, is asked again only by its
"Log in" button.

Solar numbers, four ways:

1. **The WEATHER page** on the radio, over Wi-Fi: it saves what it fetched
   in `\SHACKBOX\CONFIG\WEATHER.BIN`, read at start and when Wi-Fi is
   switched on. The only one with NOAA's R/S/G scales.
2. **"NOAA from here"** on the page: the phone or PC (it needs internet)
   gets the five SWPC files below, every 30 minutes while the page is open,
   and hands them to the radio. Every browser then sees the values. OFF
   until pressed; remembered by that browser.
3. **"Solar files to radio"** on the page: pick SWPC files saved on the
   phone or PC (the names as SWPC gives them:
   `noaa-planetary-k-index.json`, `f107_cm_flux.json`,
   `xrays-6-hour.json`, `daily-solar-indices.txt`,
   `daily-geomagnetic-indices.txt`); the page cuts a long one to its
   newest 16 kB and sends it. Every browser then sees the values. Kept
   until the radio restarts.
4. **On the card**: copy the files to `\SHACKBOX\CONFIG` (else `\IC-705`)
   under 8.3 names (the radio's FAT has no long names):

   | SWPC file | Name on the card |
   |---|---|
   | `products/noaa-planetary-k-index.json` | `KP.JSN` |
   | `json/f107_cm_flux.json` | `F107.JSN` |
   | `json/goes/primary/xrays-6-hour.json` (or `-1-day`, `-3-day`) | `XRAY.JSN` |
   | `text/daily-solar-indices.txt` | `DSOLAR.TXT` |
   | `text/daily-geomagnetic-indices.txt` | `DGEOMAG.TXT` |

   Read at start, and again when one changes (looked at every 15
   minutes; `POST /hamclock/reload` reads them all at once). A file over
   16 kB is read in part: the newest end (the head of the flux file,
   which lists the newest first; the tail of the others), cut to whole
   records. The older K-index layout (an array of arrays) is only read
   whole.

Values over two days old are marked "old" on the page.

## On the radio's web server (src/wifi/web.c)

| Request | Answer |
|---|---|
| `GET /hamclock` (or `/hamclock.html`) | the page (`src/wifi/hamclock_page.html`, in APP.BIN); open to anyone, as the other pages |
| `GET /hamclock.js` | its script (`src/wifi/hamclock.js`, the library's file as it is) |
| `GET /hamclock/feed.json?p=PW` | the feed (`app/hc_feed.c`: `sbx_hamclock_json_in` into an 8 kB buffer from the heap, the head and about 55 stations; the newest kept when more do not fit, never half a record); `503` while another connection is being sent one, or when the heap had no room for the stations (the page asks again in 5 s) |
| `GET /hamclock/space.json` | the solar and propagation panel (`hc_feed_space`), at most 1536 bytes; asked once a minute |
| `GET /hamclock/hotspot.json` | the hotspot: on, its default network's mode, talk group or room, and at most 16 callers of the last hour (`hc_feed_callers`) |
| `GET /hamclock/heard.json` | who heard our own call in the last two hours (`heard_run_json`); never starts a fetch; Heard Map off: `"state":"off"` |
| `GET /hamclock/station.json?c=CALL&g=GRID` | the station page's rows for a call (docs/LOOKUPS.md), `g` the grid it sent if any: `whole` 0 while the card is still being read (asked again in 0.5 s); `400` if it is not a callsign; `503` when busy. The hotspot page asks it too |
| `GET /hamclock/world.map?p=PW` | `WORLD.MAP`'s bytes (`\SHACKBOX\MAPS`, else `\IC-705`; the CLOCK page's map), read by the remote task (the card's owner) when first asked; the request waits for it (at most 20 s); `404` if there is none (the page then draws a plain sea) |
| `POST /hamclock/solar?k=KIND&p=PW` | an SWPC file (`KIND` `kp`, `f107`, `xray`, `dsolar`, `dgeomag`), at most 16384 bytes, the body taken into the heap as it comes: `204`, `400` if it does not read, `413` if longer, `503` when the heap had no room for the stations |
| `POST /hamclock/reload?p=PW` | the card's SWPC files read again at the remote task's next turn: `204` |

These paths need authorisation; a request without it, or any request
while no console password is set in `WIFI.TXT`, gets `403`, as
`/bbs.json` and `/hotspot.json`. The
browser is authorised by its login cookie (POST /login), so the pages send
no `p=`. A command-line tool may still pass the password as `p=` in the
query (shown here); the page never does. From a PC, e.g.:

```
curl --data-binary @noaa-planetary-k-index.json "http://<radio>/hamclock/solar?k=kp&p=PW"
```

## Inside

- `app/hc_feed.c` (`hc_feed.h`): the library's table and solar values
  behind one mutex (`hc_lock`, `rtos/locks.c`): the GUI task adds stations
  (`world_feed.c`, as the CLOCK page places them: FT8/FT4 and WSPR by
  their locator with kHz and SNR, APRS and D-STAR positions, DV calls by
  prefix with the mode's name) and once a second takes our place, UTC (the
  GPS's date and time as seconds since 1970, moved on by the time since
  its last RMC), the frequency and the mode; the Wi-Fi task writes the
  JSON; the remote task and the Wi-Fi task hand over solar files. No
  floats cross the C interface. Stations past an hour are expired once a
  minute. The library keeps them in memory lent from the heap
  (`sbx_hamclock_work_*`) while Wi-Fi is switched on, as only a browser on
  it reads them: taken at the first turn with Wi-Fi on (and the room in
  the heap: else said once in the log and asked again each second), the
  card's SWPC files then read into it; given back when Wi-Fi is switched
  off, the stations and solar values gone with it.
- `app/hc_card.c` (`hc_card.h`): WORLD.MAP for the page (kept in the heap
  while browsers ask, given back 2 minutes after the last), and the SWPC
  files on the card.
- The WEATHER page's record is read by the remote task with the solar files
  (`hc_card.c`), and only its space weather kept, in the library's memory
  (`sbx_hamclock_space_rec_in`). Reading the whole record took 11 kB of
  stack on the radio, more than the task has (the build's stack check
  refused it), so only its last 81 bytes are read (`cache::load_space`).
- `world_feed.c` hands over the hotspot's line once a second and its callers
  as it puts them on the CLOCK page's map.
- `src/wifi/hamclock_page.html` and `src/wifi/hamclock.js` are the library's
  `web/hamclock.html` and `web/hamclock.js`, byte for byte
  (`web/test/hamclock.test.js` checks): change those, then copy.

RAM: about 150 bytes of ours; from the heap, while Wi-Fi is on, the
library's state (96 stations, the solar values and 16 hotspot callers,
`sbx_hamclock_work_size()`, 6140 bytes on the PC; until 2026-12-21 a
static in `.data`); the mutex and, only while a request is answered, the
8 kB feed buffer, a solar file (at most 16 kB) and WORLD.MAP (about 6 kB,
while browsers ask) from the heap. The page and script add about 27 kB
to APP.BIN. Built on int16 (04823fd) with library c16635d2: 40944 bytes
free below the MMU table (32768 needed).

## Can the radio fetch SWPC itself? (checked 2026-12-18)

No, not as built. SWPC answers only over HTTPS (`http://` gets a `301` to
`https://`, with Strict-Transport-Security). The radio's Wi-Fi module is a
TI SimpleLink CC3120-class network processor (`src/wifi/nwp.c`); TI's
driver in `src/third_party/simplelink` has the secure-socket calls
(`SL_SEC_SOCKET`, `SL_SO_SECMETHOD`, certificate options), but ShackBox
uses none of them: `app/http_req.h` and `wifi/tcp_client.h` are plain
HTTP/TCP. A TLS client would need a trusted root certificate on the
module's own serial flash (written with `sl_FsOpen`; a flash write this
project does not make) or connections without checking the server, and
it is not known whether the module's service pack on the IC-705 supports
it. So the radio fetches nothing; the browser (option 1), a PC or a
future ESP32 companion fetches the files and hands them over (options 2
and 3). SWPC data are US Government public domain; the page credits
"Solar: NOAA SWPC." (terms and rates in the library's doc).

## Tests

- `test_hc_feed` (on the library's PC build when it has `sbx_hamclock_*_in`,
  else its own parts alone): UTC from dates (leap years, bad dates), the
  head (GPS fix, grid set, stale time, the mode names), solar kinds by
  name, the lock given back on every path and a lock not had skipping the
  turn; the library's memory lent only while Wi-Fi is on (none: stations
  dropped, the JSON and solar files refused; no room: lent at a later
  turn; the card's files read again once lent; the heap back whole when
  Wi-Fi goes off); stations in and the JSON out (head, stations, whole at
  every buffer size), an SWPC file read in, a bad one refused, expiry
  after an hour.
- `test_hc_card` (a FAT16 card image, under the address checker): the
  part of a long file read and cut to whole records at every cut point;
  WORLD.MAP read when asked, byte for byte, kept while held or recently
  asked, then given back to the heap; missing map and missing card asked
  again later; the solar files read at the first look, again only when
  changed or asked, long ones in part; the heap back after every job.
- Not host-tested: web.c's new requests (SimpleLink sockets); only built
  for the ARM. Check them on the radio (below).

- `node web/test/hamclock_shots.js` opens the page in a real browser: on
  the example data, with nothing known, with broken answers, and against a
  server that behaves as the radio's (closed until the login, one buffer,
  busy at times): one request at a time, one question for the password,
  nothing outside the radio unless "NOAA from here" is pressed.

## Radio checks for Bruce

Receive only; nothing here keys the radio.

1. Load the card, join the radio to Wi-Fi, open the web page: the top bar
   has **HamClock**; it opens the page in a new tab.
2. The HamClock page asks for the console password once; a wrong one
   asks again; the right one shows data. With no `CONSOLE_PASSWORD` in
   `WIFI.TXT` the page says it is closed and shows no data.
3. The map: with `WORLD.MAP` on the card the land shows within a few
   seconds; rename it away and reload: a plain blue sea, no error.
4. GPS on with a fix: Grid shows your 6-character square, UTC matches the
   radio's CLOCK page. GPS off: the grid set in SET (4 characters).
5. Tune 14.074 USB and open FT8: Radio shows `14.074 MHz 20m USB`; within
   a few minutes decoded stations appear as blue squares, the list shows
   call, band, SNR and grid; tap one for distance and bearing.
6. APRS on 144.390 (or the local APRS frequency): green dots at the
   stations' positions. A D-STAR caller with GPS-A: an orange dot; other
   DV calls an orange ring near their country.
7. Solar: copy `KP.JSN` etc. to `\SHACKBOX\CONFIG` (8.3 names, table
   above), restart: the Solar line shows Kp, SFI, X-ray. Then on a phone,
   "Solar files to radio" with fresh SWPC files: the values change on a
   second browser too.
8. WEATHER opened once on Wi-Fi, then the page: the scales (R, S, G) and
   their next days show. "NOAA from here" on a phone with internet: "solar
   files given to the radio", the bands no longer "?". The hotspot linked:
   its line and its callers, a diamond each on the map.
9. Leave the page open 30 minutes on a phone and a PC at once: no `radio
   not answering`, the radio's own screen keeps up, and the log (`log`)
   has no `hamclock` W lines and no "no room" lines; opening a heavy page
   (SSTV, WSPR) afterwards still works.
10. Note anything slow on the radio's own screen while the page is open
   (the feed is built once per poll, every 5 s per browser).
