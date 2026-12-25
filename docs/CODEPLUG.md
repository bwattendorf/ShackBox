# ShackBox code plug (all modes)

One code plug for every mode ShackBox works: analog FM/AM/SSB/CW, D-STAR
(DV), DMR, YSF/C4FM, P25, NXDN and M17. It is five spreadsheet files you
edit on a PC, or build in the browser from another radio's export, and
one compiled file the radio reads from the SD card.

Issue #126. Code: `crates/codeplug` (Rust, `no_std`, no allocation),
`web/codeplug.html` + `web/codeplug.js` (the builder),
`include/shackbox_codeplug.h` (the C interface).

**Transmit.** Nothing in a code plug allows transmit. A channel whose
TX is `OFF`, whose mode never transmits (WFM), or whose receive or
transmit frequency is outside the band plan is reported as
*receive-only*, and the radio's tx_guard decides again at every key-up
whatever the file says. No column means "allowed"; there is no power
column.

## Contents

1. [The model](#the-model)
2. [The files](#the-files) (CHANNELS, DESTINATIONS, RXGROUPS, ZONES, PEOPLE)
3. [How a channel sets each mode](#how-a-channel-sets-each-mode)
4. [Limits](#limits)
5. [Problems: refused rows, notes, receive-only](#problems)
6. [Importers and merging](#importers-and-merging)
7. [The card file CODEPLUG.BIN](#the-card-file-codeplugbin)
8. [On the radio](#on-the-radio) (RAM, reads, IDS.BIN, DVDIR.BIN)
9. [Data sources and their terms](#data-sources-and-their-terms)
10. [Manual chapter (draft)](#manual-chapter-draft)

## The model

Four kinds of thing, each kept once and pointed to:

| Kind | File | One row is | Points to |
|---|---|---|---|
| **People** | `PEOPLE.CSV` | one station (a callsign) with *every* ID it has: up to 8 DMR IDs, an NXDN ID, a P25 unit ID, name and place | nothing |
| **Destinations** | `DESTINATIONS.CSV` | where you talk, in one mode: a DMR/P25/NXDN talk group or private ID, DMR All Call, a D-STAR reflector + module, a YSF or FCS room, an M17 reflector + module, a P25/NXDN reflector, with its network and the host a hotspot connects to | nothing |
| **Sites** | the `SITE` column of `CHANNELS.CSV` | a physical repeater site, named by its callsign: every channel with that SITE is one mode the site carries (FM, DV port B, DMR slot 2 TG 9, ...) | its channels |
| **Channels** | `CHANNELS.CSV` | a site's mode (or a plain frequency) plus where it talks: a destination, a talk-group number or a call | a destination, an RX group, a site |
| RX groups | `RXGROUPS.CSV` | a member of a receive group list (talk groups / IDs of one mode) | destinations |
| Zones | `ZONES.CSV` | a channel of a zone; one zone may mix modes | channels |

Why this shape:

- **People are one record a callsign.** A caller heard on DMR (by DMR
  ID), on NXDN (by NXDN ID), on P25 (by unit ID) or on D-STAR/YSF/M17
  (by callsign) finds the same record. RadioID's DMR list and its NXDN
  list join on callsign into one station; a station with several DMR IDs
  (a hotspot ID, a second radio) is one record with all of them.
- **Destinations are across modes.** "TG 91", "REF001 C", "FCS00290",
  "M17-M17 A" are all the same kind of thing: a name, a mode, a number
  and/or a module, a network. A channel names one; a scan list or zone
  can hold channels of many modes.
- **A site is not a separate file.** A repeater's modes already are
  channels (each has its own frequency, code and destination); giving
  each the same SITE ties them into one site the radio can show as one
  entry ("Q1RPT: FM 146.940, DV B 145.130, DMR 442.0125 TS2"), find by
  callsign, and find by position. Imports merge on site + frequency.

## The files

On the card in `\SHACKBOX\CONFIG\CODEPLUG\`. Plain CSV: comma-separated,
a header row, `"` quoting (`""` inside quotes), CRLF or LF, UTF-8
(with or without BOM). A line starting `#` is a comment (each file the
builder writes starts with a `#` title line). Columns are found by their
header name, any order, any case; a column may be left out (blank) unless
marked **required**; extra columns are ignored. A field longer than 40
bytes is refused for that row. Text fields are printable ASCII.

Load order (each refers to the ones before): DESTINATIONS, RXGROUPS,
CHANNELS, ZONES, PEOPLE.

### CHANNELS.CSV

| Column | Required | Values | Default (blank) |
|---|---|---|---|
| `CH` | yes | channel number 1..10000, each once | - |
| `NAME` | | up to 16 characters | blank |
| `SITE` | | the repeater site's callsign, up to 10 of `A-Z 0-9 / -` (lower case raised) | none: a plain frequency |
| `MODE` | yes | `LSB USB CW RTTY AM FM NFM WFM DV DMR YSF P25 M17 NXDN NXDN-N` (CW-R is refused: the radio cannot work it yet) | - |
| `RX` | yes | MHz (`146.52`, `442.0125`) | - |
| `TX` | | blank = RX (simplex); `+0.6` / `-5` = offset in MHz; `147.12` = a frequency; `OFF` = never transmit | simplex |
| `CODE` | | by mode, see [below](#how-a-channel-sets-each-mode) | the mode's default |
| `DEST` | | a DESTINATIONS name of the channel's mode; or, without one, DMR/P25/NXDN a talk-group number, DV a UR call (`CQCQCQ`), M17 a destination call (`@ALL`, `Q1ABC`). YSF needs a room from DESTINATIONS or blank | none |
| `RXGROUP` | | an RXGROUPS name of the channel's mode (DMR, P25, NXDN only) | none |
| `RPT1` | | DV only: the access repeater, 8 characters with the port last (`Q1RPT  B`) | simplex DV |
| `RPT2` | | DV only, needs RPT1: the gateway (`Q1RPT  G`) | none |
| `TXTONE` | | FM/NFM only: CTCSS tone `88.5`, or DCS `D023N` / `D023I` | none |
| `RXTONE` | | FM/NFM only: as TXTONE (tone squelch) | open squelch |
| `SKIP` | | `Y` skip when scanning, `N` | N |
| `LAT`, `LON` | | decimal degrees, both or neither | no position |
| `COMMENT` | | up to 24 characters | blank |

### DESTINATIONS.CSV

| Column | Required | Values |
|---|---|---|
| `NAME` | yes | up to 16 characters, each name once (any case) |
| `MODE` | yes | `DMR P25 NXDN DV YSF M17` |
| `ID` | | DMR: 1..16777215; P25 group: 1..65535, P25 private: 1..16777215; NXDN: 1..65535; DV: the reflector number 1..999; YSF: the room number 0..99999 (required); M17: blank |
| `TYPE` | | `GROUP` (default for DMR/P25/NXDN), `PRIVATE`, `ALL` (DMR only), `REFLECTOR` (default and only choice for DV/YSF/M17; also P25/NXDN reflectors) |
| `NETWORK` | | up to 8 of `A-Z 0-9 -`: DV must be `REF`, `XRF`, `DCS` or `XLX`; YSF blank, `YSF` or `FCS`; others free (`BM`, `TGIF`, ...) |
| `MODULE` | | one letter A-Z: required for DV and M17 |
| `HOST` | | up to 30 characters, no blanks: the host a hotspot connects to |
| `PORT` | | 1..65535 |

A password is never a column: the radio asks at link time (as
`crates/dvdir` does).

### RXGROUPS.CSV

`GROUP,DEST`: one member a row. The group (up to 16 characters) is made
by its first row and takes that destination's mode; every member must be
a talk group or private ID (not a reflector) of that mode; up to 32
members. A repeated member is ignored.

### ZONES.CSV

`ZONE,CH`: one channel a row, in order. The zone (up to 16 characters)
is made by its first row; any modes; up to 250 channels. A repeated
channel is ignored.

### PEOPLE.CSV

| Column | Values |
|---|---|
| `CALL` (required) | 1..10 of `A-Z 0-9 / -` (lower case raised) |
| `DMR_ID` | blank, or DMR IDs 1..16777215 split by blanks, `|` or `;` (up to 8) |
| `NXDN_ID` | blank or 1..65535 |
| `P25_ID` | blank or 1..16777215 |
| `NAME`, `CITY`, `STATE`, `COUNTRY` | cut to 24, 16, 12, 16 characters without a note |

Rows with one callsign (any case) are **merged**: DMR IDs joined; the
first non-blank name, place, NXDN ID and P25 ID kept, and a later row
that disagrees is reported (`differs from earlier row`), never silently
chosen. The written file has one row a station, sorted by callsign. An
ID held by two callsigns is reported at build (`ID on two callsigns`);
both are kept.

## How a channel sets each mode

| MODE | CODE | DEST | RXGROUP | Other columns | The radio sets (SET > DV Modes, docs/MANUAL.md) |
|---|---|---|---|---|---|
| FM, NFM | blank | blank | - | TXTONE, RXTONE | FM (NFM: 12.5 kHz), CTCSS/DCS encode and squelch |
| AM, USB, LSB, CW, RTTY, WFM | blank | blank | - | - | the mode; WFM is receive-only |
| DMR | `cc/slot`: colour code 0..15, slot 1 or 2 (`1/2`; `3` means 3/1); default `1/1` | talk group / private / all from DESTINATIONS, or a TG number | an RX group list (DMR members) | - | DMR CC, TS, TX TG (group, private or all call); receive filter from the list |
| DV (D-STAR) | blank | UR: `CQCQCQ`, a call, or a DV reflector from DESTINATIONS (for the radio to link: UR = reflector + module + `L`) | - | RPT1, RPT2 | DV, UR/RPT1/RPT2; simplex when RPT1 is blank |
| YSF | `tx` or `tx/rx`: DG-ID 0..99 sent / listened for (0 listens for all); default `0` | a YSF/FCS room from DESTINATIONS (for the hotspot) or blank | - | - | YSF DG-ID TX and RX |
| P25 | NAC, 3 hex digits; default `293` | a P25 talk group / private / reflector, or a TG number | P25 members | - | P25 NAC, TX TG |
| NXDN, NXDN-N | RAN 0..63; default `0` | an NXDN talk group, or a TG number 1..65535 | NXDN members | - | NXDN RAN, TX group |
| M17 | CAN 0..15; default `0` | an M17 reflector + module from DESTINATIONS, or a call (`@ALL`) | - | - | M17 CAN, destination |

A destination of another mode than the channel's is refused (`destination`).

## Limits

| What | Limit | Note |
|---|---|---|
| Channels | 10,000 | numbers 1..10000 |
| Destinations | 20,000 | |
| RX group lists | 250 | 32 members each |
| Zones | 250 | 250 channels each |
| People | 500,000 stations | 8 DMR IDs each |
| Sites | as many as channels with a SITE | |
| Names | 16 | channels, destinations, groups, zones |
| Comment | 24 | |

These are the format's limits; a PC or the browser holds the book in
memory while building (500,000 people need about 65 MB). The radio never
holds the book: it reads the compiled file a block at a time.

## Problems

Every row the loader or an importer does not keep is reported with its
file, line (from 1, the line the row starts on) and a reason; nothing is
dropped silently. The numbers are the C interface's `SBX_CP_WHY_*` and
the builder's.

| Code | Text | Meaning |
|---|---|---|
| 1 | header | a required column is missing, or the file is not of the kind expected |
| 2 | bad CSV | an unclosed quote, more than 128 fields, a record over 16 KB |
| 3 | channel number | CH not 1..10000 |
| 4 | channel again | CH used before (the first row counts) |
| 5 | name | name over 16 or not printable |
| 6 | mode | a mode the radio cannot use |
| 7 | RX frequency | RX missing or not a frequency |
| 8 | not receivable | the receiver does not tune it |
| 9 | TX | TX not blank, OFF, an offset or a frequency |
| 10 | code | CODE wrong for the mode |
| 11 | destination | DEST wrong for the mode, unknown, or of another mode |
| 12 | RX group | unknown, of another mode, or on a mode without |
| 13 | repeater call | RPT1/RPT2 bad, not DV, or RPT2 without RPT1 |
| 14 | tone | not a CTCSS tone / DCS code, or not FM |
| 15 | skip | not Y or N |
| 16 | position | bad, or only one of LAT/LON |
| 17 | comment | over 24 or not printable |
| 18 | no room | a limit reached |
| 19-23 | destination name / again / mode / ID / type | DESTINATIONS rules above |
| 24-27 | group name / unknown destination / group mode / group full | RXGROUPS rules |
| 28-30 | zone name / unknown channel / zone full | ZONES rules |
| 31, 32 | callsign / station ID | PEOPLE rules (an ID out of range, more than 8 DMR IDs) |
| 33 | network or host | DESTINATIONS NETWORK/MODULE/HOST/PORT wrong for the mode |
| 34 | site | SITE not a callsign |
| 40 | text cut | (kept) an import's name or comment was cut |
| 41 | value dropped | (kept) a value the code plug has no place for (an AnyTone receive group list, a CHIRP priority skip, a tone on a digital channel) |
| 42 | destination dropped | (kept) an import's contact could not be found or made |
| 43 | merged | (kept, into the channel or destination named in the report) the same channel or destination was already in |
| 44 | differs from earlier row | (kept) a PEOPLE row disagrees with an earlier row of that callsign |
| 45 | ID on two callsigns | (kept) reported at build |
| 50 | RX only: TX off | TX is OFF |
| 51 | RX only: mode | WFM |
| 52 | RX only: RX outside band plan | |
| 53 | RX only: TX outside band plan | |

## Importers and merging

All importers add to one book, so a user can drop an AnyTone export, an
Icom repeater list and a CHIRP file and get one code plug. Every importer
goes through the same checks as our own files (`Book::check_channel`):
nothing an importer makes can skip a rule. Headers are matched loosely
(any case, blanks and punctuation ignored) with each program's aliases;
the delimiter (`,` `;` tab) is found from the header line; `None`,
`Off`, `-`, `N/A` count as blank; numbers with a decimal comma are read
in `;` files. Imported channels take the lowest free numbers in file
order (CHIRP keeps its Location when free).

**Merging.** A channel that is the same radio channel as one already in
(mode, bandwidth, RX, TX, code, destination, RPT1/RPT2, tones; and the
same SITE if both have one) is merged into it when it has the same name
or either is at a known site: a site or position the kept channel lacked
is taken, and the report says `merged` with the kept channel's number.
A destination with the same name, mode, type and ID is merged likewise.
People merge on callsign (above). Two channels that differ in anything
the radio uses are never merged.

| Source | Status | Files | Notes |
|---|---|---|---|
| ShackBox CSV | done | the five files | the reference |
| AnyTone AT-D878UV / D578UV / D868UV CPS | done | Channel.CSV, TalkGroups.CSV, Zone.CSV, DigitalContactList.CSV (Tool > Export > Export All) | "A-Analog"/"D-Digital"/"A+D TX A"/"D+A TX D"; Color Code or RX Color Code; Slot; Contact + Call Type + TG/DMR ID (a contact named on a channel but missing from TalkGroups is made from those columns); PTT Prohibit On = TX OFF; 12.5K = NFM; zone members split on `|` and matched by name and RX frequency. **Not read:** ReceiveGroupCallList.CSV (its columns are not publicly documented), so a channel's Receive Group List is noted `value dropped` |
| OpenGD77 / Radioddity GD-77 CSV | done | Channels.csv, Contacts.csv, TG_Lists.csv, Zones.csv | `,` or `;` with decimal commas; Analogue/Digital; Colour Code, Timeslot, Contact, TG List; Rx Only Yes = TX OFF; RX/TX Tone `67.0`/`D023N`; Lat/Long (0,0 = none) |
| Icom D-STAR repeater list (CS-705, CS-9700, CS-52, RepeaterBook's export) | done | the repeater list CSV | each row a channel at the site of the repeater call: DV (RPT1 the repeater, RPT2 the gateway, UR CQCQCQ) or FM with its tone; DUP+/DUP- and offset; USE(FROM) NO = skip; position; group = zone. The UTC offset is not kept |
| CHIRP generic CSV | done | the CSV | through `crates/chirp` (its rules for every column), plus URCALL/RPT1CALL/RPT2CALL for DV; a tone on a non-FM channel and a P skip are `value dropped`; Power never |
| RadioID.net user CSV (DMR or NXDN) | done | user.csv / nxdn.csv as downloaded | RADIO_ID, CALLSIGN, FIRST_NAME + LAST_NAME, CITY, STATE, COUNTRY; the plain ID column is read as DMR or NXDN by the file chosen. **Never fetched or bundled** (see terms) |
| DMR contact lists (TYT/Retevis MD-380 family contacts, any Name/ID/Type list) | done (contacts only) | contacts CSV | Name/Contact Name, Radio ID/ID/Call_ID, Call Type/Call_Type/ID Type/Type |
| DVRef host lists (YSF, P25, NXDN reflectors) | done | `YSFHosts.txt`, `P25Hosts.txt`, `NXDNHosts.txt` | `crates/codeplug/src/dvref.rs` runs `crates/dvdir`'s host-file line parsers and turns each reflector into a DESTINATIONS row: a YSF reflector (its ID, host, port), a P25 or NXDN reflector (REFLECTOR type, number, host, port). D-STAR (XRF/REF/DCS) and M17 reflectors need a module letter the host files do not carry, so the operator adds those by hand; DMR masters and XLX servers are networks, not talk targets, so they are not destinations |
| Icom memory CSV (CS-705 "Memory CH", the IC-705's own `Csv\MemoryCh` export) | done | the memory-channel CSV | each row a channel in file order (the group-relative CH No is not used); Dup OFF/DUP+/DUP- with Offset, or Split ON = transmit on Frequency(2); Mode FM/FM-N (narrow)/AM/USB/LSB/CW/RTTY/DV; TONE OFF/TONE (Repeater Tone, TX CTCSS)/TSQL (TSQL Frequency both ways)/DTCS (DTCS Code + Polarity); DV keeps Your/RPT1/RPT2 Call Sign; group = zone; `;` + decimal comma handled. `crates/codeplug/src/icommem.rs`; the split channel's own `(2)` tone settings are `value dropped` |
| Yaesu ADMS (FT-5D, FTM-300, FT3D, FTM-6000, ...) | skipped for now | | RepeaterBook's wiki publishes per-model ADMS field pages, but there is no single ADMS format: each version (ADMS-7..17, FTM-6000) has its own, often column-position-based, layout with model-specific C4FM fields, and no real ADMS file was available to test against. Deferred, not shipped untested (docs/cloud/codeplug-export.md) |
| TYT/Retevis MD-380, Baofeng DM-1701, Ailunce HD1, Connect Systems channel files | skipped | | their CPS write binary code plugs; the only readers found are GPL programs, which ShackBox does not read |
| qdmr YAML | skipped | | GPL program; its format is defined by its source |

**Export** (ShackBox to a vendor's files). `chirpcsv::write` (JS
`writeChirp`) writes a CHIRP generic CSV: the columns [`import`] reads
(Location, Name, Frequency, Duplex, Offset, the five tone columns +
CrossMode, Mode, Skip, Comment, URCALL/RPT1CALL/RPT2CALL), the reverse of
the CHIRP importer, so a round trip through this crate keeps every field.
The digital-voice network modes (DMR, YSF, P25, NXDN, M17) have no CHIRP
representation and are left out; analog and D-STAR channels are written.

`anytone::write_channels` / `write_talkgroups` / `write_zones` (JS
`anytoneChannels` / `anytoneTalkgroups` / `anytoneZones`) write AnyTone
CPS files: Channel.CSV (the documented columns: name, RX/TX frequency,
A-Analog/D-Digital, band width, the CTCSS/DCS decode and encode tones,
Contact + Call Type + TG/DMR ID, Color Code, Slot, PTT Prohibit = TX
OFF), TalkGroups.CSV (the DMR talk groups and private/all contacts) and
Zone.CSV (members and RX frequencies joined with `|`). AnyTone holds
analog FM and DMR, so the D-STAR/YSF/P25/NXDN/M17 channels are left out
(CHIRP export carries the D-STAR ones); the receive group list is written
`None` (AnyTone keeps it in a file this crate does not read). A round trip
through our own AnyTone importer keeps every field.

`gd77::write_channels` / `write_contacts` / `write_tg_lists` /
`write_zones` (JS `gd77Channels` / `gd77Contacts` / `gd77TgLists` /
`gd77Zones`) write OpenGD77 / Radioddity GD-77 CPS files: Channels.csv
(channel number, name, Analogue/Digital, RX/TX frequency, bandwidth
12.5/25, Colour Code, Timeslot, Contact, TG List, RX/TX tone, Rx Only =
TX OFF, latitude/longitude), Contacts.csv (the DMR group/private/all
contacts), TG_Lists.csv (one RX group a row, its DMR members as
Contact1..N) and Zones.csv (one zone a row, its GD-77 channels as
Channel1..N). OpenGD77 holds analog FM/NFM and DMR, so the other modes are
left out. A round trip through our own OpenGD77 importer keeps every
field.

`icom::write` (JS `icomWrite`) writes an Icom D-STAR repeater-list CSV
(CS-705 / CS-9700 style): each analog FM/NFM and D-STAR channel becomes a
repeater entry (group = the first zone that holds it, name, sub name =
comment, call sign = the D-STAR access repeater RPT1 or the FM site,
gateway = RPT2, frequency, DUP+/DUP- and offset from the transmit
frequency, Mode FM/FM-N/DV, a CTCSS TONE/TSQL tone, USE(FROM) NO for a
skipped or receive-only channel, position). The DMR/YSF/P25/NXDN/M17
channels are left out; a D-STAR reflector link has no place in a repeater
row and becomes CQCQCQ; a DCS tone and a receive-only (TX OFF) state have
no place either. A round trip through our own Icom importer refuses
nothing. The Icom **memory** CSV export is not built (only the repeater
list).

`export::report` (JS `exportReport`) writes a plain report of what each of
the four targets (AnyTone, OpenGD77, CHIRP, Icom) leaves out: a line for
every channel whose mode the target cannot hold, and for every field it
cannot keep on a channel it does hold (a DMR talk group with no named
contact for AnyTone/OpenGD77; a receive-only state, a DCS tone or a
reflector link for the Icom repeater list). It is for the operator, not a
file any radio reads; the builder offers it as `export-report.txt`.

Not built: a **Yaesu ADMS** export or import. RepeaterBook's wiki does
publish ADMS import/export field pages, but there is no one "ADMS format":
each version (ADMS-7 through ADMS-17, and the FTM-6000's own CSV) uses a
different, often column-position-based layout with model-specific C4FM
fields, and no real ADMS file was available to test an importer against.
It is deferred rather than shipped untested; see
`docs/cloud/codeplug-export.md`.

## The card file CODEPLUG.BIN

`\SHACKBOX\CONFIG\CODEPLUG.BIN`, compiled from a book by
`codeplug::compile::compile` (Rust) and `web/codeplug.js` (the builder),
which write the same bytes: `web/test/codeplug.test.js` checks the
builder's file against the Rust goldens byte for byte.

- 512-byte blocks. Block 0 is the header. Little-endian except keys.
- Header: `SBCP` (4), version u16 = 1, block size u16 = 512, total blocks
  u32, CRC-32 u32 at offset 12 (IEEE, as zip, over the whole file with
  this field zero); at offset 32 the section table, 16 bytes an entry:
  first block u32, records u32, record size u16, key length u16, index
  levels u8, (pad), records a block u16.
- Ten sections in order, each fixed-size records packed into blocks (a
  record never crosses a block; the rest is zero), then its index.
- A section with a key is sorted by its key (the record's first bytes,
  big-endian so keys compare as bytes) and has a static B-tree index
  when it has more than one data block: level 1 holds the first key of
  every data block, level 2 the first key of every level-1 block, up to
  one root block; stored root first right after the data.

| # | Section | Record | Key | Sorted by | Layout (offsets) |
|---|---|---|---|---|---|
| 0 | channels | 128 | 2 | channel number | ch u16 BE @0, mode @2, flags @3 (1 narrow, 2 skip, 4 position, 8 TX off), rx Hz u32 @4, tx Hz @8 (0 off), code a @12 (DMR cc, YSF tx, NXDN RAN, M17 CAN), code b @13 (DMR slot, YSF rx), NAC u16 @14, dest kind @16 (0 none, 1 group, 2 private, 3 all, 4 reflector, 5 call), RX group @17 (0xFF none), module @18, dest ID u32 @20, dest text[16] @24 (its name, or the UR/M17 call), RPT1[8] @40, RPT2[8] @48, TX squelch @56 and RX squelch @60 (kind 0 none/1 tone/2 DCS, inverted, value u16: tone in 0.1 Hz or DCS code), lat, lon i32 millionths @64/@68, name[16] @72, comment[24] @88, site[10] @112, destination index u16 @122 |
| 1 | zones | 24 | - | file order | name[16], first member u32 @16, count u16 @20 |
| 2 | zone members | 2 | - | zone, then order | channel number u16 |
| 3 | RX groups | 148 | - | file order | name[16], mode @16, count @17, members u32 @20.. (kind << 24 \| ID) |
| 4 | destinations | 64 | 6 | mode, kind, ID | mode @0, kind @1, ID u32 BE @2, module @6, name[16] @8, network[8] @24, host[30] @32, port u16 @62 |
| 5 | people | 96 | 10 | callsign | call[10] @0, DMR ID count @10, first two DMR IDs u32 @12/@16, NXDN @20, P25 @24, name[24] @28, city[16] @52, state[12] @68, country[16] @80 |
| 6 | IDs | 8 | 4 | kind, ID | kind @0 (1 DMR, 2 NXDN, 3 P25), ID u24 BE @1, person record u32 BE @4: every ID of every station |
| 7 | sites | 32 | 10 | callsign | call[10], lat @12, lon @16, first u32 @20, count u16 @24, has position @26 |
| 8 | site channels | 2 | - | site, channel | channel number u16 |
| 9 | near | 16 | 6 | 1-degree cell, channel | cell u32 BE @0 ((floor lat + 90) x 360 + floor lon + 180), ch u16 BE @4, lat @6, lon @10 |

Texts are zero-padded, not terminated when full.

**Sizes and reads, measured** (`cargo test -p codeplug --release scale
-- --nocapture`, 10,000 DMR channels with positions and sites, every
lookup from a cold block cache):

| People | File | By DMR/NXDN/P25 ID | By callsign | Channel by number | Nearest repeaters (3 x 3 degrees) |
|---|---|---|---|---|---|
| 100,000 | 13.2 MB | 4 reads | 4 reads | 3 reads | 43 reads |
| 300,000 | 36.0 MB | 4 | 4 | 3 | 43 |
| 500,000 | 58.9 MB | 4 | 4 | 3 | 43 |

An ID lookup is the ID index (two levels and a data block) and the
station's record; a callsign is three index levels and a data block. The
worst case adds one read when an answer starts a block after a shared
key.

**Refusal.** The reader refuses a file that is not `SBCP` (`not a code
plug file`), of a newer version (`code plug from a newer builder`), whose
section table does not add up to the file (`code plug damaged (sizes)`),
that cannot be read (`card read error`), or whose CRC is wrong (`code
plug damaged (CRC)`; checked once after the file changes, since it reads
every block).

## The builder

`web/codeplug.html` (no inline script, nothing fetched or uploaded, so it
runs under the site's strict CSP and offline once loaded) with
`web/codeplug.js`, the crate's rules in plain JavaScript:

1. Drop files. Each is recognised by its header line (and its name where
   a header could be two things): our five files; AnyTone Channel,
   TalkGroups, Zone and DigitalContactList; OpenGD77 Channels, Contacts,
   TG_Lists, Zones; an Icom repeater list; a CHIRP CSV; a RadioID-style
   DMR ID list (an NXDN list when its file name says `nxdn`); a DMR
   contact list. Anything else is listed as not recognised and left out.
2. Build: our own files load first, then the vendor exports, the
   repeater lists, CHIRP and the ID lists, all into one book; then the
   people merge and the shared-ID check.
3. The report: counts; refused rows (source file, kind, line, reason);
   what was changed or merged into which channel or destination;
   receive-only channels. Save CODEPLUG.BIN and the five CSV files.

`node web/test/codeplug.test.js` runs the JavaScript on the crate's
fixtures and compares the problems, the CSV and the card file with the
Rust goldens byte for byte.

## C interface

`include/shackbox_codeplug.h` (`crates/shackbox-ffi/src/codeplug_if.rs`),
integers and pointers only. The caller gives a work area of
`sbx_cp_size()` bytes (any alignment) and a block reader
`int read(void *ctx, uint32_t block, uint8_t *buf)` that copies 512
bytes of CODEPLUG.BIN and returns 1; nothing is allocated.

- `sbx_cp_open` checks the header (refusals `SBX_CP_BAD_READ`, `_MAGIC`,
  `_VERSION`, `_GEOMETRY`); `sbx_cp_verify` reads every block once and
  checks the CRC (`_CRC`). `sbx_cp_bad_text` gives the screen text.
- Lookups (1 found, 0 not, negative on a fault): `sbx_cp_channel` (by
  number), `sbx_cp_channel_at`, `sbx_cp_zone` + `sbx_cp_zone_channel`,
  `sbx_cp_dest` (mode, kind, ID: the name of a heard talk group),
  `sbx_cp_person_by_id` (DMR, NXDN or P25 ID), `sbx_cp_person_by_call`,
  `sbx_cp_people_by_call` (prefix, paged by `skip`), `sbx_cp_site` +
  `sbx_cp_site_channel`, `sbx_cp_near` (nearest channels with a
  position). `sbx_cp_reads` counts blocks read.

`crates/shackbox-ffi/c/test_codeplug.c` opens the Rust golden card file
through a callback and checks each lookup and each refusal.

## On the radio

Built on branch `codeplug-radio` (beta.4; the radio test steps are in
docs/BETA4_RADIO_TESTS.md):

- **RAM:** the reader (`app/cp_card.c`) is one 512-byte block, the
  section table and a few counters, about 1.3 KB of its own (.bss), one
  instance, plus one record copy on the stack. No allocation. People
  lookups at a key-up or a heard header are a handful of reads, in the
  remote task (which owns the card).
- **Pages:** MENU > DIGITAL > CODE PLUG (`app/cp_ui.c`, its lists read
  in the remote task by `app/cp_list.c`): zones, then channels; a site
  view listing its modes; a callsign search (prefix list, paged by
  `skip`); "nearest" from GPS (the near section; GPS off or no fix
  said). The "caller" line on the DV receive screen (`app/cp_call.c`:
  callsign, name, place from the people section; code plug destinations
  name a heard talk group).
- **Picking a channel** (`app/cp_tune.c`) sets the radio through its own
  setters only: frequency and mode, FM tone / TSQL / DCS, the DV codes
  and destination, D-STAR's UR, RPT1, RPT2. The shift is the channel's own
  (`tx_guard_cp_channel`, read by `drivers/duplex.c`): the pick turns the
  operator's DUP, SPLIT and dTX off and changes none of their offsets or
  frequencies. On the channel a key-up goes out as the channel says or not
  at all, whatever the source: on its TX frequency, in its mode in FM and
  the DV modes, with its tone or DCS code and its width (FM), its DV codes
  and destination, its UR, RPT1 and RPT2 (D-STAR). The radio's tone, codes
  and route are the last pick's, so back on an earlier channel by the dial
  a key-up is refused when they differ: pick the channel again. SIMPLEX
  chosen by hand on a channel with a shift is refused too, not overridden.
- **Receive only:** a channel with its TX off, with a TX in another band,
  with a part the radio cannot send (a tone it does not have, or one to
  listen for and none to send; a DV code or destination; the slot of a DMR
  repeater; D-STAR's route; a D-STAR repeater whose input is on another
  frequency, until D-STAR duplex is bench-checked, `app/dr.h`; FM narrow),
  or in a DV mode still bench-locked
  (it would send the fixed codes). tx_guard refuses every key-up there
  (`TXG_CP_RX_ONLY`), as wide as the mode, whatever tunes the radio there
  and whatever is picked after it, after a restart and in the apps, until
  the operator touches the page's UNLOCK twice, by hand on the radio's own
  screen. Each receive-only channel is its own entry (512 of them), never
  made one with another, so UNLOCK frees the one it names and no other; a
  full list takes no more picks until one is let go. No
  pick while the radio transmits or is about to; a pick the radio does not
  carry out puts back what it had set (not what the operator changed
  meanwhile), and nothing keys until it has.
- **Kept on the card** (`app/cp_state.c`): the receive-only channels and the
  last 512 TX-on channels in `\IC-705\CPLOCKS.BIN`, with a CRC-32, written
  as soon as they change and tried again until the card takes it. Past
  512 the oldest channel's shift and tone are no longer known: key-ups
  within 2.5 kHz of it are refused (not at all for a plain simplex one)
  until it is picked again or let go with UNLOCK there. That file damaged,
  missing when the settings say there was one (byte 932), or older than the
  last change (its number, settings bytes 928..931): every key-up is
  refused, the main screen says so until UNLOCK; the entries the file has
  stay after it. A write the card refuses: the screen says NOT SAVED until
  it is there, and a restart before that refuses every key-up. Only when
  the card refuses the settings files too can a restart not know of it:
  Transmit is OFF at every start. An app from before this (nothing in its
  header at byte 112) is started with Transmit OFF while there are any.
- **Lookup order for a heard station:** the code plug's own
  destinations (a private contact), then the people section, then the
  talker alias / D-STAR / YSF / M17 callsign sent over the air.
- **IDS.BIN:** CODEPLUG.BIN's people section **supersedes** IDS.BIN
  (`crates/ids`) when it is on the card: it holds every IDS.BIN field
  plus NXDN and P25 IDs, several DMR IDs a station and a callsign index,
  which IDS.BIN has not. Without a CODEPLUG.BIN (or with one that has no
  people) the radio keeps using IDS.BIN as now, so nobody has to rebuild.
- **DVDIR.BIN** (`crates/dvdir`) stays the hotspot's network directory
  (every reflector and master, for browsing). Code plug destinations are
  the user's own chosen ones, with hosts where the hotspot needs them.
- **tx_guard** still decides every key-up: the code plug can only narrow
  what may be sent (the receive-only refusal above), never widen it.

## Data sources and their terms

- **RadioID.net user lists** (DMR, NXDN): may not be redistributed. The
  builder imports a file the user downloaded themselves; ShackBox never
  fetches it and the repo never contains it. The compiled CODEPLUG.BIN
  stays on the user's card.
- **RepeaterBook**: its API needs the user's own token; the builder does
  not call it. An Icom/CHIRP export the user made from RepeaterBook
  imports as above.
- **DVRef** reflector lists: CC BY 4.0; may ship with credit (as
  `crates/dvdir` does).
- Vendor CPS exports are the user's own files.

## Manual chapter (draft)

*For docs/MANUAL.md once reviewed. Not yet in the manual.*

### Code plug

A code plug is your list of channels for every mode: analog repeaters,
D-STAR, DMR, YSF, P25, NXDN and M17, with zones, talk groups, reflectors
and a callsign database, in one place.

**Make one.** Open the code plug builder on the ShackBox web site
(`codeplug.html`; it works offline once loaded and nothing you drop on
it leaves your computer).

1. Drop your files on the page: your radio programmer's export (AnyTone:
   Tool > Export > Export All, then drop the CSV files; OpenGD77: export
   the CSV files; Icom: the repeater list CSV; CHIRP: File > Export to
   CSV), your own ShackBox CSV files, and if you like a callsign list you
   downloaded from RadioID.net. Drop more than one radio's files to merge
   them.
2. Read the report: how many channels, destinations, zones and stations
   came across, which rows were refused and why (file and line), which
   were merged, and which channels are receive-only.
3. Press **Save card file** for `CODEPLUG.BIN`, and **Save CSV** if you
   want the five spreadsheet files to edit.
4. Copy `CODEPLUG.BIN` to `\SHACKBOX\CONFIG\` on the SD card (the CSV
   files go in `\SHACKBOX\CONFIG\CODEPLUG\` if you keep them there).

**Edit by hand.** The five files open in any spreadsheet. Keep the header
row; leave a cell blank for the default. Open them in the builder again
to check them and make the card file.

**Receive-only.** A channel outside your band plan, with TX `OFF`, or in
WFM is marked receive-only in the report. The radio's transmit guard
checks every channel again when you key up, whatever the code plug says.

**On the radio** (coming): MEMORY > CODE PLUG lists zones and channels;
a site shows all its modes; the DV screens show the caller's name from
the code plug's callsign database (it replaces IDS.BIN when present).
