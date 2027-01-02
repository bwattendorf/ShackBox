# Winlink gateway list and the CMS telnet route

Research for Bruce's "GET it and STORE it on the card" (CLAUDE.md, "Winlink
in the firmware", 2026-12-18), and the formats ShackBox uses. Library:
`crates/wlgw` (list) and `crates/winlink/src/telnet.rs` (CMS login); C:
`shackbox_wlgw.h`, `sbx_wlcms_*` in `shackbox_winlink.h`. Researched
2026-12-18 by a cloud session; a programmer's reading, nothing tried
against Winlink's servers.

## 1. Ways to get the gateway (RMS) list

Winlink documents three. Only the first two can run on the radio.

### 1a. The web API (internet: Wi-Fi or a phone hotspot)

**What Winlink publishes** (api.winlink.org, its front page "CMS Web
Services API", version 5.0.9845, read 2026-12-18):

- Every call needs an **access key**. The key is **specific to an
  application and its author**, and is issued **free of charge on request
  by a Winlink administrator**.
- Usage guidelines on that page: check parameters before sending them
  (especially user input); check a call sign has an account
  (`account/exists`) before using it; **limit requests to actual need**
  ("excessive use may get the key disabled"); use the API only for its
  intended purposes and ask Winlink when unsure; handle errors (recurring
  unhandled errors may also get the key disabled).
- **No numeric rate limit** is published.
- Gateway operations listed: GatewayListing, GatewayProximity,
  GatewayStats, GatewayChannelReport, ChannelList (and channel add/delete
  for sysops), HybridStationList. Their per-operation metadata pages
  (`/json/metadata?op=...`) refused automated reading (HTTP 403), so
  their parameters were **not** read.

**The call ShackBox's parser is written for** is the one Pat (MIT) uses
to keep its RMS list, read in Pat's source (`internal/cmsapi/api.go`,
commit 83966f5):

```
POST https://api.winlink.org/gateway/status.json
Content-Type: application/x-www-form-urlencoded
key=<ShackBox's own key>&Mode=AnyAll&HistoryHours=48&ServiceCodes=PUBLIC
```

`Mode` (Pat's comment): `packet`, `pactor`, `robustpacket`, `allhf` or
`anyall`; `HistoryHours` at most 48; `ServiceCodes` defaults to `PUBLIC`
(Emcomm groups have their own codes). The answer is JSON:

```
{"Gateways":[{"Callsign","BaseCallsign","Latitude","Longitude",
   "Timestamp":"\/Date(<ms since 1970>)\/","LastStatus":"<RFC 1123>",
   "HoursSinceStatus","Comments","RequestedMode",
   "GatewayChannels":[{"Frequency" (Hz),"Mode" (number),
      "SupportedModes" (e.g. "Packet 1200", "ARDOP 2000", "VARA 2750",
      "VARA FM WIDE", "Pactor 3,4", "Robust Packet"),"Gridsquare",
      "OperatingHours" ("00-23"),"Baud","RadioRange","Antenna",
      "ServiceCode","Timestamp"}, ...]}, ...],
 "ResponseStatus":{...}}
```

A full answer is large: Pat's 2026 snapshot has about 2100 gateways and
4800 channels (a few MB of JSON), so it is read as a stream
(`wlgw::status`), never held whole. Frequencies for HF sound-card modes
and Pactor are the **centre** of the signal: the dial is 1500 Hz lower
(USB); packet and FM channels are dial frequencies (Pat's rule,
`app/freq.go`).

**Rules for ShackBox (to decide with Bruce):**

- ShackBox needs **its own key**. Pat's key is in Pat's public source
  ("issued December 2017 by the WDT for use with Pat"); it is Pat's, and
  ShackBox must never use or copy it. Bruce asks a Winlink administrator
  for a ShackBox key (see open questions).
- A key built into a public firmware is public. Ask Winlink whether that
  is acceptable for a radio's firmware or whether each operator should
  request their own (the card's `\SHACKBOX\CONFIG` could hold it, masked
  like the Wi-Fi password, never in the log).
- "Actual need": fetch only when the operator asks (a GET LIST button),
  never on a timer at every start; the page shows the list's age so the
  operator knows when it is worth refreshing. A sensible floor: at most
  once a day unless the operator insists.
- The list stays on the operator's own card; ShackBox ships no gateway
  data (no terms found that allow redistributing it).

### 1b. Over the air: a catalog request message

From Winlink's own FAQ (K7BFL, "Frequently Asked Questions about Winlink
2000", revised 2023-03-11, PDF on winlink.org; answers A820, A830, A2560,
A2570):

- A catalog request is an ordinary Winlink message **To `INQUIRY`**
  (the FAQ writes `INQUIRY@winlink.org`), **Subject `REQUEST`** (without
  `//WL2K`), with one catalog item code per body line. It goes out with
  the next connection to any RMS or the CMS; the answer comes back as mail
  at a later connection.
- `LIST` asks for a whole new catalog (the list of item codes);
  `UPDATE_CAT` for an update.
- The one gateway-list item the FAQ names is **`PUB_PACTOR`** (category
  WL2K_RMS: the public Pactor gateways and their frequencies). The FAQ
  says the lists "are compiled by the WL2K server from actual on-air
  stations reporting in within the last 48 hours".
- No public source read names the items for packet, ARDOP or VARA lists
  (a third-party project, POTACAT, also found only unofficial names), and
  **the reply's format is not published** (AirMail turns it into its
  frequency list itself).

So `wlgw::catalog` writes the request (`request_body`, tested to make a
valid message with `winlink::message::Writer`), but **no parser for the
reply exists yet**: it needs a real reply message from Bruce's account
(a LIST answer, to learn the item names, and a PUB_PACTOR answer, to see
the format) before one can be written. Until then the card file can only
be filled from the web API.

### 1c. The web page

Winlink's RMS channel page (winlink.org/RMSChannels, named in the FAQ) is
for people; it refused automated reading and is not used.

## 2. The card file

`\SHACKBOX\CONFIG\WLGW.BIN` (planned name), little-endian, made by
`wlgw::file::Writer`, read by `wlgw::file::Reader` (both streaming).

| Offset | Size | Header field |
|---|---|---|
| 0 | 8 | magic `SBXWLGW1` |
| 8 | 2 | version, 2 (1 is still read) |
| 10 | 2 | record size, 56 (version 1: 44) |
| 12 | 4 | number of records (at most 65535) |
| 16 | 4 | **fetch time**, Unix seconds UTC (the page shows the list's age from it) |
| 20 | 1 | source: 1 web API, 2 catalog message, 0 other |
| 21 | 3 | zero |
| 24 | 4 | CRC-32 of all the records |
| 28 | 4 | CRC-32 of header bytes 0..27 |

| Offset | Size | Record field (one gateway channel) |
|---|---|---|
| 0 | 12 | call with SSID, upper case, NUL-padded |
| 12 | 4 | latitude, 1e-7 degree (signed) |
| 16 | 4 | longitude, 1e-7 degree (signed) |
| 20 | 4 | frequency as listed, Hz |
| 24 | 4 | last report, Unix seconds UTC (0 unknown) |
| 28 | 2 | the API's numeric `Mode` (0xFFFF none) |
| 30 | 2 | parameter: packet baud; ARDOP, VARA HF, WINMOR bandwidth Hz; VARA FM 1 = wide; Pactor highest level |
| 32 | 1 | family: 0 packet, 1 Pactor, 2 ARDOP, 3 VARA HF, 4 VARA FM, 5 Robust Packet, 6 WINMOR, 7 other |
| 33 | 1 | flags: 1 open to everybody (below), 2 position from the grid square, 4 no position, 8 FM channel of an HF modem, 16 a named modem whose frequency is the signal's centre |
| 34 | 2 | operating hours UTC, first and last (0xFF unknown) |
| 36 | 6 | grid locator, NUL-padded |
| 42 | 2 | zero |
| 44 | 12 | the modem's name, upper case, NUL-padded (not in version 1: then the family's) |

**The modem's name.** The first word of `SupportedModes`: ARDOP, VARA,
PACTOR, PACKET, ROBUST, WINMOR, or for family 7 whatever the list says. A
`ServiceCode` with MERCURY, DATA2G or XARA goes before it (`wlgw::NAMED_HF`):
those modems stand in for VARA at a gateway, so the mode may say VARA. They
are then family 7, never found by the VARA filter, and on HF their frequency
is read as the signal's centre, as VARA's (**an assumption**: no real entry
was seen here).

**Open to everybody:** `PUBLIC` is one of the service codes, or the codes
name only such a modem. Any other code is a group's own.

**Not known:** the request asks for `ServiceCodes=PUBLIC` (1a). If the server
then leaves out gateways whose only code is a modem's name, REFRESH will not
bring them; a list saved on a PC with other codes and read with IMPORT will.

CRC-32 is the zip/PNG one (`mapfile::crc32`). A full list is about 270 KB.
Writing: write a 32-byte gap, append each record as the download
arrives, write the header last, into a new file renamed over the old one
only when the import finished without error, so a failed fetch keeps the
old list. Reading: a damaged header, a flipped bit anywhere, a cut or an
extra byte is refused, and a search keeps nothing from a refused file.

Positions: the gateway's latitude and longitude; when it gives none (or
0, 0), the centre of the channel's grid square (flag 2); neither: flag 4,
never returned by a search.

## 3. The search

`wlgw::query::Nearest<N>` (C: 16 kept): channels offered one at a time as
the file is read, the N nearest that pass the filter kept in distance
order, with distance (great circle, the APRS crate's formula) and initial
bearing from the radio, and the dial frequency. Filters: bands (the 13
amateur bands the IC-705 transmits on, 160 m to 70 cm), families, a modem's
name, maximum distance, maximum age of the gateway's last report (channels with no time
are kept), PUBLIC only. Picking one tunes nothing by itself (the page's
TUNE does, as the repeater directory's).

## 4. Telnet to the CMS (route 1 in Bruce's order)

- Host **cms.winlink.org**, port **8772** (Winlink FAQ 2023: "Telnet
  connections are made by connecting to cms.winlink.org on port 8772 ...
  The password is CMSTELNET"). wl2k-go (MIT) dials `server.winlink.org:8772`;
  the firmware may try it second.
- Login (wl2k-go `transport/telnet/dial.go`, commit 1d59b0a): read lines
  ending in CR; a line starting `callsign` (any case): send the call and
  CR; a line starting `password`: send `CMSTelnet` and CR; from then on
  the connection carries an ordinary B2F session with target `WL2K`,
  including the account's secure login (`;PQ:` challenge, `;PR:` answer).
- `CMSTelnet` is a **public access code**, the same for every user, not a
  secret. The operator's own password is never sent: it is lent by the
  store only to compute the `;PR:` answer when the CMS challenges, as over
  radio.
- Our additions to wl2k-go's login: a line feed also ends a line; a prompt
  waiting with no line end is answered when its colon arrives; a `***`
  line before the hand-over is a refusal (text kept for the screen);
  30 s login timeout (wl2k-go's dial timeout), then the session's own.
- No TLS: port 8772 is plain TCP. Winlink's FAQ mentions no encrypted
  telnet. The account password never crosses it, but message contents do.
- Part 97 does not apply to the internet leg; Winlink's terms (no business
  use, plain language) do.

## Sources

- Winlink, CMS Web Services API front page, https://api.winlink.org/
  (read 2026-12-18 through a summarising fetch; metadata pages HTTP 403).
- Winlink, "Frequently Asked Questions (FAQ) about Winlink 2000", K7BFL,
  revised 2023-03-11,
  https://winlink.org/sites/default/files/download/wl2k_faq_20230311.pdf
  (text extracted with pdftotext; answers A820, A830, A2560, A2570 and the
  telnet note near Q111). No licence stated; facts only, nothing copied.
- Pat, https://github.com/la5nta/pat, MIT, commit 83966f5:
  `internal/cmsapi/api.go` (endpoint, parameters, answer fields),
  `app/rmslist.go`, `app/freq.go` (dial offset rule, mode tests). Its
  embedded `gateway_status.json.gz` (real 2026 data) was read only to list
  the `SupportedModes` texts and sizes; none of it is in this repository.
  Notice in `crates/wlgw/LICENSE-pat`.
- wl2k-go, https://github.com/la5nta/wl2k-go, MIT, commit 1d59b0a:
  `transport/telnet/dial.go`. Notice in `crates/winlink/LICENSE-wl2k-go`.
- Winlink web pages winlink.org/node/161 ("How to update gateway
  frequencies in Airmail") and winlink.org/B2F refused automated reading
  on 2026-12-18 (HTTP 403); their content is known here only through a
  search engine's summary and the FAQ.
