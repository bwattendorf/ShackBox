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
| CWSKIM (card app) | tap a spot |
| JT9 (card app) | hold a message (a tap takes its station for the TX line) |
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
| `IDS.BIN` | DMR IDs (below) |
| `STATIONS.CSV` | places heard or typed |
| `LOOKUP.BIN`, `LOOKUP.CSV` | saved online answers (QRZ, HamQTH, RadioID, aprs.fi). SAVED shows each as it was given, aprs.fi's with its credit |
| the ADIF logs, `CONTEST.TXT` | past contacts |

`LOOKUP.BIN` is written by LOOK UP (64 records of 192 bytes: a new answer takes
the call's own place, else a free one, else the oldest's).

## IDS.BIN: the call signs by DMR ID

`\SHACKBOX\CONFIG\IDS.BIN`, or `\IC-705\IDS.BIN` on an older card (the first is
used when both are there). Made by any of:

- **the radio** (`src/app/ids_make.c`): MENU > DV > DV GW > SETUP > LINKS > IDs >
  MAKE, or the console's `ids make` (`ids stop`, and `ids` for how far it is),
  from `\SHACKBOX\CONFIG\USER.CSV`, RadioID.net's `user.csv` as the user
  downloaded it;
- **a PC**: `python3 tools/ids_make.py user.csv IDS.BIN`;
- OpenDMR's `tools/ids/id_db.py`, as before.

**Nothing is fetched.** RadioID asks programs to register before they
download (docs/SERVICES.md, RadioID): a fetch may be added once that is
answered. It would save the download as `USER.CSV` and start the same work.

What is kept: ID, call sign, **first** name, city, state, country. Not the last
name. No name, call or ID goes into the log.

How: the list (17 MB) is read four times, 4 KB and a few milliseconds a turn of
the remote task: once to check and measure it, then for the records, the first
names and the places. A name or place seen lately is stored once; what was seen
is a table of hashes, so no text of it is held. About 180 KB of heap while it
works (refused, in words, if that is not free). A list not in the order of its
IDs is sorted on the card first (runs of about 96 KB, 16 merged at a time: two
temporary files as large as the list).

The new file is `IDSNEW.TMP` until it has been read back and its CRC is right;
then `IDS.BIN` becomes `IDSOLD.TMP`, `IDSNEW.TMP` becomes `IDS.BIN`, and the old
one goes. After a power cut the next start finishes that or sweeps up. It has the
date of `USER.CSV`. The pages use it at once: answers given from the old file are
asked again.

Limits: 2048 blocks of records, 65,536 first names stored once (past
them in the record), 196,608 places, 254 countries, 4095 places in another country than the ID's
first three digits say. A record past a limit keeps its call and name without
a place; the console's `ids` counts them.

## LOOK UP: online

OFF until SET > Function > **Call Lookup** is ON (settings byte 984) and
`\SHACKBOX\CONFIG\LOOKUP.TXT` has a login:

```
QRZ_USER=...
QRZ_PASSWORD=...
HAMQTH_USER=...
HAMQTH_PASSWORD=...
```

The login is a file and not a page because ShackBox's screen is also the web
page's: only a card app may ask for a password (`tools/test_secret_kbd.py`).
A password is 1 to 64 printable characters without a blank (the library's rule).

What a touch does, in order:

1. The row OFF, no Wi-Fi, or no time yet: said, and nothing more.
2. QRZ, then HamQTH; one with no login is passed over. An answer of that
   service on the card less than 30 days old is shown, and nothing is sent.
3. The library's rules: a look-up every 10 s, 500 requests a UTC day for each
   service (counted in RAM: a restart begins again), a longer wait after each
   failure. The touch stands for "heard": the library refuses other calls.
4. A login if there is no session, then the call. QRZ's session is kept until
   QRZ drops it, HamQTH's 55 minutes; a dropped one is made again once.
5. The answer into `LOOKUP.BIN`; the page reads the card again and shows it.

HamQTH is asked when QRZ refuses the login, does not have the call, fails or
must wait. When neither answers, a refused login is what the page says.

**The login's way.** Read from the card for a login alone; the request built in
one buffer on the heap; given to `app/net_get.c`, which asks for the checked link
(`TCP_STREAM_TLS`) and no other, asks once more before the first byte, and never
follows a redirect; wiped as soon as it is sent, and the link's own buffers when
it closes. The session key is in RAM until the row is OFF or the radio is.
Nothing of it is logged, shown or written; the log stars both passwords besides;
`get` refuses `LOOKUP.TXT` over the cable too, and a bug report leaves it out.
A refused login is remembered as a checksum and not sent again until the file
changes.

**What it still needs** is in docs/cloud/rc1-04-call-lookup.md: the root
certificates of QRZ and HamQTH, and a radio.

USB console: `lookup` says ON or OFF, which logins the card has, the counts and
how the last one ended.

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
| `src/app/lookup_net.c`, `lookup_cfg.c` | LOOK UP online; `LOOKUP.TXT` |
| `src/app/net_get.c` | the one HTTPS GET over a checked link, the Heard Map's too |
| `src/app/stn_heard.c` | when and where it was heard: RX HISTORY, the map |
| `src/app/stn_offer.c` | the name offered while a call is typed |
| `src/apps/kit/kit_station.c` | all of it in a card app |

Tests: `test_stn_look`, `test_stn_card` (100,000 people, missing and damaged
files), `test_stn_text` (every reason), `test_stn_offer`, `test_kit_station`,
`tools/test_sim_station.py` (each page in the simulator),
`tools/test_web_station.js`, `tools/test_tx_paths.py`; LOOK UP online:
`test_net_get`, `test_lookup_cfg`, `test_lookup_net` (made-up servers, the
library's PC build).

## Not checked on a radio

All of it: docs/BETA4_RADIO_TESTS.md, "Station page".
