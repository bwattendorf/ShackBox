# Code plug guide

Your ShackBox code plug is one list of channels for every mode the radio
works: analog FM, AM, SSB and CW, and the digital voice modes D-STAR,
DMR, YSF (C4FM), P25, NXDN and M17. It holds your zones, your talk
groups, reflectors and rooms, and a callsign book, all in one place. You
build it on your computer and copy one file to the SD card.

This is the user chapter. The format and the code behind it are written
up in [`CODEPLUG.md`](CODEPLUG.md) for the record; you do not need that
to make a code plug.

A code plug never lets the radio transmit. It only sets up channels. The
radio's transmit guard still decides at every key-up, and ShackBox still
ships with transmit off. A channel the code plug cannot transmit on
(outside your band plan, marked TX off, or a receive-only mode) is listed
as *receive-only* in the build report.

## Contents

1. [The quick way: build in the browser](#the-quick-way-build-in-the-browser)
2. [What is in a code plug](#what-is-in-a-code-plug)
3. [The five files, by example](#the-five-files-by-example)
   - [CHANNELS.CSV](#channelscsv)
   - [DESTINATIONS.CSV](#destinationscsv) (talk groups, reflectors, rooms)
   - [RXGROUPS.CSV](#rxgroupscsv) (receive group lists)
   - [ZONES.CSV](#zonescsv)
   - [PEOPLE.CSV](#peoplecsv) (the callsign book)
4. [A channel for each mode](#a-channel-for-each-mode)
5. [People and talk groups](#people-and-talk-groups)
6. [Putting CODEPLUG.BIN on the card](#putting-codeplugbin-on-the-card)
7. [When a row is refused: the messages](#when-a-row-is-refused-the-messages)
8. [Where the data comes from](#where-the-data-comes-from)

## The quick way: build in the browser

The easiest way is the **code plug builder** on the ShackBox web site
(`codeplug.html`). It runs entirely in your browser: once the page has
loaded it works offline, and nothing you drop on it ever leaves your
computer.

1. **Drop your files on the page.** Use what you already have:
   - Your radio programmer's export. From AnyTone CPS: *Tool > Export >
     Export All*, then drop the CSV files. From OpenGD77 or the Radioddity
     GD-77: export the CSV files. For D-STAR repeaters: an Icom repeater
     list CSV (CS-705, CS-9700, CS-52, or RepeaterBook's Icom export), or
     an Icom memory-channel CSV from CS-705. From CHIRP: *File > Export to
     CSV*.
   - Your own ShackBox CSV files, if you have edited any (below).
   - A callsign list you downloaded yourself from RadioID.net (the DMR
     user CSV, or the NXDN CSV — name the file with "nxdn" in it so the
     builder reads the ID as NXDN).

   Drop more than one radio's files at once and the builder merges them
   into one code plug. Anything it does not recognise is listed and left
   out.

2. **Press "Build the code plug."**

3. **Read the report.** It tells you how many channels, destinations,
   zones and stations came across, which rows were refused and why (with
   the file and line number), which rows were merged into which, and which
   channels are receive-only.

4. **Save.** The builder shows a download link for **CODEPLUG.BIN** (the
   one file the radio reads) and links for the five CSV files so you can
   keep editing them. It also offers a CHIRP CSV and AnyTone CPS files, in
   case you want to take your channels back to another programmer.

5. Copy **CODEPLUG.BIN** to the SD card (see
   [below](#putting-codeplugbin-on-the-card)).

If you have no other radio to export from, skip the drop and just write
the five CSV files yourself, as the next sections show, then drop those
on the builder to check them and make the card file.

## What is in a code plug

Four kinds of thing, each written once and pointed to by name:

- **Channels** — a frequency (or a repeater's one mode) and where it
  talks. Your main list. File: `CHANNELS.CSV`.
- **Destinations** — where you talk in a digital mode: a DMR/P25/NXDN
  talk group or private call, a D-STAR reflector, a YSF or FCS room, an
  M17 reflector. Written once, named by channels. File:
  `DESTINATIONS.CSV`.
- **People** — the callsign book: one row a station, with every ID it
  uses (DMR, NXDN, P25) and a name and place. File: `PEOPLE.CSV`.
- **Groups and zones** — a receive group list (`RXGROUPS.CSV`) is the set
  of talk groups a digital channel listens to; a zone (`ZONES.CSV`) is a
  named set of channels you switch between, and one zone may mix modes.

A **site** is not its own file: it is just the channels that share the
same `SITE` callsign in `CHANNELS.CSV`. Give a repeater's FM, DV and DMR
channels the same `SITE` and the radio can show them as one site.

## The five files, by example

Every file is plain CSV: a header row, then one row per thing. Open them
in any spreadsheet, or a text editor. The rules:

- The first row is the header. Columns are found by their name, in any
  order and any case; a column you do not need you can leave out of the
  header, or leave its cell blank for the default.
- A line that starts with `#` is a comment (each file the builder writes
  begins with one).
- Quote a field with commas in it with `"..."` (double a quote inside as
  `""`).
- Keep each field to plain text; a field longer than 40 characters is
  refused for that row.

The examples below use made-up callsigns and frequencies.

### CHANNELS.CSV

Your channel list. The columns you will use most: `CH` (a number 1 to
10000, each once), `NAME`, `SITE`, `MODE`, `RX`, `TX`, and then the
columns a given mode needs.

```
CH,NAME,SITE,MODE,RX,TX,CODE,DEST,RXGROUP,RPT1,RPT2,TXTONE,RXTONE,SKIP,LAT,LON,COMMENT,TXRULE
1,Q1RPT FM,Q1RPT,FM,146.940,146.340,,,,,,100.0,100.0,,,,2 m repeater,FREE
2,Q1RPT DMR TG9,Q1RPT,DMR,442.0125,447.0125,1/2,Local 9,LOCAL,,,,,,,,,CCFREE
3,Q1RPT DV,Q1RPT,DV,145.130,144.530,,CQCQCQ,,Q1RPT  B,Q1RPT  G,,,,,,,
4,Q1RPT REF,Q1RPT,DV,145.130,144.530,,REF999 C,,Q1RPT  B,Q1RPT  G,,,,,,link to reflector,
10,Simplex 2m,,FM,146.520,,,,,,,,,,,,calling frequency,
11,NOAA WX,,WFM,162.550,OFF,,,,,,,,,,,,
13,UHF tone,,NFM,446.000,,,,,,,D023N,D023N,,,,DCS both ways,
```

What the common columns mean:

- `MODE` is one of `LSB USB CW RTTY AM FM NFM WFM DV DMR YSF P25 M17 NXDN`
  (`NFM` is narrow FM; `WFM` is wide FM, receive only).
- `RX` is the receive frequency in MHz, e.g. `146.520` or `442.0125`.
- `TX` sets transmit: leave it **blank** for simplex (transmit on `RX`);
  write an offset like `+0.6` or `-5`; write a whole frequency like
  `147.12`; or write `OFF` for a receive-only channel like a weather
  station.
- `TXRULE` is when the channel may transmit: **blank** (or `ALWAYS`) any
  time; `FREE` only when the channel is free; `CCFREE`, on a DMR channel,
  only when nobody is using its color code. It can only refuse a key-up,
  and needs the radio's SQL set: with SQL open the radio cannot tell, and
  refuses.
- `TXTONE` / `RXTONE` are for FM and NFM only: a CTCSS tone such as
  `100.0`, or a DCS code such as `D023N` (normal) or `D023I` (inverted).
  `TXTONE` is the tone you send to open a repeater;
  `RXTONE` is tone squelch (your radio stays quiet until it hears that
  tone).
- `SKIP` = `Y` passes the channel over when scanning.
- `LAT`, `LON` (both or neither, decimal degrees) let the radio sort
  repeaters by distance.
- `CODE`, `DEST`, `RXGROUP`, `RPT1`, `RPT2` are how a digital channel is
  set; see [A channel for each mode](#a-channel-for-each-mode).

### DESTINATIONS.CSV

Where you talk in a digital mode, written once and named by channels.

```
NAME,MODE,ID,TYPE,NETWORK,MODULE,HOST,PORT
Local 9,DMR,9,GROUP,BM,,,
Q1AAA,DMR,9990001,PRIVATE,,,,
All Call,DMR,16777215,ALL,,,,
REF999 C,DV,999,REFLECTOR,REF,C,ref999.example.net,20001
Room 99999,YSF,99999,REFLECTOR,FCS,,fcs.example.net,62500
P25 Tac 2,P25,10200,GROUP,,,,
NX Test,NXDN,65000,GROUP,,,,
M17-T99 A,M17,,REFLECTOR,M17,A,m17.example.net,17000
```

- `NAME` is what you write in a channel's `DEST`. Each name once.
- `MODE` is the digital mode it belongs to: `DMR P25 NXDN DV YSF M17`.
- `ID`: for DMR a talk group or private ID (1 to 16777215); for P25 a
  group (1 to 65535) or private (to 16777215); for NXDN 1 to 65535; for a
  D-STAR reflector its number; for a YSF/FCS room its room number.
- `TYPE`: `GROUP` (the default for DMR/P25/NXDN), `PRIVATE`, `ALL` (DMR
  all-call), or `REFLECTOR` (D-STAR, YSF, M17, and P25/NXDN reflectors).
- `NETWORK`, `MODULE`, `HOST`, `PORT` are for the hotspot: the network
  (for D-STAR, `REF`, `XRF`, `DCS` or `XLX`), the module letter (needed by
  D-STAR and M17), and the host and port a hotspot links to.

A password is never written here: the radio asks you at link time.

### RXGROUPS.CSV

A receive group list is the set of talk groups (or IDs) a DMR, P25 or
NXDN channel listens to while you sit on one talk group. One member a row:

```
GROUP,DEST
LOCAL,Local 9
LOCAL,Test TG 99901
LOCAL,Q1AAA
```

The group is named by its first row and takes that destination's mode; up
to 32 members, each a talk group or private ID of that mode (not a
reflector). A channel names the group in its `RXGROUP` column.

### ZONES.CSV

A zone is a named set of channels you flip between; one zone may mix
modes. One channel a row, in the order you want them:

```
ZONE,CH
Home Site,1
Home Site,2
Home Site,3
Simplex,10
Simplex,13
```

Up to 250 channels a zone.

### PEOPLE.CSV

The callsign book — one row a station, with every ID that station uses.
When the radio hears a DMR ID, an NXDN ID, a P25 unit ID, or a D-STAR,
YSF or M17 callsign, it finds the same person here and shows the name.

```
CALL,DMR_ID,NXDN_ID,P25_ID,NAME,CITY,STATE,COUNTRY
Q1AAA,9990001 9990002,,,Alpha Tester,Testville,TS,Testland
Q1BBB,9990003,12345,,Bravo Tester,Testville,TS,Testland
Q2CCC,,,1234567,Charlie Tester,Otherton,OT,Testland
```

- `CALL` is required.
- `DMR_ID` may hold several DMR IDs for one station (a radio and a
  hotspot, say), split by blanks, `|` or `;`.
- `NXDN_ID`, `P25_ID`, `NAME`, `CITY`, `STATE`, `COUNTRY` as shown.

Rows with the same callsign are **merged** into one station: the DMR IDs
are joined and the first name and place are kept. This is the file a
downloaded RadioID.net list fills — tens of thousands of rows are fine
(the radio reads them a block at a time from the card, it does not hold
the book in memory).

## A channel for each mode

The digital modes use the `CODE`, `DEST`, `RXGROUP` and (for D-STAR) the
`RPT1`/`RPT2` columns. Here is one channel for each.

**FM / NFM** — tone and squelch in `TXTONE` / `RXTONE`, nothing else:

```
20,2m repeater,,FM,146.940,-0.6,,,,,,100.0,,,,,
```

(`-0.6` is the offset; `100.0` is the CTCSS tone sent to the repeater.)

**DV (D-STAR)** — `DEST` is the UR call: `CQCQCQ` for a simplex or local
call, or a reflector name from `DESTINATIONS.CSV` for the radio to link.
`RPT1` is the access repeater and port (the port letter last, padded to 8
characters, e.g. `Q1RPT  B`), `RPT2` the gateway (`Q1RPT  G`). Leave
`RPT1` blank for simplex DV.

```
3,Q1RPT DV,Q1RPT,DV,145.130,144.530,,CQCQCQ,,Q1RPT  B,Q1RPT  G,,,,,,
```

**DMR** — `CODE` is `colour-code/slot`, e.g. `1/2` (colour code 1, time
slot 2); `DEST` is a talk group from `DESTINATIONS.CSV` or just a talk
group number; `RXGROUP` is the receive group list it listens to.

```
2,Q1RPT DMR TG9,Q1RPT,DMR,442.0125,447.0125,1/2,Local 9,LOCAL,,,,,,,,
```

**YSF (C4FM)** — `CODE` is the DG-ID: `tx` or `tx/rx` (0 listens for
all); `DEST` is a YSF or FCS room from `DESTINATIONS.CSV` (for the hotspot
to link), or blank:

```
5,YSF room,Q2YSF,YSF,440.500,445.500,10/0,Room 99999,,,,,,,,,
```

**P25** — `CODE` is the NAC, three hex digits (default `293`); `DEST` is
a talk group or a talk group number:

```
6,P25 Tac,Q3P25,P25,441.700,446.700,293,P25 Tac 2,,,,,,,,,
```

**NXDN** — `CODE` is the RAN (0 to 63, default `0`); `DEST` is an NXDN
talk group or a number:

```
7,NXDN 65000,,NXDN,441.100,446.100,1,NX Test,,,,,,,,,
```

**M17** — `CODE` is the CAN (0 to 15, default `0`); `DEST` is an M17
reflector from `DESTINATIONS.CSV` or a destination call such as `@ALL` or
a callsign:

```
8,M17 reflect,Q4M17,M17,433.475,,5,M17-T99 A,,,,,,,,,
```

## People and talk groups

Two things make the digital screens readable:

- **People** (`PEOPLE.CSV`) is the callsign book. Fill it with your own
  contacts, or drop a RadioID.net user list on the builder, and the radio
  shows a heard station's name and place. The code plug's people book
  supersedes the older `IDS.BIN` when it is present (it holds more: every
  field `IDS.BIN` has, plus NXDN and P25 IDs, several DMR IDs a station,
  and a callsign index). Without a code plug, the radio keeps using
  `IDS.BIN`, so nothing you have now stops working.

- **Destinations** (`DESTINATIONS.CSV`) names talk groups and reflectors
  once. A private DMR contact you put there (TYPE `PRIVATE`) also names a
  heard private call, so the radio can show "Q1AAA" instead of a bare ID.

## Putting CODEPLUG.BIN on the card

The radio reads one compiled file: `CODEPLUG.BIN`.

1. Save `CODEPLUG.BIN` from the builder (or build it from your CSV
   files).
2. Copy it to the SD card at `\SHACKBOX\CONFIG\CODEPLUG.BIN`. Use a card
   reader, or send it over USB, or upload it from the radio's Wi-Fi page.
3. If you want to keep the five CSV files on the card too, put them in
   `\SHACKBOX\CONFIG\CODEPLUG\`. The radio does not read them — it reads
   only `CODEPLUG.BIN` — but keeping them there means you can edit and
   rebuild later without hunting for them.

To change a code plug, edit the CSV files, drop them on the builder
again, save a new `CODEPLUG.BIN`, and copy it over.

## When a row is refused: the messages

The builder never drops a row in silence. Every row it cannot use is
listed with its file, its line number (counting from 1, the line the row
starts on) and a short reason. Rows that were *kept* but changed (text cut
to fit, a value with no place, two rows merged) are listed too, so you can
see exactly what happened. Here is what each reason means.

Refused — the row was not used:

| Message | What to fix |
|---|---|
| `header` | a required column is missing, or the file is not the kind expected |
| `bad CSV` | an unclosed quote, too many fields, or a line that is far too long |
| `channel number` | `CH` is not 1 to 10000 |
| `channel again` | that `CH` number was already used (the first one is kept) |
| `name` | a name is over 16 characters or has odd characters |
| `mode` | a `MODE` the radio cannot work |
| `RX frequency` | `RX` is missing or not a frequency |
| `not receivable` | the receiver does not tune that frequency |
| `TX` | `TX` is not blank, `OFF`, an offset or a frequency |
| `code` | `CODE` is wrong for the mode (e.g. a DMR slot that is not 1 or 2) |
| `destination` | `DEST` is wrong for the mode, unknown, or names a destination of another mode |
| `RX group` | the `RXGROUP` is unknown, of another mode, or on a mode that has none |
| `repeater call` | `RPT1`/`RPT2` is bad, is on a non-DV channel, or `RPT2` has no `RPT1` |
| `tone` | not a real CTCSS tone or DCS code, or a tone on a non-FM channel |
| `skip` | `SKIP` is not `Y` or `N` |
| `position` | a bad `LAT`/`LON`, or only one of the two given |
| `comment` | a comment over 24 characters or with odd characters |
| `no room` | a limit was reached (see the limits in `CODEPLUG.md`) |
| `destination name` / `destination again` / `destination mode` / `destination ID` / `destination type` | a `DESTINATIONS.CSV` row breaks a rule for that column |
| `group name` / `unknown destination` / `group mode` / `group full` | an `RXGROUPS.CSV` row breaks a rule |
| `zone name` / `unknown channel` / `zone full` | a `ZONES.CSV` row breaks a rule |
| `callsign` / `station ID` | a `PEOPLE.CSV` row has a bad callsign or an ID out of range (or more than 8 DMR IDs) |
| `network or host` | a destination's `NETWORK`/`MODULE`/`HOST`/`PORT` is wrong for its mode |
| `site` | `SITE` is not a valid callsign |

Kept, but worth knowing (the row is still in the code plug):

| Message | What it means |
|---|---|
| `text cut` | an imported name or comment was too long and was shortened |
| `value dropped` | an imported value has no place in the code plug (e.g. a priority flag) and was left out |
| `destination dropped` | an imported channel's talk group could not be found or made |
| `merged` | this row was the same as one already in, and was merged into the channel or destination named |
| `differs from earlier row` | a `PEOPLE.CSV` row disagrees with an earlier row for the same callsign; both are kept and the clash is flagged |
| `ID on two callsigns` | the same ID is listed under two callsigns; both are kept |

Receive-only (the channel is in the code plug but cannot transmit):

| Message | Why |
|---|---|
| `RX only: TX off` | the channel's `TX` is `OFF` |
| `RX only: mode` | the mode never transmits (WFM) |
| `RX only: RX outside band plan` | the receive frequency is outside your transmit band plan |
| `RX only: TX outside band plan` | the transmit frequency is outside your band plan |

If the builder refuses the whole `CODEPLUG.BIN` when the radio loads it
(for example `not a code plug file`, `code plug from a newer builder`, or
`code plug damaged`), rebuild it from your CSV files and copy it over
again; a damaged file usually means the copy to the card was cut short.

## Where the data comes from

The builder imports files you already have or download yourself; it never
fetches anything.

- **RadioID.net** DMR and NXDN user lists: download them yourself and drop
  them on the builder. ShackBox does not fetch them, and they are not
  shipped with it; the list you download stays on your own card.
- **RepeaterBook**: export an Icom or CHIRP file from it and import that.
- **DVRef** reflector lists (YSF, P25, NXDN): these may be shipped with
  credit, and the builder can read them into destinations.
- Your other radio's CPS export (AnyTone, OpenGD77, CHIRP, Icom) is your
  own file.

Your finished `CODEPLUG.BIN` stays on your SD card.
