# The station look-up and the station page

Touch a callsign anywhere and one page says who it is: the station page. Every
page of ShackBox, the HamClock and hotspot web pages and the card apps ask the
same look-up, so they all give the same answer (issue #130).

## Opening it

| Where | How |
|---|---|
| Call screen (a DV call heard) | hold the caller's line or the last-call card (a tap opens RX HISTORY) |
| RX HISTORY | hold a row, or the STATION key; in a call's details, tap the callsign |
| FT8, FT4, JT65 | hold a row (a tap answers it); the release answers nothing |
| WSPR | hold a spot |
| CW; RTTY, PSK, OLIVIA, JS8 (card apps) | tap a call in the decoded text |
| JT9, CWSKIM (card apps) | tap a message, a spot |
| FREEDV (card app) | tap the call heard |
| APRS | hold a row; tap a dot on the radar |
| CLOCK (the world map) | tap a station's marker |
| HAMCLOCK (card app) | tap a station on the map; LOOKUP then has its saved records |
| Hotspot (DV GW) | tap a call in the heard and recent lists |
| POTA, SOTA | hold a spot (a tap tunes); tap a contact of yours |
| CONTEST | tap a contact in the list |
| SCOUT | hold a band: the farthest station heard on it |
| WINLINK, WL GATEWAYS (card apps) | hold a message or a gateway |
| `http://<radio>/hamclock`, `/hotspot` | touch a station or a call |
| USB console | `stn K1ABC`, `stn 3141592`, `stn page` |

EXIT, the return key or a touch outside goes back to the page it came from, as
it was. It shows only: it never tunes, never keys and changes no setting
(`tools/test_tx_paths.py` checks the page and each page's part of it). A row
with no callsign in it opens nothing.

It is never over a sender. While the radio sends, or anything is armed to
(FT8, WSPR, JS8, the APRS timer, the BBS, the D-STAR reply, a linked hotspot
free to key and so on), it does not open and says so, and an open one closes
when a sender starts, so the sender's state and its STOP key stay in sight.
While it is open no key and no dial reaches the page under it but the AF
knob: MULTI cannot pick or answer there. The same in the card apps
(`app/stn_guard.c`).

In CONTEST, POTA and the EMERGENCY log the name and state of a call are shown
beside it while it is typed. They are never written into the field: ENT gives
the page what was typed and no more.

## What it says

NAME, PLACE, WHERE (grid, distance and bearing from here), IDs, HEARD, LOGS
(past contacts) and ONLINE (a saved answer). Each row has its source and that
source's date or age. Under them each source is named with what it had. A row
with nothing says why: no file on the card, a damaged file, not in it, needs
the station's ID.

The name, best first:

1. the code plug's own contacts
2. the code plug's people
3. `IDS.BIN` (by the station's DMR ID, so only when the ID is known)
4. a saved online answer
5. the call's prefix: the country only

The place, best first:

1. what the station itself sent: a grid, a position
2. `STATIONS.CSV`
3. a saved online answer
4. the middle of the prefix's area, marked "about"

A portable call (`W1ABC/P`) is looked up as it is, then as its home call. The
home call's place is marked "home" and is not used at all when the call says
the station is somewhere else (`VE3/W1ABC`, `W1ABC/6`).

**The code plug** needs `app/cp_card.c`, which is not in every build. Without it
the page says "code plug: not in this version".

## The card

The remote task owns the card and does all the reading (`stn_card_poll()`), a
part a turn. A page only leaves its question. Nothing is ever asked from the
audio path: a call is decoded there and looked up later.

A person in a code plug of 100,000 is found in at most 5 blocks of 512 bytes.
16 answers of 368 bytes are kept, for 60 s; a work area of 4,928 bytes is taken
from the heap only while there are questions. Of the logs the newest 512 KB of
each file and the newest 64 POTA files are read.

| File | |
|---|---|
| `CODEPLUG.BIN` | the code plug's contacts and people (docs/CODEPLUG.md) |
| `IDS.BIN` | DMR IDs |
| `STATIONS.CSV` | places heard or typed |
| `LOOKUP.BIN`, `LOOKUP.CSV` | saved online answers (QRZ, HamQTH, RadioID, aprs.fi). SAVED shows each as it was given, aprs.fi's with its credit |
| the ADIF logs, `CONTEST.TXT` | past contacts |

Nothing in the firmware writes `LOOKUP.BIN` yet.

## LOOK UP: online, and why it is not there yet

LOOK UP says: "LOOK UP needs a secure link that checks the server, which this
version does not have. Nothing was sent." No request is built and there is no
place to type a login.

A QRZ or HamQTH look-up sends the user's own login, so it may only go over a
link whose server was checked. What there is and what is missing:

- `wifi/tcp_stream.h` has a strict link (`TCP_STREAM_TLS`): the Wi-Fi module
  makes the TLS link, checks the certificate, and the link is closed before a
  byte is sent if the check fails.
- **Missing:** the module has no root certificates to check against, so the
  strict link is always refused. They have to be written into the module's own
  flash, which this firmware never does (issue #108,
  docs/cloud/root-certs.md).
- **Missing:** QRZ's and HamQTH's own roots. `tools/ca_roots` has those of the
  servers used today; which root `xmldata.qrz.com` and `www.hamqth.com` need has
  not been established.
- **Never** for this: `TCP_STREAM_TLS_UNCHECKED`, which WEATHER and the online
  update use. They send no secret.
- The strict link has not been tried on a radio.
- Then: the switch (OFF at first), the login page (masked, never logged), the
  daily limit, one request at a time, and writing `LOOKUP.BIN`.
  `crates/lookups` builds the requests and reads the answers, tested with
  canned answers.

The words for each reason (off, no Wi-Fi, no login, login refused, no QRZ
subscription, daily limit, too soon, not listed, no call) are in
`app/stn_text.c` and tested, ready for the fetch.

## In an app

`kit_station_open(call)`: see [APPS.md](APPS.md), "Who a callsign is".

## Files

| File | |
|---|---|
| `src/app/stn_look.c` | the rule: sources, order, portable calls, logs. No card, no screen |
| `src/app/stn_card.c`, `stn_cp.c` | the card's part; the code plug |
| `src/app/stn_text.c` | the page's words, and the web's (`stn_json`) |
| `src/app/stn_ui.c` | the page |
| `src/app/stn_touch.c` | the one tap or hold every page uses |
| `src/app/stn_heard.c` | when and where it was heard: RX HISTORY, the map |
| `src/app/stn_offer.c` | the name offered while a call is typed |
| `src/apps/kit/kit_station.c` | all of it in a card app |

Tests: `test_stn_look`, `test_stn_card` (100,000 people, missing and damaged
files), `test_stn_text` (every reason), `test_stn_offer`, `test_kit_station`,
`tools/test_sim_station.py` (each page in the simulator),
`tools/test_web_station.js`, `tools/test_tx_paths.py`.

## Not checked on a radio

All of it: docs/BETA4_RADIO_TESTS.md, "Station page".
