# The station page, /station

The whole station on one page in a browser: `http://<radio>/station`, or
**Station** in the top bar of the radio's web page. It asks for the console
password once, as the other pages do. The browser draws everything
(`src/wifi/station_page.html`); the radio sends small binary frames and one
JSON feed.

**Nothing on it keys the radio.** Tuning is refused while transmitting.

## What the radio serves

All of these need the password's session, and refuse other web sites
(`src/wifi/web.c`):

| Address | What |
|---|---|
| `GET /station` | the page |
| `GET /station/live` | frames without end, at most 10 a second, 2 pages at a time (a third gets 503): `src/app/station_live.h` has the bytes |
| `GET /station/feed.json` | the lists, at most 8 KB, made once a second and only while a page asks (`src/app/station_feed.c`) |
| `POST /station/tune?hz=&m=&khz=` | tune, mode, scope span; 409 while transmitting, 400 for what the radio cannot do |

The feed has: the version, digital voice calls, calls made to you, decodes,
CW or RTTY text, the last contacts, park spots (only while the radio's own
POTA page is open), the contest (only while MENU > DIGITAL > CONTEST is
open), each station with its NEEDED marks. Strings come from the air: the
page writes them as text, never as HTML.

## What the page asks of anyone else

Nothing, unless the user turns on **park spots** in Panels: then the browser
(not the radio) asks `api.pota.app` for the current activators once a
minute. It is off by default and says so there.

## Figures

- **Power out, SWR, PA current**: while transmitting, as the METER page
  reads them; the highest power of the last moment.
- **RF power**: the setting, or the limit in force if that is lower
  ("limited").
- **PA temperature** is words, not degrees: how the sensor's counts relate
  to degrees is not known. Hot: power reduced. Too hot: no transmitting.
- **The contest's** count, score and rates are the CONTEST page's own.
  "Ends at" is typed in the browser and kept there.

Tests: `tests/test_station_live.c` (the frame, the spans, the modes),
`tools/test_station_page.js` (the page's own reading of them).
