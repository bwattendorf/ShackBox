# Awards and log sync

Status: library (`crates/awards`, C interface `shackbox_awards.h` and
`shackbox_logsync.h`) and the PC companion (`tools/shackbox-sync`, see
section 5.1 and `docs/cloud/logsync-pc.md`), tested on a PC against a
simulated radio. Nothing here is in the firmware yet and nothing has run
on a radio.

## 1. The prefix table (user-supplied)

Callsign to DXCC entity, zones and continent needs a table of prefixes.
Two things ship, one is the operator's card file:

- **Shipped:** the DXCC entity list itself (`crates/awards/src/entities.rs`):
  every ADIF DXCC code with its name and whether it is deleted, from the
  ADIF 3.1.8 enumeration (340 current, 62 deleted). Counts, the "still
  needed" list and entity names work without any file.
- **Card file, either format:** the prefixes. (a) AD1C's Country Files
  `cty.csv` (country-files.com), read as it is by `load_cty_csv`
  (`sbx_awards_cty_load`). Its licence is **MIT** (the site's Copyright
  page and the zip's `copyright.txt`, checked 2026-12-21), so it may also
  ship on the card as long as `copyright.txt` goes with it: Bruce decides.
  Loading it without the whole-call (`=CALL`) entries halves the index
  (CTY-3639: 346 lines, 8920 keys with whole calls, 4819 without; 12 bytes
  a key and 16 an entity on the ARM, about 112 kB or 63 kB, plus the
  108 kB text). (b) Our own text format below, for a hand-made table.

`cty.csv` lines: primary prefix (a leading `*` marks a WAE-only entry,
which carries its DXCC parent's code, e.g. African Italy under Italy),
name, ADIF code, continent, CQ, ITU, latitude, longitude, time offset, then
the prefixes and calls separated by spaces and ended by `;`. `=CALL` is a
whole call, `(n)` a CQ zone, `[n]` an ITU zone; `<lat/lon>`, `{cont}` and
`~offset~` are read past (a continent change on one prefix is not kept).
Our own format, one item per line (UTF-8 or ASCII):

```
# comment
E <dxcc> <cont> <cq> <itu> <name ...>
P <prefix>[@cq[,itu]] ...
C <call>[@cq[,itu]] ...
```

- `E` starts an entity: ADIF DXCC code (0 for a place that is not a DXCC
  entity), continent (`NA SA EU AF OC AS AN`), CQ zone 1-40, ITU zone 1-90,
  then the name (the rest of the line).
- `P` lists prefixes of the entity above; a call matches the longest
  prefix it starts with.
- `C` lists whole calls of the entity above; a whole call beats every
  prefix.
- `@cq,itu` gives a zone that differs from the entity's (`W6@3,6`; `@3`
  changes only the CQ zone).
- Case does not matter. Blank lines and `#` lines are ignored; CR LF is
  fine. If a prefix or call appears twice, the first in the file wins.
- Errors are reported with the line number and kind (unknown line, bad
  entity line, prefix before any entity, bad prefix, too many).

The firmware sizes the index with `sbx_awards_table_size` (16 bytes per
entity and 12 per prefix or call on the ARM; the text stays in its own
buffer).

How a call is read (`crates/awards/src/call.rs`):

| Call | Looked up by |
|---|---|
| `W1XYZ`, `W1XYZ/P`, `/M`, `/QRP`, `/QRPP`, `/A`, `/B`, `/LH`, `/R` | `W1XYZ` (the suffix says how, not where) |
| `VE3/W1XYZ`, `W1XYZ/KH6` | the shorter part (`VE3`, `KH6`); equal lengths: the first part |
| `W1XYZ/6` | the call-area digit replaced: `W6` |
| `W1XYZ/MM`, `/AM` | no entity (maritime or aeronautical mobile) |
| whole-call entry | the call as given; the home call's entry only when used from home |

A call is refused if it is shorter than 3 or longer than 20 characters,
has anything but letters, digits and `/`, a misplaced `/`, a home call
without both a letter and a digit, or more than two parts after the "how"
suffixes are dropped.

## 2. Award rules applied

A programmer's reading of each award's public rules, for showing
progress. Check each award's current rules before an application.

| Award | Counts | Confirmed (default) | Goal | Source |
|---|---|---|---|---|
| DXCC | ADIF `DXCC`, else the table; entity 0 never counts. Mixed, CW, phone, data and each band. `dxcc_current` counts only current entities of the shipped ADIF list (the award's total); `dxcc_deleted` the deleted ones apart; a code the list lacks counts only in the raw `count`. A deleted entity's contact is credited as logged: ADIF carries no deletion date, so whether it was made before the deletion is not checked | card or LoTW | 100 current | ARRL DXCC rules (card and LoTW are the ARRL's two confirmation routes) |
| WAS | `STATE` on contacts with entities 291 (USA), 6 (Alaska), 110 (Hawaii); the 50 state codes | card or LoTW | 50 | ARRL WAS rules (Nov 2022): cards or LoTW, no repeaters or relays |
| WAZ | `CQZ`, else the table | card or LoTW (settable) | 40 | CQ WAZ; which confirmations CQ accepts was not checked: set it |
| VUCC | 4-character grid of `GRIDSQUARE`, or every grid of `VUCC_GRIDS`, on 6 m and up; satellite its own slot | card or LoTW | 100 on 6 m, 2 m, satellite; 50 on 1.25 m and 70 cm; 25 on 33 and 23 cm; 10 on 13 cm; 5 above | ARRL VUCC rules (March 2023) |
| IOTA | `IOTA` (`CC-nnn`), overall only | card or LoTW (settable) | 100 | ADIF IOTA field format; IOTA's own confirmation rules not modelled |
| POTA hunter | each park of `POTA_REF` (or `SIG=POTA` + `SIG_INFO`), `@location` dropped | none (no confirmations in POTA) | none | ADIF POTA_REF format |
| POTA activator | per park and UTC day, each (call, band, kind of mode) once; 10 = valid; a two-fer counts for each park | none | 10 per activation | POTA activator rule as already used by the logbook crate |
| SOTA chaser | each `SOTA_REF` | none | none (points need summit values, not in ADIF) | ADIF SOTA_REF format |
| SOTA activator | per summit and UTC day, 4 different stations (portable forms of one call are one station) | none | 4 per activation | SOTA's 4-contact rule |

For every award, a contact through a repeater, the internet, EchoLink or
IRLP (`PROP_MODE` RPT, INTERNET, ECH, IRL) counts for nothing. eQSL can be
accepted per award (`set_accept`); it is off by default because the ARRL
awards do not take it. A tracker's lists have fixed sizes; anything that
does not fit is counted in `overflow` rather than lost silently.

## 3. Log sync to services

Pure functions build each request body; the firmware's network code (not
written) sends it. Passwords and keys are passed in for the one call and
never stored, logged or put in tests; `redact` masks them before a body is
shown or logged. Uploads must never run unless the operator turned sync on.

| Service | What the library builds | Facts used (source) | Not done |
|---|---|---|---|
| ARRL LoTW | ADIF for TQSL (`export_tqsl`, `sbx_logsync_export_tqsl`: CALL, QSO_DATE, TIME_ON, BAND, FREQ, MODE/SUBMODE per ADIF 3.1.8, PROP_MODE, SAT_NAME, STATION_CALLSIGN; contacts TQSL could not sign are left out and counted); the report query string; reading the report; matching (call, band, kind of mode, 30 minutes) and marking contacts confirmed, filling empty DXCC/zones/state/IOTA/grid | `lotwreport.adi` parameters and report fields, "Developer Information: Querying LoTW" (lotw.arrl.org) | **signing and upload**: LoTW takes only `.tq8` files that TQSL signs with the operator's certificate. The radio (or the PC companion) hands the ADIF above to the operator's own TQSL on the PC; nothing here signs or pretends to |
| Club Log | real-time upload body (`email`, application `password`, `callsign`, one-record `adif`, `api`); reply meaning (200 ok/duplicate/modified, 400 rejected, 403 stop, 500 retry) | Club Log help desk "How To Upload QSOs In Real-Time" and "API Keys" | the API key: Club Log issues one per program on request and asks that it never be published (so it cannot live in this public repo); bulk upload (`putlogs.php`) |
| QRZ Logbook | `KEY`, `ACTION=INSERT`, `ADIF`, optional `OPTION=REPLACE`; reply parsing (`RESULT`, `LOGID`/`LOGIDS`, `REASON`); the User-Agent `ShackBox/<version>` | QRZ Logbook API page (logbook.qrz.com/api): insert needs a subscription; an identifying User-Agent is required | fetch/status actions |
| eQSL | `ADIFData` with `EQSL_USER`/`EQSL_PSWD` in an ADIF header then the record, posted to eQSL's ImportADIF interface | eQSL's own "ImportADIF.txt" developer page (eqsl.cc) describes the ADIFData upload and the `EQSL_USER`/`EQSL_PSWD` header fields | reply parsing (the ImportADIF text/HTML result); check the live endpoint before use |
| HRDLog, HamQTH, POTA, SOTA | nothing | POTA publishes no API terms; SOTA requires prior approval for AI-written software (see the POTA/SOTA item in CLAUDE.md) | all |

Confirmations from any ADIF download (a Club Log or QRZ Logbook export,
another logger's file, a saved LoTW report): `sync::confirm::apply` /
`sbx_logsync_confirm_read`. Each record's `QSL_RCVD`, `LOTW_QSL_RCVD`
and `EQSL_QSL_RCVD` (Y or V) say how it was confirmed; the caller says
which kinds it trusts from that source; a record matches the nearest log
contact with the same call, band and kind of mode within 30 minutes; bits
are only ever added. Club Log's and QRZ's exports carry whatever
confirmation fields the operator's own log gave them, so trust LoTW bits
from them only if that is what the operator wants (the default on the
radio should be: LoTW bits from a LoTW report only, card bits from any).

Each service's terms must be read again before any automated access.

## 4. Export since a sync marker

Every contact gets a number when it is logged (ADIF `APP_SHACKBOX_ID`,
increasing). The marker is the highest number the other side has
confirmed it stored. An export writes the contacts above the marker in
number order, whole records only, as many as fit, and reports the number
of the last one (`through`) and how many remain. The marker moves only on
the other side's acknowledgement, so a dropped link loses nothing and
sends nothing twice once acknowledged. Unnumbered contacts are never sent;
two contacts with one number, or (from the file) numbers out of order, are
errors.

## 5. PC companion protocol (draft 1)

The radio and a small program on the shack PC, over TCP on the home
network. Discovery (how the radio finds the PC) is not specified yet.

### Frames

```
"SBXS" | version 1 | kind | flags | seq (u32 BE) | length (u16 BE) | payload (<= 4096) | tag (16)
```

- `flags` bit 0 set: tag = first 16 bytes of HMAC-SHA-256(session key,
  everything before the tag). Clear: tag = first 16 bytes of SHA-256 of
  the same (a check only), allowed only for HELLO, PAIR, PAIRED, AUTH.
- Once a session is open, only authenticated frames are accepted, and each
  direction's `seq` must rise (a repeat is refused as a replay).
- Any error closes the connection.

| Kind | Dir | Payload |
|---|---|---|
| 1 HELLO | radio to PC | radio id (8), nonce (16), paired with this PC before (1) |
| 2 PAIR | PC to radio | PC id (8), nonce (16), proof (16) |
| 3 PAIRED | radio to PC | proof (16) |
| 4 AUTH | PC to radio | PC id (8), nonce (16), proof (16) |
| 5 AUTH_OK | radio to PC | none (authenticated) |
| 6 OFFER | radio to PC | first, last contact number, count above the PC's marker (3 x u32) |
| 7 REQUEST | PC to radio | send above this number (u32), at most this many ADIF bytes (u16) |
| 8 RECORDS | radio to PC | first, last number (2 x u32), ADIF records |
| 9 ACK | PC to radio | stored through this number (u32): the radio's marker moves |
| 10 CONFIRM | PC to radio | count (u8), then count x (number u32, QSL bits u8) |
| 11 DONE | either | none |
| 12 ERROR | either | code (u8) |

### Pairing and sessions

1. The operator turns sync on and starts pairing on the radio, which shows
   a one-time code; the operator types it into the PC program.
2. HELLO (radio nonce RN), PAIR with proof = HMAC(code, "SBX-PAIR" | RN |
   PN). The radio checks it; both derive the pairing key K = HMAC(code,
   "SBX-KEY" | radio id | PC id | RN | PN). PAIRED carries HMAC(K,
   "SBX-PAIRED" | PN), so the PC knows the radio has the same key. Both
   show the key's fingerprint.
3. Later sessions: HELLO, AUTH with HMAC(K, "SBX-AUTH" | RN | PN); the
   session key is HMAC(K, "SBX-SESSION" | RN | PN). The radio answers only
   PCs it has paired with.
4. Sync: OFFER, then REQUEST / RECORDS / ACK until RECORDS would be empty;
   the PC uploads (LoTW through the operator's TQSL, then the others) and
   sends CONFIRM for contacts confirmed since; DONE.

Known weakness: the code is short, so someone who records the pairing
exchange can find it by trying every code, and then the key. Pair on a
network you trust. A password-authenticated key exchange (so the code
cannot be tested offline) is the planned upgrade before release, and the
frames carry a version byte for it. Frames are authenticated, not
encrypted: contacts are not secret, but the network can read them.

### 5.1 The PC side as built (tools/shackbox-sync)

Choices the draft left open, made by the companion; the radio's code
must match them:

- The PC listens on TCP port 52706 (setting `port`); the radio connects.
  Discovery is still open: until it exists, the radio needs the PC's
  address.
- One connection pairs (HELLO, PAIR, PAIRED, then close) or syncs; a sync
  is a new connection.
- Frames before a session carry `seq` 0; in a session each side counts up
  from 1.
- The PC asks (REQUEST) while its marker is below the OFFER's last
  number; the radio answers RECORDS, or DONE when it has nothing above
  the number asked.
- The PC checks a RECORDS frame whole before storing any of it: whole
  ADIF records only, each with `APP_SHACKBOX_ID` inside the frame's
  first..last, a call and a date, numbers rising, nothing but white space
  after the last `<EOR>`, the last record's number equal to the frame's
  last. Anything else: ERROR 1 and the link is dropped. Records at or
  below the PC's marker (sent again) are skipped, not stored; three such
  frames in a row: ERROR 2 and drop.
- Each frame is written to the disk (flushed) before its ACK. If the PC
  stored a frame whose ACK never reached the radio, the next session
  sends one ACK with the PC's marker after the pull, so the radio catches
  up; the radio must take an ACK of any number up to its last contact.
- At the end the PC sends CONFIRM (255 pairs a frame at most), then DONE;
  the radio answers DONE, and only then does the PC count the
  confirmations delivered (otherwise they go again next time; applying
  one twice does nothing).

Not done: discovery, encryption, the radio's settings page,
storing K (it must be masked like the Wi-Fi password), award counts back to
the radio (CONFIRM carries confirmations only).
