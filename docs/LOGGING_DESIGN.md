# ShackBox logging, log services and "needed for an award": research and design

Written 2026-12-25. Code read: `origin/beta4` at `25f87263` (read only, with
`git show` and `git grep`; nothing was checked out, fetched or changed).
Every outside fact has its address and was read on 2026-12-25 unless it
says otherwise. Where a page could not be read today the text says **not
confirmed**, and section D lists all of those in one place.

"LOTA" in the request is taken to mean the ARRL's **Logbook of The World
(LoTW)**. Other "on the air" programmes with similar names (lighthouses:
ILLW and ARLHS; lakes, castles, bunkers and so on) were not researched one
by one. They need no code of their own: ADIF's `SIG` / `SIG_INFO` and
`MY_SIG` / `MY_SIG_INFO` fields carry any programme name and reference, and
the design below logs them and counts "new reference" for any of them.

Contents: A what exists; B the facts (B1 awards, B2 services, B3 ADIF,
B4 signing for LoTW on the radio, B5 loading the ham's certificate); C the
design; D not confirmed; E the
questions only the owner can answer.

---------------------------------------------------------------------------

## A. What exists on beta.4

### A.1 The short answer

There is **no logbook of the operator's own contacts** on the radio. Three
pages each keep their own contacts in their own file, one page keeps the
digital voice calls *received*, and the award, log-sync, DX cluster and
logbook libraries are built and tested on a PC but **nothing in the
firmware calls them**. No decode, spot or heard station is marked "needed"
anywhere, and nothing is uploaded anywhere.

### A.2 What runs in the firmware (code that is there; none of it has a "tried on a radio" note for logging)

| What | Where | What it does | Limits |
|---|---|---|---|
| POTA / SOTA page | `firmware/src/app/pota_card.h:5-33`, `pota_card.c:84-118`, `pota.h:11-24`, `pota_ui.c:85-100` | Logs activator and hunter contacts. One ADIF file per park per UTC day (`A<yymmdd><k>.ADI`), one per day for hunted contacts (`H<yymmdd>.ADI`), in `\SHACKBOX\LOGS\POTA`. Each contact is appended as it is logged. POTA's 10 count and dupe rule come from the library (`sbx_pota_*`, the only log library the firmware calls: `pota_card.c:93`). SOTA's 4 count is C code in `pota.c`. | Needs the GPS's UTC (`pota_ui.c:85`). Keeps 128 contacts in RAM while the page is open (`pota.h:40`). Not shared with any other page. Spot lists come only from a file on the card. |
| CONTEST page (Field Day and four general kinds) | `firmware/src/app/contest_card.h:1-22`, `contest_card.c:128-140`, `contest_ui.c:73-88`, `firmware/docs/CONTEST.md` | Append-only journal `\SHACKBOX\LOGS\CONTEST.TXT`, one checksummed line per change, read back when the page opens. Dupe check, score, rate. EXPORT writes Cabrillo 3.0 and ADIF. | 500 contacts. Refuses to log without GPS time. Its ADIF says version 3.1.4. Not shared with any other page. |
| FIELD DAY shared log | `firmware/src/app/fd_net.h:1-22` | Contacts shared between radios in the tent over UDP broadcast (`sbx_fdnet_*`). | `firmware/docs/CONTEST.md` ("Not built yet: Networked Field Day logging between radios") is out of date: the code is there. |
| RX HISTORY | `firmware/src/app/call_log.h:1-19`, `call_log.c:1-19,112-126` | The last 100 digital voice calls **received** (D-STAR, DMR and so on), in RAM and `CALLLOG.BIN`. | Not a contact log: it has what was heard, with uptime instead of a date ("There is no clock yet", `call_log.h:9`; the file date is a constant, `call_log.c:36`). |
| SET > QSO/RX Log | `firmware/src/app/log_ui.c:85-120`, `log_ui.h:1-6` | A settings page for the RX HISTORY (count, file, call display, VIEW, CLEAR). | `log_ui.h:5-6` says it plainly: "no QSO log of our own contacts yet". |
| Card apps handing back a contact | `firmware/src/apps/kit/kit_launch.c:56-60`, `firmware/src/app/apps.c:354-387`, `firmware/src/lib/launch.h:67,78` | A card app may call `kit_out_log(adif)`; ShackBox appends the record to `\SHACKBOX\LOGS\APPLOG.ADI` (255 bytes a record at most). | **No card app calls it** (`git grep kit_out_log -- firmware/src/apps` finds only the kit itself). So JS8, PSK, RTTY, Olivia, Hell, FreeDV, SSTV and the rest log nothing. |
| FT8 / FT4 | `firmware/src/app/ft8_ui.c:273-279` | Nothing is logged. `worked_before()` is an empty hook that always answers 0 ("the hook for a logbook (none yet ...)"). | A finished FT8 contact is lost unless the operator writes it down. |
| D-STAR, DMR, C4FM, P25, NXDN, M17 | `call_log.c`, `call_ui.c` | Received calls go to the RX HISTORY. | No "log this contact" anywhere. |
| Time | `firmware/src/app/timeset.h:1-4`, `contest_ui.c:73-88` | UTC comes from the GPS only ("there is no clock chip of its own"). Since 2026-12-25 also from the clock chip (read on the radio 2026-12-28), source `H`, "check time" (`utc_clock.h`). | `crates/sntp` exists but nothing calls it. The same `utc_now()` is copied into `contest_ui.c` and `pota_ui.c`. |
| Network | `firmware/src/wifi/tcp_stream.h:13-26`, `firmware/src/app/https_get.h`, `http_req.h`, `firmware/src/apps/winlink/wl_http.h` | The Wi-Fi module does TLS 1.2 itself. `tcp_stream` refuses to send on a link whose server was not checked. `https_get` builds GET only; `http_req` builds POST for plain HTTP only; the Winlink app has its own HTTPS form POST. | `tcp_stream.h` says the module's TLS and certificate store are "NOT TRIED ON A RADIO"; the WEATHER page runs on an *unchecked* TLS link until the root certificates are on the module (issue #108, `docs/cloud/root-certs.md`). Every upload that carries a password needs that fixed first. |

### A.3 Libraries that nothing calls

Checked by listing every `sbx_<name>_` the firmware uses
(`git grep -h -o -E '\bsbx_[a-z0-9]+_' origin/beta4 -- firmware/src/app
firmware/src/apps firmware/src/lib firmware/src/wifi firmware/src/drivers`).
These prefixes do not appear at all: `sbx_log_`, `sbx_awards_`,
`sbx_logsync_`, `sbx_dxc_`, `sbx_sota_`, `sbx_pskrep_`, `sbx_cwa_`,
`sbx_sntp_`.

| Library | What it has | State |
|---|---|---|
| `crates/logbook` (`shackbox_log.h`) | `Qso` (call, date, time, Hz, band, mode, reports, name, grid, two park fields), a 256-contact list in RAM, dupe check, ADIF reader and writer, the ADIF 3.1.8 MODE/SUBMODE table (`src/mode.rs`). | PC tests only. The header says "the ARM side appends each ADIF record to a file on the card" (`shackbox_log.h:1-5`): no such code exists. 256 contacts and no state, county, path, satellite or power field. |
| `crates/awards` (`shackbox_awards.h`, `shackbox_logsync.h`) | Tracker for DXCC, WAS, WAZ, VUCC, IOTA, POTA, SOTA (worked and confirmed; mixed, CW, phone, data, each band, SAT); DXCC entity list; `cty.csv` reader; "new one?" check (`sbx_awards_new_one`); ADIF export since a marker; ADIF for TQSL; LoTW report reader; Club Log, QRZ and eQSL request bodies; SHA-256 and HMAC; PC companion frames. About 34 kB for the tracker. | PC tests only, as `docs/LOGSYNC.md` line 3-6 says. Rule gaps are listed in A.5. |
| `crates/dxcluster` (`shackbox_dxc.h`) | Cluster line parser, spot store, its **own** prefix table and its own worked list for "needed" marks (`src/worked.rs:1-60`, `src/prefix.rs`). | PC tests only. A second, simpler "needed" (entity, band, mode only) that knows nothing of the awards tracker. The two must become one. |
| `crates/cwassist` | Wanted-call and new-one alert hook, ranking, a CW contact helper. | Not called. (`crates/skimmer`'s alert, `sbx_skimalert_*`, is called by the CW skimmer app, but with no award data behind it.) |
| `crates/sotaspot`, `crates/pskreport`, `crates/sntp` | Spot parsing and queue; PSKReporter encoder; SNTP packets. | Not called. |
| `tools/shackbox-sync` | The PC companion: pairing, pulling the log, TQSL command line, Club Log / QRZ / eQSL uploads, LoTW report back. | PC side only, tested against a simulated radio. The radio's side does not exist. |
| `cloud/b4-awards` (AWARDS app) | Assigned to another session (`docs/cloud/BETA4_APPS.md`). | On 2026-12-25 the branch is still at beta4's own commit (`git ls-remote`: `25f87263`): no work is pushed yet. |
| `cloud/log-viewer` | `web/logview.*`: an offline ADIF viewer page for a browser. | One commit, not in beta4. |

### A.4 Claims in the documents checked against the code

| Document says | Code says |
|---|---|
| `docs/LOGSYNC.md`: "Nothing here is in the firmware yet" | True. |
| `docs/LOGSYNC.md` section 3: eQSL "unverified: no eQSL developer documentation was found" | Out of date. eQSL publishes it (`ImportADIF.txt`, revised 2026-03-01, see B2), and `docs/cloud/logsync-pc.md` already follows it (multipart file upload). The body in `crates/awards/src/sync/upload.rs` (the `ADIFData` form) is the documented URL form, meant for one contact. |
| `shackbox_log.h`: the ARM appends records and reloads the file | No caller. |
| `firmware/docs/CONTEST.md`: no networked Field Day | `fd_net.c` is there. |
| `call_log.h`: "There is no clock yet" | The GPS clock is used by CONTEST and POTA; the RX HISTORY still stamps uptime. |
| `docs/cloud/awards.md`: "relayed contacts count for nothing" | True in the tracker (`crates/awards/src/lib.rs:116-121`, `tracker.rs:537`). |
| `docs/cloud/awards.md`: "DC/provinces/bad codes not counted" for WAS | True (`crates/awards/src/states.rs:18-22`), but the ARRL rule is that DC may count as Maryland (B1). |
| `docs/SERVICES.md`: POTA's API is private, SOTA asked, Club Log needs a key | Matches what was read today (B2); SOTA's API terms now also refuse write access and AI-written clients. |

### A.5 Rule gaps found in `crates/awards` (to fix, after the AWARDS branch merges)

1. **A satellite contact counts for Mixed and for the mode awards.**
   `tracker.rs:153-167,560-564` add every contact to slot 0 (mixed), its
   mode slot and its band slot; `band.rs:30-35` only moves the *band* slot
   to SAT. DXCC rule 1(t): "Satellite contacts do not count toward any
   awards noted in a) through o)". WAS and VUCC also keep satellite apart.
2. **60 m counts.** `band.rs:10-13` has 60M as an ordinary slot. ARRL: 60 m
   contacts "do not qualify for the ARRL award program"; WAS, 5BWAS,
   Triple Play, Challenge and WAC band endorsements all leave 60 m out.
3. **DC is not Maryland** (`states.rs:18-22`). WAS rule 3 lets it count.
4. **Three mode groups only** (`crates/logbook/src/lib.rs:197-217`): CW,
   phone, data. LoTW has four (CW, PHONE, DATA, IMAGE); SSTV, FAX and ATV
   are IMAGE, and fall into "data" here. No per-submode count either, so
   the WAS FT8 / FT4 / RTTY / PSK31 / JT65 stickers cannot be tracked.
5. **Dates are not checked**: DXCC CW from 1975-01-01, Triple Play from
   2009-01-01, VUCC and FFMA from 1983-01-01, America250 only in 2026.
6. **No location rule**: WAS 50 miles, VUCC and FFMA 200 km, DXCC "same
   entity". The contact carries no "my location" at all.
7. **The file made for TQSL keeps `PROP_MODE` as logged**
   (`crates/awards/src/adif.rs:445-489`). TQSL refuses a record whose
   `PROP_MODE` is not in its own list ("Invalid PROP_MODE"), and that list
   has no RPT, INTERNET, LOS or GWAVE (B4.2). A repeater contact would stop
   the signing. Such contacts must be left out of anything sent to LoTW.
8. **Cross-band is not known** (no `BAND_RX`). VUCC forbids it off the
   satellites.

The mode grouping of digital voice is right: `logbook::mode_group` puts
DV, DMR, DSTAR, C4FM, M17, FREEDV, YSF, P25 and NXDN under phone, which is
what the DXCC and WAC rules and LoTW's mode table say (B1, B3).

---------------------------------------------------------------------------

## B. The facts

### B1. Awards: band, mode and path

#### B1.1 The table the owner asked for: digital voice and band

"Direct" means radio to radio with no relay. "Repeater" means any land
repeater, digital or analogue. "Internet" means a hotspot, reflector, room,
talk group, EchoLink, IRLP, AllStar, or terminal mode: any contact where
part of the path is not radio. FreeDV on HF is direct digital voice.

| Award | DV direct (D-STAR/DMR/C4FM/M17 simplex, FreeDV on HF) | DV or FM through a repeater | Hotspot, reflector, EchoLink | Satellite | 60 m | Other band rules |
|---|---|---|---|---|---|---|
| **DXCC** Mixed | Counts | No | No | No (Satellite DXCC only) | No | From one DXCC entity; land stations only |
| DXCC Phone | **Counts: "digital voice ... counts for Phone"** | No | No | No | No | Cross-mode not permitted |
| DXCC Digital | **Does not count** (DV is Phone) | No | No | No | No | FT8, FT4, RTTY, PSK31, JT65 and the like |
| DXCC CW | n/a | n/a | n/a | No | No | Contacts from 1975-01-01 |
| DXCC band awards | Counts on its band | No | No | No | **No 60 m award** | 160, 80, 40, 30, 20, 17, 15, 12, 10, 6, 2 m, 70, 23, 13, 3 cm |
| DXCC Challenge | Counts (a band-entity) | No | No | No | **Excluded by name** | 160 to 6 m only; deleted entities do not count |
| 5BDXCC | Counts | No | No | No | No | 80, 40, 20, 15, 10 m |
| DXCC Satellite | Counts if through a satellite | n/a | No | **Yes, only here** | n/a | From 1965-03-01 |
| **WAS** Mixed | Counts | No ("repeaters or any other power relay method") | No | No (Satellite WAS only) | **No** | DC may count as Maryland; all from within 50 miles |
| WAS Phone | **Counts ("any voice mode or combination of voice modes")** | No | No | No | No | No 30 m sticker (and no 60 m) |
| WAS Digital | Does not count (LoTW puts DV in the PHONE group) | No | No | No | No | Stickers for FT8, FT4, JT65, FSK441, PSK31, RTTY |
| WAS band awards (50, 144, 222, 432 MHz and up; 160 m; 630 m; 2190 m) | Counts on its band, mode stickers | No | No | No | No | |
| 5BWAS | Counts | No | No | No | No | 80, 40, 20, 15, 10 m |
| Triple Play | Counts for the **voice** leg | No | No | No | **No** | From 2009-01-01; **LoTW only** |
| America250 WAS | Counts (phone leg of its Triple Play) | **No ("Linking Systems or Repeaters will not count")** | No | not stated | **No** | Contacts in 2026 only; LoTW only; order by 2027-02-28 |
| **VUCC** (each band) | **Counts: no mode rules at all** | **No ("active repeaters")** | No | Satellite VUCC only | n/a | 6 m and up; no cross-band; all from within 200 km; from 1983-01-01; aeronautical mobile no, maritime mobile yes |
| FFMA | Counts | No | No | **No** | n/a | 6 m only, 488 grids, 200 km |
| **WAC** | Counts, and for Phone | No ("Contacts using repeaters do not count") | No | Satellite endorsement | **No band endorsement** | From one DXCC entity; QRP endorsement from 1985-01-01 |
| **POTA** | Counts ("All Bands and Modes") | **No ("land repeaters are not permitted")** | No ("Relays are prohibited") | **Yes** (log the uplink band) | not excluded | 10 contacts in one UTC day; mode as logged is the dupe key |
| **SOTA** | Counts | **No** (terrestrial repeaters) | No | **Yes** (satellites, balloons) | not stated | 4 contacts for points |
| **WWFF** | Counts | **No** ("Repeaters, IRLP, Echolink") | No | **Yes** ("like QO-100") | not stated | 44 contacts, may add up over visits |
| WAZ, WPX, IOTA, USA-CA, JCC/JCG/WAJA, RDA, DOK/DLD | **not confirmed** (see B1.3) | | | | | |

The rule for the radio, in one line: **digital voice is phone, and it
counts wherever phone counts, but only when it is direct. Through a
repeater, a hotspot or a reflector it counts for no award found.** The only
relay that counts anywhere is a satellite, and then only for the satellite
award (ARRL), or as an ordinary contact (POTA, SOTA, WWFF).

#### B1.2 Sources and exact words

**DXCC** — https://www.arrl.org/dxcc-rules (read 2026-12-25 through a page
reader that returned the quoted words; the page shows no revision date).
- Rule 1(d) Digital: "Digital modes include FT4, FT8, RTTY, PSK-31, JT65,
  etc. and any modes that are only machine-readable, and any that use
  computer sound card technology, with the exception of digital voice,
  which counts for Phone."
- Rule 1(t) Satellite: "Contacts must be made using satellites since March
  1, 1965. ... Satellite contacts do not count toward any awards noted in
  a) through o) above."
- Rule 1(v) Challenge: "at least 1,000 DXCC band-entities on any Amateur
  bands, 160 through 6 meters (except 60 meters)". Deleted entities do not
  count.
- Rule 4: "Except as permitted in Rule 1, cross-mode contacts are not
  permitted for DXCC credits." Confirmations: cards checked by ARRL or a
  card checker, or LoTW (rule 2). Section IV 3(a) names eQSLs as not
  eligible.
- Rule 6: "Contacts made through 'repeater' devices or any other power
  relay methods (other than satellites for Satellite DXCC) are not valid
  for DXCC credit." And: "Because the 60-Meter amateur band has unique
  restrictions and limitations on its use, especially in other countries,
  contacts on this band do not qualify for the ARRL award program. This
  includes DXCC credit." 6(a): each contact needs "contemporaneous direct
  initiation by the operator on both sides".
- Rule 8: land stations only; ships and aircraft cannot be counted.
- Rule 9(a): "All stations used to make contacts for a specific DXCC award
  must be located within the same DXCC entity." Remote operation is
  allowed (9c) but never from outside the home entity (11).
- Start dates: Mixed, Phone, Digital and the band awards 1945-11-15; CW
  1975-01-01; Satellite 1965-03-01.
- QRP DXCC: not on this page. **Not confirmed.**

**WAS** — https://www.arrl.org/was (read 2026-12-25, same way).
- Rule 3: "Any or all bands may be used (with the exception of 60
  Meters)." "The District of Columbia may be counted for Maryland."
- Rule 4: "Contacts must be made from same location, or from locations no
  two of which are more than 50 miles (80 kilometers) apart."
- Rule 5: cards or LoTW. Contacts may be from any date.
- Rule 6: "Contacts made through repeaters or any other power relay method
  cannot be used for WAS credit. A WAS award is available for Satellite
  contacts." Land-based stations only.
- Rule 9: Mixed; Phone ("any voice mode or combination of voice modes",
  band stickers except 30 m and 60 m); CW; Digital (mode stickers FT8, FT4,
  JT65, FSK441, PSK31, RTTY); RTTY; Satellite; 5BWAS (80, 40, 20, 15, 10
  m); Triple Play; separate awards for 2190 m, 630 m, 160 m, 50, 144, 222,
  432 MHz and up, each with mode stickers; SSTV.
- Digital voice is not named. LoTW's mode table (B3) puts DIGITALVOICE,
  DSTAR and C4FM in the PHONE group, so a confirmed direct DV contact is a
  phone credit. QRP and EME endorsements: not on the page, **not
  confirmed**.

**Triple Play** — https://www.arrl.org/triple-play: "Contacts must be made
after 0000Z on January 1, 2009"; "Contacts must be confirmed via LoTW.
Written confirmations will not be accepted."; "Any or all bands (except 60
Meters)"; repeaters and power relays not allowed.

**America250 WAS** — https://www.arrl.org/america250-was: "runs through
December 31, 2026"; "based entirely on Logbook of The World (LoTW)
confirmations"; all bands "except 60 Meters"; "contacts made throught
Linking Systems or Repeaters will not count"; endorsements for W1AW/portable
in all 50 states, ARRL club calls in all 50, and a Triple Play;
"Ordering Deadline: February 28, 2027". It ends six days after this was
written, so for the release it matters only for the import of a 2026 log
and the order form. **No ARRL event for 2027 was found** (not confirmed
either way).

**VUCC** — https://www.arrl.org/files/file/Awards/VUCC_Rules.pdf (the PDF
is marked "Jan 2026"; read in full).
- 1(b): 100 grids for 50 MHz, 144 MHz and Satellite; 50 for 222 and 432
  MHz; 25 for 902 and 1296 MHz; 10 for 2.3 GHz; 5 above.
- 2: "Only those contacts dated January 1, 1983 or later".
- 4(b) "No crossband contacts are permitted, except for Satellite." 4(c)
  "No contacts through active repeaters are permitted, except for Satellite
  Awards." 4(d) "Contacts with aeronautical mobiles (in the air) do NOT
  count, but maritime mobiles are okay."
- 5: "There are no specialty endorsements such as 'CW only'".
- 6: all contacts "from locations no more than 200 km apart".
The tracker's grid goals (`crates/awards/src/band.rs:46-54`) match.

**FFMA** — https://www.arrl.org/ffma: all 488 grids of the 48 states on
6 m; from 1983-01-01; 200 km; "No contacts through active repeaters or
satellites are permitted"; aeronautical mobile does not count; no mode
endorsements.

**WAC** — the IARU rules as published by RAC,
https://www.rac.ca/mivahih/2025/04/IARU-WAC.Rules_.en_.pdf ("Latest update:
2025-04-06", read in full), and https://www.arrl.org/wac.
- "All contacts must be made from within the same DXCC entity." "Contacts
  using repeaters do not count towards this award."
- Phone: "Digital voice counts for this endorsement." Digital: "Digital
  voice counts for the Phone endorsement." Image: SSTV.
- Band endorsements "for each legal Amateur Radio band except for 60m";
  Satellite; QRP (5 W output, from 1985-01-01).
- RAC accepts cards, LoTW, eQSL (Authenticity Guaranteed) and QRZ. What the
  ARRL accepts for US applicants: **not confirmed** (its page gives fees
  and the 5-band rule only: 5BWAC is 80, 40, 20, 15, 10 m, band-only).

**POTA** — https://docs.pota.app/docs/rules.html (rules version 1.4,
2026-11-12).
- "All Bands and Modes available to the participants ... may be used";
  any amateur band including 30, 17 and 12 m.
- "Contacts made via land repeaters are not permitted." "Satellite
  contacts are permitted." "Relays are prohibited." Fully automated
  contacts are not allowed.
- "A successful activation requires a minimum of 10 QSOs from a park ...
  within a single UTC day." "Duplicate QSOs will be rejected by the upload
  tool" (account, call, mode, date, band, park).
- "Hunters earn credit through the activator's logs." "There are no time
  limits for log submission."
- Hotspots and reflectors are not named; "land repeaters" and "relays"
  cover them. Treat as not counting.
- ADIF: https://docs.pota.app/docs/activator_reference/ADIF_for_POTA_reference.html
  — required STATION_CALLSIGN or OPERATOR, CALL, QSO_DATE, TIME_ON, BAND,
  MODE or SUBMODE; optional MY_SIG / MY_SIG_INFO, SIG / SIG_INFO, MY_STATE.
  For a cross-band or satellite contact BAND is the activator's transmit
  band. Future dates are rejected.

**SOTA** — General Rules issue 1.20 (2015-03-30), a mirror at
https://www.sota-dl.de/media/SOTA-General-Rules-v1.20.pdf. SOTA's own site
is a script page that could not be read today, so the **current issue is
not confirmed**. In 1.20: activators (3.7.1 note 10) "QSOs via terrestrial
repeaters do not count towards the QSO total. Contacts via artificial
satellites or free balloon born repeaters are permitted."; chasers "QSOs
via terrestrial repeaters do not count for points. QSOs via satellites,
kites and balloons do count for points."

**WWFF** — Global Rules 5.10 (2025-09-03),
https://wwff.co/wwff_cont/uploads/2025/09/WWFF-Global-Rules-V_5.10.pdf.
- 3.10: "Contacts via Repeaters, IRLP, Echolink do not count for valid
  QSO's. Contacts via remote stations are not allowed. Communication via
  Satellite like QO-100 is accepted." Aeronautical mobile is not allowed.
- 4.6: 44 contacts; 4.7: they may add up over several visits; the same
  call on another band or mode or date is another contact.
- 6: logs as ADIF or the CSV template, sent to the national coordinator
  or log manager, named `callsign@referenceYYYYMMDD`. 7.3: no QSL cards.

#### B1.3 Awards whose rules could not be read today

| Award | What was found | Status |
|---|---|---|
| CQ WAZ, CQ WPX, USA-CA | CQ's site does not resolve (`cq-amateur-radio.com`: no address). LoTW still runs WAZ and WPX award accounts (https://lotw.arrl.org/lotw-help/waz-award-credit/, .../wpx-award-credit/): WAZ has separate 160 m, 6 m, EME, Satellite and 5-Band awards; "LoTW cannot be used to confirm mixed-mode QSOs" for WPX; "Some WAS, WAZ, and WPX awards require a confirmation with an exact mode match" (LoTW FAQ). A search result quotes LoTW's WAZ set-up page: all contacts from the same DXCC entity. | Mode lists, what "digital" means, digital voice, 60 m, repeaters, who runs them in 2026: **not confirmed** |
| IOTA | `iota-world.org` answered 502 on every try. | **not confirmed** |
| JARL JCC / JCG / WAJA | Only the JCC page was read (https://www.jarl.org/English/4_Library/A-4-2_Awards/Aw_jcc.htm): 100 cities and up by QSL cards, Tokyo's wards count as cities from 2010-04-01. | Band, mode, repeater and DV rules, and whether LoTW or eQSL is accepted: **not confirmed** |
| RDA | https://rdaward.org/rda_eng.htm read in part: districts must be confirmed; the same district on another band or mode is allowed. | Details **not confirmed** |
| DARC DOK / DLD | Page not found. | **not confirmed** |
| QRP DXCC, WAS QRP, 1000 miles per watt | Not on the pages read. | **not confirmed** |
| ARRL grid-chase type event, or any 2027 event | None found. | **not confirmed** |

For all of these the design is the same: the rule table has a row with
"path: direct only, assumed" and "rules not checked" shown on the award's
page, and the operator can switch each off. They are safe to track by the
strict rule (direct, no 60 m) until someone reads the real rules.

### B2. Log services

"Radio" in the last column means the radio can do it itself over Wi-Fi.
Anything that sends a password or key needs a **checked** TLS link, which
the radio does not have yet (issue #108).

| Service | Address and method | What is sent | Login | Limits and terms read | Radio or PC |
|---|---|---|---|---|---|
| **LoTW upload** | `POST https://lotw.arrl.org/lotw/upload`, multipart (RFC 1867), one file part named `upfile`, type `application/octet-stream`. Reply: HTML with `<!-- .UPL. accepted -->` or `rejected`, and `<!-- .UPLMESSAGE. text -->` | A `.tq8` file: gzip of the signed text (B4) | **None**: "being logged in ... is not a prerequisite ... because the .tq5 or .tq8 payload being uploaded is self-authenticating" | Do not send contacts again unless they changed ("Uploading all of a log's QSOs should not be routine"). https://lotw.arrl.org/lotw-help/developer-submit-qsos/ ; field name and reply patterns from TQSL's `apps/tqsl_prefs.h` | **Radio**, once it can sign (B4). Carries no secret, so it need not wait for #108 if the owner allows it (E) |
| **LoTW report** | `GET https://lotw.arrl.org/lotwuser/lotwreport.adi?login=..&password=..&qso_query=1&qso_qsl=yes&qso_qslsince=..` (also `qso_qsl=no` with `qso_qsorxsince` to see what LoTW accepted; `qso_qsldetail=yes` adds the other station's state, grid, zones) | Nothing | **The LoTW web site user name and password, in the address** | Ask only for what is new since `APP_LoTW_LASTQSL` / `APP_LoTW_LASTQSORX`. A failed query returns HTML with no `<EOH>`. No number for a rate limit is given. https://lotw.arrl.org/lotw-help/developer-query-qsos-qsls/ | Radio only on a checked TLS link; else the operator saves the file to the card |
| LoTW DXCC credits | `GET https://lotw.arrl.org/lotwuser/logbook/qslcards.php?login=..&password=..` | Nothing | As above | Reports credits granted from cards as well as LoTW. https://lotw.arrl.org/lotw-help/developer-query-dxcc-credits/ | As above. This is how card credits reach the radio |
| LoTW user list | `GET https://lotw.arrl.org/lotw-user-activity.csv` (call, date and time of last upload; "typically updated once each week") | Nothing | None | https://lotw.arrl.org/lotw-help/developer-query-lotw-users/ | Radio or card file. Lets a flag say "this station uses LoTW" |
| **QRZ Logbook** | `POST https://logbook.qrz.com/api`, form fields `KEY`, `ACTION=INSERT`, `ADIF=<one record>`, optional `OPTION=REPLACE`. Reply `RESULT=OK&LOGID=..&COUNT=1`, or `FAIL` with `REASON`, or `AUTH` | One ADIF record | The logbook's own API key (one key per logbook, and a logbook is one call sign: `K1ABC` and `K1ABC/P` are two books) | "All applications ... MUST provide an identifiable user agent header", form `ApplicationName/1.2.3`, 128 characters at most; a generic one may be rate limited. **INSERT, DELETE, STATUS and FETCH each say "subscription required".** REPLACE "WILL overwrite confirmed QSOs": never use it. https://www.qrz.com/docs/logbook/QRZLogbookAPI.html | Radio (checked TLS) |
| QRZ XML lookup | Already in `crates/lookups` (`qrz.rs`) | | The user's QRZ login | Not read again today | Radio; gives state, county and grid for a call (C2.6) |
| **Club Log** | Real time: `POST https://clublog.org/realtime.php` (form: `email`, `password`, `callsign`, `adif`, `api`). Batches: `putlogs.php` with an ADIF file | One record, or a file | E-mail, an application password, and an **API key that belongs to the program** | From search summaries of Club Log's help pages today, and from the repo's own reading on 2026-12-18: real time is one contact at a time and must **stop on an error** (a client that keeps sending bad logins gets its user's address blocked); `putlogs.php` is for catching up and must not be used to fake real time. The key is issued per program on request and Club Log asks that it is not published. The help pages themselves answered 404 to an automated reader today: wording **not confirmed**. Club Log is also the only LoTW "Trusted Partner" (it may hold a user's certificate) | Radio (checked TLS), **after** the owner has a key and Club Log's answer on how an open-source program should carry it |
| **eQSL** | `POST https://www.eQSL.cc/qslcard/ImportADIF.cfm`, multipart, file field `Filename`; login as `<EOH>` header tags `EQSL_USER`, `EQSL_PSWD` or as form fields of those names; optional `APP_EQSL_QTH_NICKNAME` per record. Success text: "Result: x out of y records added"; the page carries `<!-- Reply form eQSL.cc ADIF Real-time Interface -->` | An ADIF file of one or more records | eQSL user name and password ("PLEASE USE https ... you will be sending the user's password in plain text") | https://www.eqsl.cc/qslcard/ImportADIF.txt (revised 2026-03-01). Inbox: `DownloadInBox.cfm?UserName=..&Password=..&RcvdSince=YYYYMMDDHHMM` returns a page with a link to an ADIF file (https://www.eqsl.cc/qslcard/DownloadInBox.txt, revised 2025-10-12). No rate limit is stated. ARRL awards do not take eQSL | Radio (checked TLS) |
| **HamQTH** | Version 2: `POST /api/v2/log/qso` (also PUT, DELETE) for one contact, `POST /api/v2/log/uploads` for a file; the older `qso_realtime.php` still listed | JSON or ADIF | The user's login, or an API key the user makes ("Your program never sees the password") | https://www.hamqth.com/developers.php. Field list and limits not copied out: **read the page before coding** | Radio (checked TLS) |
| HRDLog.net | | | | Page read, no API text found on it: **not confirmed** | Not in the first release |
| World Radio League | Its front page says "we even have a free API" and ADIF import and export | | | No API document read: **not confirmed** | ADIF file for now |
| **Wavelog** (and Cloudlog) | `POST <the user's own server>/index.php/api/qso`, JSON `{"key":"..","station_profile_id":"..","type":"adif","string":"<one ADIF record>"}`. `api/get_contacts_adif` gives the log back in steps | One ADIF record | A read+write API key the user makes on their own server | https://docs.wavelog.org/developer/api/ . Only the documentation was read (the programs' source is off limits). Cloudlog's wiki page did not render: same shape **not confirmed** | Radio. The server is the user's own, often on the home network |
| **POTA** | Web upload of the activator's ADIF at pota.app. No public API: POTA told the owner by e-mail on 2026-12-24 that its API "is not intended for public use" (`docs/SERVICES.md`) | ADIF per park and day | Web login | Nothing connects | **File only**: the radio already writes one file per park and day; add an "export for POTA" that checks the required fields |
| **SOTA** | A "private API"; its terms (https://api2.sota.org.uk/docs/index.html): reasonable public use is tolerated; **"only read-only access ... is being considered for new apps. Requests for write access (eg, to post spots) will be politely denied"**; no commercial use; a named contact who is on the SOTA Reflector; **"No AI or 'Vibe-coding'"**; check that no existing app does the job | | SOTA single sign-on | ShackBox is written with heavy AI help, so by these terms it may not use the API at all | **File only** (the operator uploads at the SOTA database site; its accepted file format was **not confirmed**) |
| WWFF | A file `callsign@referenceYYYYMMDD.adi` sent to the national coordinator (rules 6.8) | ADIF | None | | **File only**: write the file with that name |
| N1MM Logger+ | N1MM **sends** UDP XML (`<contactinfo>`, `<contactreplace>`, `<contactdelete>`, default port 12060) to other programs; https://n1mmwp.hamdocs.com/appendices/external-udp-broadcasts/ | | None | Many loggers accept this format from N1MM; whether each accepts it from another sender: **not confirmed** | Later (C5) |
| N3FJP | The logger is a TCP **server**, default port 1100; commands in `<CMD>...</CMD>`; http://www.n3fjp.com/help/api.html | Field updates then an ENTER action | None | Wait 5 ms between action commands | Later |
| WSJT-X / JTDX "logged ADIF" UDP message | The message layout is defined in those programs' GPL source, which may not be read. No independent description was read today | | | **not confirmed** | Later, and only from a source that is not GPL |
| Log4OM, Ham Radio Deluxe, MacLoggerDX, DXKeeper, GridTracker | All import an ADIF file. Their network inputs were not read | | | **not confirmed** | ADIF file now |

Two points that change the plan:

- **LoTW's upload needs no password and the file is its own proof.**
  Nothing secret travels, so it is the one upload that could run before
  the root-certificate work (#108) is done. On an unchecked link a man in
  the middle could not forge or change a contact, but could swallow the
  file and answer "accepted". Today only WEATHER may use the unchecked
  link (`tcp_stream.h`). Decided 2026-12-26: LoTW waits for a checked link
  like every other service. Until then the radio signs the file to the card,
  and the owner uploads it from a PC (docs/cloud/b4-log-upload.md).
- **POTA and SOTA are file-only**, by their own word. The radio must never
  call either. For SOTA that includes reading spots.

### B3. ADIF

**Current version: 3.1.8**, "updated 2026-10-12" (https://www.adif.org/ and
https://www.adif.org/318/ADIF_318.htm). `crates/logbook/src/mode.rs` already
holds its mode and submode lists. The firmware's own headers still say
3.1.4 (`apps.c:356`, the CONTEST export).

Fields the logbook needs beyond what `Qso` has (all are in 3.1.8): `STATE`,
`CNTY`, `DXCC`, `CQZ`, `ITUZ`, `CONT`, `IOTA`, `GRIDSQUARE`, `VUCC_GRIDS`,
`POTA_REF`, `MY_POTA_REF`, `SOTA_REF`, `MY_SOTA_REF`, `WWFF_REF`,
`MY_WWFF_REF`, `SIG`, `SIG_INFO`, `MY_SIG`, `MY_SIG_INFO`, `USACA_COUNTIES`,
`DARC_DOK`, `PROP_MODE`, `SAT_NAME`, `SAT_MODE`, `BAND_RX`, `FREQ_RX`,
`TX_PWR`, `STATION_CALLSIGN`, `OPERATOR`, `MY_GRIDSQUARE`, `MY_STATE`,
`MY_CNTY`, `MY_DXCC`, `MY_CQ_ZONE`, `MY_ITU_ZONE`, `MY_IOTA`,
`QSL_RCVD`, `LOTW_QSL_RCVD`, `LOTW_QSL_SENT`, `LOTW_QSLSDATE`,
`EQSL_QSL_RCVD`, `EQSL_QSL_SENT`, `CLUBLOG_QSO_UPLOAD_STATUS`,
`QRZCOM_QSO_UPLOAD_STATUS`, `HRDLOG_QSO_UPLOAD_STATUS`, `CONTEST_ID`,
`QSO_COMPLETE`, `COMMENT`. POTA's upload reads `MY_SIG`=`POTA` with
`MY_SIG_INFO`; ADIF also has `MY_POTA_REF` and `POTA_REF`. Write both pairs.

**PROP_MODE** (3.1.8, III.B.13): AS, AUE, AUR, BS, ECH (EchoLink), EME, ES,
F2, FAI, GWAVE (ground wave), INTERNET (internet-assisted), ION, IRL
(IRLP), LOS (line of sight), MS, RPT ("Terrestrial or atmospheric repeater
or transponder"), RS, SAT, TEP, TR. The spec's own examples: "DMR voice
unassisted (direct RF to RF) transmission by line of sight:
`<MODE:12>DIGITALVOICE <SUBMODE:3>DMR <PROP_MODE:3>LOS`" and "C4FM voice
transmission to C4FM repeater, gateway, hotspot, or similar:
`<MODE:12>DIGITALVOICE <SUBMODE:4>C4FM <PROP_MODE:3>RPT`". So ADIF itself
says a hotspot is `RPT`.

**What ShackBox writes, and what LoTW makes of it.** LoTW column: from
TQSL's configuration data, version 11.35
(https://sourceforge.net/p/trustedqsl/tqsl/ci/master/tree/src/config.xml).
When a record has MODE and SUBMODE, TQSL looks for that pair, then for the
MODE alone, and refuses the record if neither is known.

| ShackBox mode | MODE | SUBMODE | LoTW mode | LoTW group |
|---|---|---|---|---|
| CW | CW | | CW | CW |
| USB, LSB | SSB | USB / LSB | SSB | PHONE |
| AM, FM | AM / FM | | AM / FM | PHONE |
| D-STAR | DIGITALVOICE | DSTAR | DIGITALVOICE | PHONE |
| DMR | DIGITALVOICE | DMR | DIGITALVOICE | PHONE |
| C4FM (YSF) | DIGITALVOICE | C4FM | DIGITALVOICE | PHONE |
| M17 | DIGITALVOICE | M17 | DIGITALVOICE | PHONE |
| FreeDV | DIGITALVOICE | FREEDV | DIGITALVOICE | PHONE |
| P25, NXDN, dPMR | DIGITALVOICE | P25 / NXDN / DPMR (not ADIF submodes; SUBMODE is free text) | DIGITALVOICE (falls back to the mode) | PHONE |
| FT8 | FT8 | | FT8 | DATA |
| FT4 | MFSK | FT4 | FT4 | DATA |
| JS8 | MFSK | JS8 | **DATA** (no JS8 of its own) | DATA |
| FST4 | MFSK | FST4 | FST4 | DATA |
| Q65 | MFSK | Q65 | Q65 | DATA |
| MSK144 | MSK144 | | MSK144 | DATA |
| JT65, JT9 | JT65 / JT9 | A, B, C ... | JT65 / JT9 | DATA |
| PSK31, PSK63 | PSK | PSK31 / PSK63 | PSK31 / PSK63 | DATA |
| RTTY | RTTY | | RTTY | DATA |
| Hell | HELL | FMHELL, FSKHELL ... | HELL | DATA |
| Olivia | OLIVIA | OLIVIA 8/500 ... | OLIVIA | DATA |
| ARDOP | ARDOP | | ARDOP | DATA |
| Packet (AX.25, IL2P, FX.25) | PKT | | PACKET | DATA |
| SSTV | SSTV | | SSTV | **IMAGE** |
| WEFAX (receive) | FAX | | FAX | IMAGE |
| VARA / XARA | DYNAMIC | VARA HF | **not confirmed** (no DYNAMIC entry was seen in the map) | |
| WSPR, FST4W | WSPR / MFSK+FST4W | | WSPR / DATA | beacons, not contacts: never logged as a QSO |

LoTW matches two stations' records when the modes are the same **or in the
same group** (LoTW FAQ, https://lotw.arrl.org/lotw-help/frequently-asked-questions/),
within 30 minutes, same band, and for a satellite the same `SAT_NAME` and
`PROP_MODE` SAT. So a D-STAR contact logged here as DIGITALVOICE matches a
partner who logged FM or SSB by mistake: both are PHONE.

LoTW's own PROP_MODE list is shorter than ADIF's: AS, AUE, AUR, BS, ECH,
EME, ES, F2, FAI, ION, IRL, MS, RS, SAT, TEP, TR. **RPT, INTERNET, LOS and
GWAVE are not in it**, and TQSL's converter refuses a record with a value
outside the list ("Invalid PROP_MODE", `src/tqslconvert.cpp` about line
1461). The logbook therefore keeps the ADIF value, and the LoTW writer
(a) leaves out every RPT, INTERNET, ECH and IRL contact, as they count for
nothing, and (b) drops LOS and GWAVE from the record it signs.

`SAT_NAME` must be LoTW's name for the satellite (its list is in the same
configuration data and on the FAQ page); `PROP_MODE` SAT without a name is
refused, and a name without SAT is refused.

### B4. Signing for LoTW on the radio and sending it with no PC

The owner's follow-up: "Can we sign and send from the radio when we are
connected to the web?" **Verdict first: yes, build it, as a feature the
operator turns on (OFF by default), with the key kept sealed on the card
and unlocked by a passphrase typed on the radio. It is small work for the
radio. The risk is not technical: it is what happens to the operator's
LoTW record if the card with the key is lost.** The reasons and the
conditions follow. How the ham gets the certificate onto the radio is its
own part, B5.

#### B4.1 Does the ARRL allow a signer other than TQSL?

Nothing read forbids it, and nothing read grants it.

- The ARRL publishes the file layout and the upload service for developers
  ("Developer Information: Digitally Signed Log File Structure",
  https://lotw.arrl.org/lotw-help/developer-tq8/ ; "Submitting QSOs to
  LoTW", https://lotw.arrl.org/lotw-help/developer-submit-qsos/). The
  second page steers developers to its own library: "A logging application
  that aspires to manage Callsign Certificates and Station Locations on
  behalf of its user would do so by invoking functions provided in
  TrustedQSL", or by running TQSL's command line. That is advice on how,
  not a rule against another way. The FAQ says "Many logging applications
  can also digitally sign QSOs and submit them to LoTW."
- The only security rules the ARRL publishes are for **online services**
  that hold users' keys ("Requirements for ARRL Logbook of the World
  Trusted Partners", version 1.0, 2016-09-11,
  https://www.arrl.org/files/file/LoTW_Developer/LoTW%20Trusted%20Partners-1_0.pdf ;
  the one partner listed is Club Log). Its background section states the
  model: "LoTW private keys are intended to be stored only on a computer
  system which is in the user's possession and control". A radio the
  operator owns is such a system. A ShackBox server holding keys would not
  be, and must never exist.
- TQSL's licence is permissive (BSD style: source and binary use allowed
  with the notice kept; read at
  https://sourceforge.net/p/trustedqsl/tqsl/ci/master/tree/LICENSE.txt
  before any source file was opened). Two clauses matter even to an
  independent program: a product derived from it may not use "Logbook of
  the World" or "LoTW" in its **name** without written permission, and may
  not claim ARRL endorsement. Name the crate and the menu item something
  else ("tq8", "Sign and send to ARRL logbook"), and say "works with LoTW"
  only as a description.
- Others do it: **TaffyQSL** on F-Droid
  (https://f-droid.org/en/packages/moe.zzy040330.taffyqsl/, GPL-3.0-or-later,
  first listed 2026-05-14, "inspired by TrustedQSL") describes "QSO
  signing compatible with LoTW workflows", "Direct upload to LoTW and
  query of confirmed QSLs", and keys "stored locally and protected using
  the Android Keystore". Only its store description was read (its source
  is GPL and was not opened). It makes no statement of ARRL permission.
  **aLog365** was not found: not confirmed.

So: ask the ARRL once, as a courtesy and for the record (the developer
list `lotw-devel@reflector.arrl.org` or `logbook@arrl.org`), put the row in
`docs/SERVICES.md` as "Ask first", and keep the feature OFF in a release
until the answer and the owner's one real test are both recorded.

#### B4.2 The `.tq8` file

From the ARRL's page above, and from TQSL's source where the page is
silent or old (`src/location.cpp`, `src/tqslconvert.cpp`,
`src/openssl_cert.cpp`, `apps/tqsl.cpp`, `apps/tqsl_prefs.h`, `src/config.xml`
at SourceForge master, read 2026-12-25 under the licence above).

A `.tq8` is a **gzip** file of text in ADIF-like tags, four parts in this
order:

```
<TQSL_IDENT:n>NAME Lib: Vx.y.z Config: Va.b AllowDupes: false Source: ADIF 3.1.8 Writer: ShackBox 1.0

<Rec_Type:5>tCERT
<CERT_UID:1>1
<CERTIFICATE:n>(the certificate: base64 of its DER form, laid out as in a PEM file)
<eor>

<Rec_Type:8>tSTATION
<STATION_UID:1>1
<CERT_UID:1>1
(the station location's fields: call, DXCC entity, grid, ITU and CQ zone,
 IOTA, US state and county ...)
<eor>

<Rec_Type:8>tCONTACT
<STATION_UID:1>1
<CALL:5>Q0ABC
<BAND:3>20M
<MODE:3>FT8
<FREQ:6>14.074          optional; then FREQ_RX, PROP_MODE, SAT_NAME, BAND_RX
<QSO_DATE:10>2026-12-25
<QSO_TIME:9>18:05:00Z
<SIGN_LOTW_V2.0:172:6>(base64 of the signature)
<SIGNDATA:n>(the exact text that was signed)
<eor>
```

- **What is signed** for each contact: one string with no separators, made
  of the station location's values in the order the signature
  specification lists them (version 2.0: AU_STATE, CA_PROVINCE, CA_US_PARK,
  CN_PROVINCE, CQZ, DX_US_PARK, FI_KUNTA, GRIDSQUARE, IOTA, ITUZ,
  JA_CITY_GUN_KU, JA_PREFECTURE, RU_OBLAST, US_COUNTY, US_PARK, US_STATE;
  empty ones skipped), then the contact's values in this order: BAND,
  BAND_RX, CALL, FREQ, FREQ_RX, MODE, PROP_MODE, QSO_DATE, QSO_TIME,
  SAT_NAME (empty ones skipped). Each value is trimmed; the whole string is
  made upper case. The date is `YYYY-MM-DD`, the time `HH:MM:SSZ`. MODE is
  LoTW's mode after the mapping in B3 (FT4, not MFSK).
- **The signature**: SHA-1 of that string, signed with the certificate's
  RSA private key, PKCS #1 v1.5 (OpenSSL's `EVP_SignInit(EVP_sha1())`).
  TQSL makes **1024-bit** keys (`tqsl_new_rsa_key(1024)`), so a signature
  is 128 bytes, written in base64. This kind of signature has no random
  part: the same key and text always give the same bytes, which makes it
  easy to test against OpenSSL.
- The ARRL's page describes specification 1.0 and says the signature covers
  "SIGNDATA with a timestamp"; the current source signs with 2.0 and adds
  no timestamp. **The source is what TQSL sends today; the page is older.**
  The spelling of the signature tag, the tSTATION field names and the
  CERTIFICATE layout must be settled by comparing with a file the owner
  makes with real TQSL (B4.7), not from this text.
- **Compression**: TQSL writes with zlib at level 9. A gzip file whose
  blocks are "stored" (not compressed) is still a valid gzip file and needs
  only a CRC-32, which the firmware has; no compressor is needed. That
  LoTW's server reads one is expected (any gzip reader does) but is **not
  confirmed** until the real test.
- **Upload**: B2's first row. One POST, one file part `upfile`, no login.
  "accepted" means the file was taken into LoTW's queue; each contact's
  fate shows up later in the report (`qso_qsl=no`).
- TQSL refuses, and so must the radio: a call that is not a call; a date
  outside the certificate's QSO date range; an expired certificate; a
  `PROP_MODE` outside LoTW's list; SAT without `SAT_NAME`, or `SAT_NAME`
  without SAT; a mode LoTW does not know; zones that do not fit the DXCC
  entity.

#### B4.3 The certificate, the key and the station location

- The key is made by TQSL on a computer when the certificate is requested;
  the ARRL sends the certificate back as a `.tq6` ("TQSL generates a
  private key and a public key. It stores the private key in the user's
  computer", https://lotw.arrl.org/lotw-help/developer-pki/). TQSL then
  saves the pair as a **`.p12`** file (PKCS #12). That file is what the
  ham loads into the radio: B5 has every step. A PC is needed **once**,
  and again at each renewal.
- Inside the `.p12`, TQSL encrypts with AES-256-CBC by default
  (`DEFAULT_OLDCRYPTO false` in `apps/tqsl_prefs.h`); a preference for
  Apple's Keychain uses triple DES for the key and 40-bit RC2 for the
  certificate (`openssl_cert.cpp`, the export function). Support the
  default in the release; answer the old kind with a plain message ("save
  it again with the old-format preference off") and add it later.
  OpenSSL's default of 2048 password rounds applies, which is few: a
  `.p12` is only as safe as its password is long.
- The certificate carries the call sign, the DXCC entity and the range of
  QSO dates it may sign. "Callsign Certificates are valid for 3 years"
  (https://lotw.arrl.org/lotw-help/expiration/).
- **Several calls** (the home call, a former call, a DX or club call): one
  certificate each. A contact's `STATION_CALLSIGN` and date pick the
  certificate. A contact with no matching certificate is held, with the
  reason shown.
- **Station location** is per contact, not per file: the radio writes a new
  tSTATION record whenever the location changes. Each logged contact keeps
  `MY_GRIDSQUARE` (from the GPS at that moment), `MY_STATE`, `MY_CNTY`,
  `MY_CQ_ZONE`, `MY_ITU_ZONE`, `MY_IOTA`, `MY_DXCC` (TQSL reads exactly
  these to override a station location, "A highy useful feature for
  mobile, rover and portable operations" as the ARRL's page spells it).
  The radio keeps **location profiles** (Home, and any number of named
  portable ones); a profile can take its grid from the GPS, but the state
  and county are picked by the operator, because the radio has no county
  map. A grid on a line or corner is `MY_VUCC_GRIDS`. The other station
  gets WAS credit only if the state is there, and VUCC credit only if the
  grid is.

#### B4.4 Keeping the key safe on an IC-705

What is at stake, in the ARRL's words
(https://lotw.arrl.org/lotw-help/certificatesecurity/): "If a Callsign
Certificate is discovered to have been compromised, all contacts submitted
with that Callsign Certificate will be removed from LoTW, all confirmations
generated by those contacts will be invalidated, and all award credit
generated by those confirmations will be revoked." A user who lets that
happen "may lose their privileges of using LoTW".

The radio has no protected store that the firmware uses today: settings,
the Wi-Fi password and everything else live on the SD card, which any
computer reads. So the rules are:

1. **The radio never writes the key in the clear.** On the card the key
   exists only sealed: in the radio's own sealed file (B5.4, step 6), made
   from the `.p12` the ham loaded. The passphrase is never written.
2. **The passphrase is typed on the radio to unlock**, and the open key
   stays in RAM only: until the upload ends, the page closes, 10 minutes
   pass, or power goes off, whichever is first; then it is overwritten.
   Setting: "ask every time" (default) or "keep until power off". There is
   **no "remember always"** in the first release. Unattended sync and a
   key that is safe on a removable card cannot both be had.
3. **What someone with the card gets**: the sealed file, and the freedom
   to guess its passphrase on fast hardware. The sealing uses a slow
   key-stretching step (about a second on the radio per try, B5.4), so a
   passphrase of four or five random words, or 14 mixed characters, holds;
   a short PIN does not (B5.4 says what a PIN is worth). Someone with the
   card **and** the passphrase has the key.
4. **No other way out**: B5.7 lists every door and how each is shut.
5. **A self-check after every signature** (verify it with the public key
   before it is written). It costs almost nothing and stops a known attack
   in which one faulty signature gives the key away.
6. **If the card is lost**: e-mail `LoTW-help@arrl.org` the same day
   ("If you know of compromised callsign certificates ... please alert LoTW
   staff") and request a new certificate in TQSL. The exact steps the ARRL
   takes were **not confirmed**. The manual must say this in a box.

Two ways to have LoTW with **no key on the radio**, to offer beside it:

- **Through the PC companion** (`tools/shackbox-sync`, already built on the
  PC side): the key never leaves the PC.
- **Through Club Log**, the ARRL's listed Trusted Partner: the radio
  uploads to Club Log, and Club Log, holding the operator's certificate
  under the partner rules, sends to LoTW. No PC and no key on the radio.
  Whether Club Log does this for every user today, and how it is set up:
  **not confirmed** (its help pages could not be read today).

#### B4.5 What the repo has, and what is missing

There is no TLS or general crypto library on the ARM: TLS is done inside
the Wi-Fi module (a TI CC3120, `firmware/src/wifi/nwp.c:2`).

| Have | Where |
|---|---|
| SHA-256, HMAC-SHA-256 | `crates/awards/src/sync/sha256.rs` |
| SHA-512, Ed25519 (checking only) | `crates/update/src/sha512.rs`, `ed25519.rs` |
| MD5 | `crates/winlink/src/md5.rs`, `crates/iax2/src/md5.rs` |
| CRC-32 | firmware `lib` (`crc32`), `crates/morse_trainer/src/util.rs` |
| URL encoding, a redactor that masks secrets, request bodies | `crates/awards/src/sync/upload.rs` |
| Random bytes | the Wi-Fi module's generator, as the web login uses (`firmware/docs/WEB_LOGIN.md`) |

| Missing | Rough size (opt-level "s") |
|---|---|
| SHA-1 | 1 kB |
| Big-number arithmetic, the RSA private operation (with the CRT values the `.p12` holds) and the public one (the self-check), PKCS #1 v1.5 padding | 3 to 4 kB |
| AES-256-CBC, both directions (reading the `.p12`, sealing the radio's copy) | 3 kB |
| PBKDF2 (HMAC-SHA-1 and HMAC-SHA-256) and PKCS #12's own key derivation for its check value (SHA-1 and SHA-256) | 1 to 2 kB |
| An ASN.1 DER reader; PKCS #12 (the encrypted key bag and the certificate bag); the little of X.509 needed (call, dates, serial, issuer, the ARRL's extra fields, the public key) | 4 to 6 kB |
| Base64 both ways, the gzip wrapper (stored blocks), the record writer | 2 kB |
| An HTTPS POST builder (form and multipart), shared by every service | 1 kB |

About **14 to 20 kB of code** in all, **under 16 kB of RAM** while signing
and none when idle (the `.p12` is 3 to 6 kB; the key and its scratch under
4 kB; records are streamed to the card a sector at a time). On a 400 MHz
Cortex-A9 a 1024-bit RSA signature is two 512-bit exponentiations: an
estimated **10 to 40 ms a contact** in plain Rust, so 100 contacts in 1 to
4 seconds. These are estimates to be measured on the radio, not results.

#### B4.6 Wrong clock, retries, duplicates, a partial upload

- **Clock.** Every contact records where its time came from (C1.5). A
  contact with a typed or coasting time is held from every automatic upload
  until the operator has looked at it: LoTW matches within 30 minutes
  only. Signing needs today's date to check the certificate: with no GPS
  and no network time the radio refuses to sign and says why.
- **Batches.** At most 200 contacts or 64 kB a file. The file is written to
  `\SHACKBOX\LOGS\TQ8\Tyymmddn.TQ8` **before** it is sent and kept after.
  States, in an append-only journal: BUILT, SENT, ACCEPTED, REJECTED,
  UNKNOWN (sent, no answer).
- **No answer** (the link dropped): UNKNOWN. If the LoTW password is set
  and the link is checked, ask the report what arrived. Otherwise send the
  **same file** again once, not sooner than an hour later; after that it
  waits for the operator. An ACCEPTED file is never sent again.
- **Duplicates.** A contact goes to LoTW once per revision. An edit that
  changes the call, band, mode, time, path or location makes a new revision
  and one more upload; any other edit does not.
- **Rejected.** Show the server's own message (`.UPLMESSAGE.`), stop, and
  do nothing more without the operator.
- **What the screen shows**: waiting; sent; accepted by LoTW (the file);
  in LoTW (seen in the report); confirmed; held, with the reason for each
  ("no certificate for Q0ABC/P", "time not checked", "via repeater: not
  sent to LoTW").

#### B4.7 Tests

- **Known answers** for each new primitive: SHA-1 (FIPS 180), PBKDF2
  (RFC 6070), AES-256-CBC (NIST SP 800-38A), RSA signature (a fixed key
  and text against OpenSSL's output).
- **A made-up key**: a 1024-bit RSA key and a certificate for a made-up
  call (a `Q` prefix, which no country issues), made by OpenSSL, committed
  as test data and named as such. The radio code's signature must equal
  `openssl dgst -sha1 -sign` byte for byte, and
  `openssl dgst -sha1 -verify` must pass on the file's own SIGNDATA,
  exactly as the ARRL's page shows.
- **The file**: equal to a golden text; `gzip -dc` reads it; every refusal
  in B4.2; two locations in one batch; a satellite contact; a repeater
  contact left out and counted.
- **Secrets**: search every byte the tests print or write for the test key
  and passphrase.
- **On the radio**: time for 100 signatures; heap and stack margins; pull
  the card during a write; power off while unlocked (nothing on the card).
- **One real test, by the owner only**: (1) on the PC, sign three real
  contacts with TQSL and keep the file; run ShackBox's host tool on the
  same contacts with the same `.p12`; unpack both and compare: the
  signatures must be identical and the text must differ only in the
  identity line. (2) Upload ShackBox's file for two or three new real
  contacts and look for them in the LoTW account. Record both in
  `docs/cloud/`. Until then the feature says "not tried against LoTW".

#### B4.8 eQSL, QRZ and Club Log from the radio

These need a login or a key, and no signature (B2). They are easier than
LoTW and less dangerous: a stolen QRZ key or eQSL password lets someone add
bad records to one logbook until the operator changes it on the service's
site; it does not undo award credit. So they may be **stored** on the
card, as the Wi-Fi password already is, masked on every screen, left out of
the bug bundle and of any file the radio sends, never logged; with an
option to seal them under the same passphrase as the key. Their gate is
different: **each sends its secret over the link, so each waits for a
checked TLS link (issue #108)**; QRZ needs the operator's paid
subscription for INSERT; Club Log needs the program's API key and its
answer on open source.

#### B4.9 Verdict

**Do it on the radio.** It is under 20 kB of code, a second or two of work
per hundred contacts, no password on the network, and it fits the ARRL's
own model of a key held on the operator's own device. **Ship it OFF**, with
the passphrase asked each session, the three refusals above (no stored
passphrase, no clear key on the card, no upload of repeater contacts),
the PC companion and Club Log as the no-key choices, and only after two
things only the owner can do: a note to the ARRL, and the one real upload.
The reason for caution is the cost of a lost key, which is the operator's
whole LoTW record, not a doubt about whether the radio can do the sums.

### B5. Loading the ham's own certificate onto the radio

The owner's requirement: every ham needs an easy way to load their own
certificate. This part is the whole of it: the ways in, the screens, the
TQSL steps for the manual, every wrong turn, and the tests. Its work order
is `cloud/b4-log-cert`.

#### B5.1 The ways in, compared

First the question that decides it: **is the radio's web page encrypted?
No.** It is plain HTTP on port 80 (`firmware/src/wifi/web.c`).
`firmware/docs/WEB_LOGIN.md` says so under "Limits": "Plain HTTP is not
encrypted. ... an eavesdropper on the same network who sees the POST body
or the cookie can still act as the page. HTTPS on the radio is a separate,
larger piece of work". What the page does have (read on beta4):

- a login: `POST /login` with the console password, answered with a cookie
  of 16 random bytes that lasts 8 hours and lives only in RAM
  (`firmware/src/wifi/web_sess.h`, `web.c:818`);
- checks that a request comes from the radio's own page and names the
  radio (`firmware/src/wifi/web_guard.h:6-20`), and a page that is closed
  altogether until a console password is set (`web_guard_open`);
- one upload route today, for the HAMCLOCK page's solar files
  (`POST /hamclock/solar`, `web.c:1028-1090`): the pattern to copy;
- a **web keyboard** (`/kbd`, `firmware/docs/WEB_KEYBOARD.md`): keys typed
  in a browser go into the text field open on the radio. A password field
  shows as stars on the page (`WK_PASSWORD`, `firmware/src/app/web_kbd.h:56`)
  but its keys still cross the network in the clear;
- pictures of the screen: `/screen` on the page, and `--shot` in the USB
  tool.

Three things follow. The web page may carry **only the file**, which is
sealed by its own password. The certificate password must be typed on the
radio's own screen, and that field must **refuse the web keyboard** (a new
mark beside `WK_PASSWORD`). And screen pictures must go blank while it is
typed.

| Way in | What the ham does | What crosses the air or a wire | To build | Weak point |
|---|---|---|---|---|
| **The radio's web page** (phone or PC on the same Wi-Fi) | On the radio: LOAD NEW > FROM THE WEB PAGE. In a browser: open the address the radio shows, log in, pick the `.p12`. | The `.p12`, still sealed by its TQSL password, over plain HTTP on the ham's own Wi-Fi. Never the password. | One page, one upload route, the check in the browser (below) | Someone listening on the same Wi-Fi gets the sealed file and can guess at its password at leisure. Needs Wi-Fi and a console password set |
| **Copy to the SD card** | Radio off, card into the computer, copy the `.p12` into the `SHACKBOX` folder, card back, radio on: LOAD NEW > ON THE CARD. | Nothing | A file finder | The ham must take the card out (the radio runs from it, so it must be off). The file sits on the card until it is deleted |
| **The USB cable tool** (`firmware/tools/ic705_update.py NAME=FOLDER/NAME`, the same tool that updates the radio) | Start the tool, switch the radio on with the cable in; the file goes to the card; then as the card way. | The sealed file over the USB cable | Nothing in the firmware; a `ShackBox-Certificate.bat` beside the two that exist (`tools/windows`) | Needs Python and a restart into the boot stage's remote mode: fine for testers, not for every ham |

**Recommendation: the web page is the main way, the SD card the
fallback.** The web page is the only one a ham can use with the radio
running, from the computer where TQSL already has the file, or from a
phone. Its weak point is covered by the file's own password, on four
conditions:

1. **A `.p12` with no password is never sent.** The page checks this in
   the browser, before any byte leaves: it reads the file, works out the
   file's check value with an empty password (a small script of its own;
   the browser's built-in crypto is not offered to a plain-HTTP page), and
   if it matches it refuses and shows the TQSL steps. The radio checks
   again on arrival.
2. **The radio takes a file only while the operator has the LOAD screen
   open** (a 5-minute window, one file, 16 kB at most, past the login and
   the same-origin checks). At any other time the route answers "closed".
   Nobody on the network can push a file at an unattended radio.
3. **The file is held in RAM, never written to the card**, so there is
   nothing to delete afterwards.
4. **Not on an open (unencrypted) Wi-Fi network.** The radio knows how it
   joined; on an open network the web way is greyed out with the reason.

The card way needs no network and is the one to use at a club, in a hotel
or on any Wi-Fi the ham does not own. The USB tool stays documented for
those who already use it.

#### B5.2 How the ham gets the `.p12` from TQSL (for the manual)

The wording in quotes is TQSL's own (`apps/tqsl.cpp` at SourceForge
master, read 2026-12-25).

1. On the computer where TQSL holds your certificate, start TQSL and open
   the "Callsign Certificates" tab.
2. Click your call sign. It must be a working certificate: not expired,
   not replaced by a newer one.
3. In the Callsign Certificate menu choose **"Save Callsign Certificate to
   File..."**.
4. Choose where to save it. TQSL offers the name `<your call>.p12`.
5. TQSL asks: "Enter the passphrase for the certificate container file."
   and adds "Leave the passphrase blank and click 'OK' unless you want to
   use a passphrase." **Do not leave it blank.** Type a passphrase and
   remember it: you will type it once on the radio. Use letters, digits
   and signs that the radio's keyboard has (plain English keys).
6. Load the file into the radio (B5.1). When the radio says it has it,
   delete any copy you made on a phone or a memory stick. TQSL on your
   computer still has the certificate.

**A file with no password: refuse or warn?** TQSL suggests leaving it
blank, so many hams will arrive with one.
- **Over the web page: refuse**, in the browser, before it is sent. A
  key with no password must not cross a network.
- **From the card or the USB cable: warn, then take it.** The clear key
  is already on the card by the ham's own hand; refusing only leaves it
  there. The radio says "This file has no password: anyone who had this
  card could have copied your certificate", goes straight to sealing it
  under a passphrase, and then **overwrites and deletes the file without
  asking**, and says it did.

The preference for the old format (Apple Keychain) is off by default
(`DEFAULT_OLDCRYPTO false`); the name of its tick box in TQSL's
preferences was not read (not confirmed). A file saved with it on is
answered: "Saved in TQSL's old format. Turn that preference off and save
again."

#### B5.3 What is kept on the card

`\SHACKBOX\CONFIG\TQ8\`, up to 8 certificates:

- `Cn.CRT`: the certificate itself (public: call, entity, dates, serial)
  and the name of its location profile. Not secret, so the list of
  certificates shows without unlocking.
- `Cn.SEA`: the private key, sealed: a 16-byte random salt and a count of
  rounds, AES-256-CBC, and an HMAC-SHA-256 over the whole file. The key
  for both comes from the passphrase by PBKDF2-HMAC-SHA-256 with the count
  set so that one try takes **about one second on the radio** (to be
  measured; expected 50,000 to 150,000 rounds, against the 2048 of a
  `.p12`). The random bytes come from the Wi-Fi module's generator.
- Location profiles are the logbook's own (C1), in `LOCS.TXT`.

#### B5.4 The screens (480 x 272)

**0. The LOG SEND app > CERTIFICATES**

```
 CERTIFICATES                                     [ LOAD NEW ]
 Q0ABC    United States (291)   to 2029-03-14     [ DETAILS  ]
 Q0ABC/P  United States (291)   23 days left  !   [ REMOVE   ]
 Q0XYZ    former call           QSOs to 2019-06-30
                                                  [ return   ]
 Locked. The passphrase is asked when you send.
```

**1. LOAD NEW: where is the file?**

```
 LOAD A CERTIFICATE                                 step 1 of 6
 [ FROM THE WEB PAGE ]   phone or computer on this Wi-Fi
 [ ON THE CARD       ]   2 files found
 You need the .p12 file that TQSL saves:
 "Save Callsign Certificate to File..."             [ HELP ]
```

- ON THE CARD lists every `*.P12` in the card's top folder, `\SHACKBOX`,
  `\SHACKBOX\CONFIG` and `\IC-705` (name, size, date; `fat_dir`,
  `firmware/src/fs/fat.h:79`). Names are the short 8.3 ones
  (`Q0ABCL~1.P12`): a long name is found all the same. It also lists
  `.TQ6`, `.TQ5`, `.TQ8`, `.TBK`, `.PEM`, `.CRT`, `.KEY` files so that
  choosing one explains why it is the wrong file (B5.5).
- FROM THE WEB PAGE:

```
 WAITING FOR THE FILE                               4:32 left
 On a phone or computer on this Wi-Fi open
       http://192.168.1.50/cert
 Log in, then choose your .p12 file.
 The password is NOT typed there. You type it here.  [ CANCEL ]
```

  then "Received Q0ABC.p12 (3,412 bytes) from 192.168.1.23. [ CONTINUE ]".
  Nothing goes further without that touch on the radio.

**2. The file is looked at** by its content, not its name. A PKCS #12
file goes on; anything else stops with its message (B5.5).

**3. The TQSL password**, on the radio's own full keyboard (the one the
WLAN page uses, `firmware/src/app/wifi_ui.c:235`), shown as stars with a
SHOW key that works only while held:

```
 PASSWORD OF THE FILE (the one you typed in TQSL)   step 3 of 6
 [ ************_                         ] [SHOW]
 [ keyboard                                               ]
 Typed on the radio only. Web keyboard and screen pictures are off.
```

While this field is open: the web keyboard is refused (its page says
"Type this on the radio"), `/screen` and the screen-shot commands send a
grey picture with "hidden while a password is typed", and nothing typed is
logged. A wrong password: "Wrong password, or the file is damaged. Try
again." with no limit on tries (a limit protects nothing: the file can be
tried elsewhere) but a two-second wait.

**4. Is this your certificate?**

```
 IS THIS YOUR CERTIFICATE?                          step 4 of 6
 Call sign   Q0ABC            (your station call: Q0ABC, same)
 Entity      United States (291)
 QSOs from   2009-05-01       to  no end date
 Valid from  2026-03-14       to  2029-03-14  (3 years)
 Serial      123456    Issued by  ARRL Logbook of the World
                              [ YES, THIS IS MINE ]  [ CANCEL ]
```

Checks here, each with its message in B5.5: expired; not yet valid; a call
that is not the radio's station call; an issuer that is not the ARRL's
(a test certificate); a certificate for a call already loaded (replace).
The radio's date must be good (GPS or network time): with no time it says
"Date not known: cannot check the dates now" and lets the ham go on, with
the certificate marked "dates not checked" until the radio has a time.

**5. Station location**

```
 WHERE ARE YOU TRANSMITTING FROM?                   step 5 of 6
 Profile [ Home          ]    Grid  [ FN42 ] from GPS   [TYPE]
 State   [ MA  v ]            County [ Middlesex    v ]
 CQ zone [ 5 ]  ITU zone [ 8 ]   IOTA [        ]
 [x] Take the grid from the GPS for each contact
                                         [ SAVE ]  [ return ]
```

The entity comes from the certificate and cannot be changed. The grid is
the GPS's when it has a fix, else typed. State from a list for the entity
(for the USA the 50 states and DC); county from a list for that state (a
card file, spelt as LoTW spells them; optional); the zones are preset from
the state and shown for the ham to confirm. A blank state gets a note:
"Without the state the other station gets no WAS credit." More profiles
(a park, a second home) are added later on the logbook's LOCATIONS page.

**6. Seal it**

```
 PROTECT YOUR CERTIFICATE ON THIS CARD              step 6 of 6
 [ PASSPHRASE ]  12 or more characters. Safe if the card is lost.
 [ PIN        ]  6 or more digits. Quick, but NOT safe if the
                 card is lost: see HELP.
 [ SAME AS THE FILE'S PASSWORD ]   (offered when it is long enough)
 Asked when you send to the ARRL logbook.            [ HELP ]
```

- **Passphrase** (the default): typed twice, 12 characters at least; the
  screen suggests four or five plain words.
- **PIN**: an honest warning first, which must be accepted: "A PIN stops
  someone who picks up your radio. It does **not** protect the certificate
  if the card is lost or copied: a computer can try every PIN in minutes.
  If you lose the card, treat the certificate as stolen and tell the ARRL."
  The radio has nothing secret of its own that is not on the card, so
  nothing better can be said of a PIN today. (A way to make a PIN strong
  is in B5.8; it is a question for the owner.)
- Then the radio seals the key, checks it by signing and verifying a test
  line, wipes the open key from RAM and says:

```
 DONE                         Certificate for Q0ABC is ready.
 Valid to 2029-03-14. Location: Home, FN42, MA.
 Delete Q0ABC.P12 from the card?  The radio has its own sealed copy,
 and TQSL on your computer still has the certificate.
                          [ DELETE (recommended) ]  [ KEEP ]
```

  Delete means: overwrite the file with zeros, then remove it
  (`fat_write`, `fat_delete`, `firmware/src/fs/fat.h:16,24`). The help text
  is honest that a memory card may keep old data in places a program
  cannot reach, which is one more reason for the file's own password. A
  file that came by the web page was never on the card: this question is
  not asked.

#### B5.5 Everything that can go wrong

| Case | How the radio knows | What it says and does |
|---|---|---|
| Wrong password | The file's check value does not match | "Wrong password, or the file is damaged." Try again |
| Password with letters the radio cannot type | The ham cannot enter it | HELP: "Save the file again in TQSL with a password of plain English letters and digits" |
| No password | The check value matches an empty password | Web page: refused in the browser. Card: warned, sealed, file destroyed (B5.2) |
| A `.tq6` | Text with TQSL's certificate tags | "This is the certificate the ARRL sent you. It has no private key. Load it into TQSL on the computer that made the request, then save a .p12 there." |
| A `.tq5` | Text with `TQSL_CRQ_` tags | "This is a request to the ARRL, not a certificate." |
| A `.tq8` or a TQSL backup | A gzip file | "This is a signed log (or a TQSL backup), not a certificate. In TQSL use Save Callsign Certificate to File." |
| A `.pem`, `.crt`, `.cer`, `.key` | `-----BEGIN` or a lone certificate | "The radio needs the .p12 file that TQSL saves." |
| Old-format `.p12` | Triple DES and RC2 inside | "Saved in TQSL's old format. Turn that preference off and save again." (until the old format is added) |
| Too big, cut short, not a `.p12` at all | Size over 16 kB, or the structure does not read | "Not a certificate file." Never a crash |
| **Expired** | Today is after "valid to" | Not loaded. "This certificate ended on 2026-03-14. Renew it in TQSL, then load the new file." |
| **Not yet valid** | Today is before "valid from" | Both dates shown with the radio's own date and where it came from: the usual cause is a wrong clock. Loaded, but nothing is signed until the date is right |
| **Replaced by a newer one** | Not known to the radio from the file alone. TQSL asks the ARRL (`https://lotw.arrl.org/lotw/crl?serial=`, in `apps/tqsl_prefs.h`) | A CHECK WITH THE ARRL key on DETAILS, when on line: it sends the serial number only. The form of the answer is **not confirmed** |
| **A certificate for another call** | The call differs from the radio's station call | "This certificate is for Q0XYZ. Your station call is Q0ABC. Only contacts logged as Q0XYZ will be signed with it." Allowed: it is how a former call or a club call is loaded |
| **Several certificates** | | Up to 8. For each contact the radio takes the one whose call is the contact's `STATION_CALLSIGN` and whose QSO dates cover it; if two fit, the one that ends later. None fits: the contact is held and says so |
| A portable call (`Q0ABC/P`, `KH6/Q0ABC`) | | Needs its own certificate, as in TQSL. The held contact says "no certificate for Q0ABC/P" |
| **Renewal** | "valid to" is near | TQSL itself warns from 60 days ("Once a day on startup, TQSL will inform you if a Callsign Certificate will expire within 60 days", https://lotw.arrl.org/lotw-help/expiration/). The radio: a "!" on the CERTIFICATES line from 60 days, and a note at start-up and before each send **from 30 days**: "Your certificate for Q0ABC ends in 23 days. Renew it in TQSL on your computer, save the new .p12 and load it here." Never more than once a day |
| **Replace** | A certificate for the same call and entity is loaded again | "Replaces the certificate valid to 2026-03-14 (serial 123456)?" On yes the old sealed file is overwritten and removed. An older one for a different range of QSO dates (a former call) is kept |
| **Remove** | REMOVE on the list | Asked twice. The sealed file is overwritten and removed. "This does not cancel the certificate at the ARRL. If you think someone copied it, write to LoTW-help@arrl.org." |
| Forgotten passphrase | | Nothing recovers it. REMOVE, then load the `.p12` again |
| The card is replaced or reformatted | | The certificate is gone with it. Load the `.p12` again: which is why the ham keeps TQSL on the computer |
| No console password set | `web_guard_open` | FROM THE WEB PAGE is greyed out: "Set a console password first (WLAN Set), or use the card." |

#### B5.6 Can a ham with no PC ask for a certificate from the radio?

**Not in this release, and not without asking the ARRL first.** It can be
done in principle. TQSL's request is a published kind of file (`.tq5`):
ADIF-like fields (`TQSL_CRQ_PROVIDER`, `..._EMAIL`, `..._ADDRESS1`,
`..._CITY`, `..._STATE`, `..._POSTAL`, `..._COUNTRY`, `..._DXCC_ENTITY`,
`..._QSO_NOT_BEFORE`, `..._QSO_NOT_AFTER`) around a standard certificate
request signed with the new key (SHA-256), and for a renewal a signature
by the old certificate (`TQSL_CRQ_SIGNATURE`, with the old certificate's
issuer and serial) (`src/openssl_cert.cpp`, `tqsl_createCertRequest`).
The ARRL's upload address takes a `.tq5` as it takes a `.tq8` ("the .tq5
or .tq8 payload being uploaded is self-authenticating"). The radio would
have to make a 1024-bit key (a few seconds; the Wi-Fi module gives the
random numbers), and read the `.tq6` that comes back.

Why it stays on a PC for now:

1. **The ARRL's own word** is that a program that manages certificates
   should do it through TrustedQSL (B4.1). Signing with a key the ham
   brings is one thing; making requests to the ARRL's staff is another.
   Ask before building.
2. **It cannot be tested** without sending real requests to the ARRL, each
   of which a person there may have to handle. A made-up call cannot go
   through.
3. **The rest still needs a browser and e-mail**: the ARRL checks who the
   ham is (for a first US certificate a password sent by post to the
   licence address, entered on the LoTW web site; documents for others)
   and sends the `.tq6` by e-mail. This process is common knowledge but
   was **not confirmed** from an ARRL page today.
4. **The only copy of the key would be on a removable card.** A dead card
   would mean a new request.
5. **Name, address and e-mail** would be typed into, and kept by, the
   radio.

What a ham with only a phone can do today: nothing through TQSL, which
runs on Windows, macOS and Linux only. TaffyQSL on Android says it keeps
certificates and keys; whether it requests them was not read. A **renewal
from the radio** is the realistic second step (signed by the old
certificate, no post, the same two files), after the ARRL has answered.

#### B5.7 The key and the passwords never leave the radio

| Door | Today | What is added |
|---|---|---|
| The console and USB tool's `get` | Refuses `WIFI.TXT`; over Wi-Fi only the log (`firmware/tools/ic705_update.py` header; `firmware/src/app/update_cmd.c:265`) | Refuses everything in `CONFIG\TQ8` and any `*.P12`, on USB too. A test for each |
| The web page | No route reads a file off the card | The new route only takes a file in. No route lists, reads or removes certificates |
| The web keyboard | Types into any open field, password fields as stars | A "radio only" mark: such a field takes no web keys at all |
| Screen pictures (`/screen`, `--shot`, the bug bundle's `SCREEN.BMP`) | Show whatever is on the LCD | Grey while a "radio only" field is open |
| The bug report and bundle | "never has a file's contents in it" (`firmware/src/app/bug_report.h:15`); the settings copy is written with secrets zeroed (`docs/BUG_BUNDLE.md`) | Nothing of `CONFIG\TQ8`; the card listing leaves the folder out; `tools/bug_scrub.py` learns the two file kinds and fails a bundle that has one |
| The log (`LOG.TXT`) | Passwords masked | Key, passphrase and PIN are held in a type that prints as `***`; the certificate's call and serial may be logged, nothing else |
| Backups | The ham copies the card's folders to a computer (`docs/BACKUP.md`) | The radio itself makes no backup that holds `CONFIG\TQ8`. `docs/BACKUP.md` gains a line: the sealed file in a card copy is as private as the `.p12` |
| The online update and the setup tool | Never touch settings (`firmware/src/app/update.h:6`) | The same for `CONFIG\TQ8` |
| The PC companion and the Field Day network | | Never carry it; the protocol has no message for it |
| RAM | | The open key and what was typed are overwritten after use, on a time-out, when the page closes and before a restart |
| The settings file | | Holds no part of it: only "which certificate, ask every time or keep until power off" |

#### B5.8 Making a PIN worth something (later; a question for the owner)

A PIN can only be safe if part of the secret is **not on the card**. The
Wi-Fi module (a CC3120) has its own small storage, where issue #108 means
to put the root certificates. A 32-byte random number made once and kept
there, mixed into the sealing, would mean a card alone opens nothing: the
thief would need the radio as well. The price: ShackBox would write to the
Wi-Fi module's storage (today it writes nowhere but the card), a module
update or reset could wipe it (then the ham loads the `.p12` again), and
none of it has been tried on a radio. Whether this firmware can reach that
storage is **not confirmed**. If the owner wants a short PIN to be the
normal way, this is the work that makes it honest.

#### B5.9 Tests (made-up certificates only)

Test data is made by OpenSSL in a script that is committed with it: a
made-up authority ("ShackBox TEST CA, not the ARRL"), certificates for
made-up calls with a `Q` prefix, the ARRL's extra fields filled the way
TQSL's source names them (call sign, QSO date range, DXCC entity). **No
real certificate, key or call is ever in the repo or in a test.**

- `.p12` reader: AES form with SHA-256 and with SHA-1 check values; the
  old form (answered with its message); no password, in both ways OpenSSL
  writes one; right and wrong password; a password of 1 and of 64
  characters; cut at every byte; 10,000 random corruptions: never a crash,
  never part of a key.
- File kinds: one of each wrong file in B5.5 gives its own message.
- Certificate: expired; not yet valid; no good date; another call; an
  issuer that is not the ARRL's; two for one call with different QSO
  dates: the right one is picked for 20 example contacts.
- Sealing: seal and open again; one changed byte anywhere is refused; a
  wrong passphrase is refused; a PIN cannot be set without the warning
  accepted; the count of rounds is at least the floor.
- Replace and remove: the old file's bytes are zeros before it goes
  (checked on a card image).
- Web: the route answers "closed" with no window open, without the login,
  from another origin, over 16 kB, and for a second file; the page's
  script refuses a no-password file (run under node, as `web/test` does)
  and sends a good one; nothing is written to the card image.
- Doors: `get` of each file is refused; the web keyboard gets nothing into
  the field; the screen picture is grey; the bug report and a bundle hold
  nothing; every output of the whole test run is searched for the test
  key, password, passphrase and PIN.
- Screens: each step in the simulator, in English and Japanese.
- Transmit: `tools/test_tx_paths.py` as strict as before.
- **On the radio, by the owner, with a made-up certificate first**: the
  whole flow both ways in; typing a 14-character passphrase on the touch
  screen is bearable; time to open the seal; power off at each step leaves
  no open key on the card. Only then his own certificate (B4.7).

---------------------------------------------------------------------------

## C. The design

### C1. One logbook for the whole radio

#### C1.1 Files (all in `\SHACKBOX\LOGS\BOOK`)

| File | What | Rule |
|---|---|---|
| `LOG.ADI` | Every contact, ADIF 3.1.8, one record per line, ended `<EOR>` CR LF. | **Append only.** Readable by any logging program as it is. |
| `LOG.STA` | Status lines: uploads, confirmations, time checked. `S|id|rev|service|state|yyyymmdd*HH` | Append only. Keeps `LOG.ADI` from growing with every status change. |
| `LOG.IDX` | 16 bytes a contact: file offset, call hash, date, minute, band, mode, flags. | A cache. Rebuilt from `LOG.ADI` when missing, short, or its check fails. |
| `CALLS.IDX` | Call hash sorted, with a band-by-mode-group bitmap. | A cache, for "worked before?" with a few sector reads. |
| `NEEDED.BIN` | The award state (worked and confirmed sets), a filter of all calls worked, the id it is good through, a CRC. | A cache. If it is missing or older than the log the flags say "log not indexed", never a wrong answer. |
| `LOG.BAK`, `LOGyymmdd.ADI` | The copy before a tidy; dated backups. | Never deleted by the radio. |

Each record carries three fields of ours: `APP_SHACKBOX_ID` (a number that
only rises: the one the sync protocol in `docs/LOGSYNC.md` already uses),
`APP_SHACKBOX_REV` (0, then 1, 2 ... for each edit), and
`APP_SHACKBOX_CK` (8 hex digits: CRC-32 of the record's bytes before this
field), written last before `<EOR>`.

- **Power loss**: a record is one `fat_append` (`firmware/src/fs/fat.h:21`)
  of under 512 bytes. A cut can lose only the record being written. On
  reading, a record with no `<EOR>`, a bad check, or a length that runs
  past the line is skipped and counted, and the next write starts on a new
  line: the same rule `contest_card.c` follows today
  (`contest_card.h:4-12`). Another program's file has no check field: such
  records are accepted when they parse whole.
- **Edit**: append the whole record again with the same id and the next
  revision; the highest revision wins. **Delete**: a record with
  `APP_SHACKBOX_DEL` Y. Nothing is ever rewritten in place.
- **Tidy** (a menu action, never automatic): write `LOG.NEW` with only the
  winning revisions, check it, rename `LOG.ADI` to `LOG.BAK` and `LOG.NEW`
  to `LOG.ADI` (`fat_rename`, `fat.h:28`). A cut at any step leaves one
  good file.

#### C1.2 Capacity and RAM

An average record is about 220 bytes: **50,000 contacts are 11 MB** on the
card, and the index 800 kB. Neither may sit in the main program's RAM
(about 1.4 MB free). So:

- **The main program** holds only what every page needs at once: a queue of
  16 records waiting for the card (4 kB, as CONTEST does), the award state
  (the tracker, about 34 kB), a compact prefix table (about 45 kB: see
  C2.5), and a filter of calls worked (32 kB for 25,000 calls at under 1 %
  false "maybe"). About **115 kB, from the heap, only while "needed flags"
  is ON**. To be measured; `RAM_MARGIN` is not touched.
- **"Worked this call before?"** is answered by the filter when the answer
  is "never" (instant, no card), and otherwise by `CALLS.IDX` on the card
  through the card's own task, never on the audio path; the last 64 answers
  are cached.
- **The LOG app** (a card app, with its own memory) does the heavy work:
  browse, search, edit, import, export, tidy, backup, and rebuilding the
  caches. Reading 50,000 records to rebuild takes on the order of tens of
  seconds (to be measured).

#### C1.3 The entry screen

One card, the same from every page, 480 x 272:

```
 CALL [K1ABC      ]  DUPE? 20M FT8 2026-11-02          [ SAVE ]
 20M 14.074.00  FT8      18:05:22 UTC (GPS)            [ PATH ]
 RST S[-08] R[-12]  GRID[FN42]  ST[MA?]  NAME[      ]  [ MORE ]
 NEW STATE on 20M Digital  (+2)                        [return]
 PATH: Direct   PWR 5 W   LOC: Home FN42 MA
```

- Filled in for the operator: band, frequency, mode and submode from the
  radio or the app; UTC and where it came from; reports; grid; the park or
  summit; power; the location profile; the path.
- **PATH** steps through Direct, Repeater, Internet, Satellite (then the
  satellite's name). It is preset from what the radio is doing: a repeater
  shift or DR repeater set gives Repeater; a hotspot, reflector, room or
  terminal mode gives Internet; the SAT app gives Satellite; otherwise
  Direct. The operator can change it. It becomes `PROP_MODE` (RPT,
  INTERNET, SAT, or none).
- The fourth line is the NEEDED answer for exactly what will be saved, and
  it changes as PATH or the mode changes: turn PATH to Repeater and it
  reads "Via repeater: counts for no award". **MORE** has state, county,
  IOTA, SIG and SIG_INFO, their park or summit, comment.
- A dupe (same call, band, mode group, UTC day) is shown and still saved,
  as CONTEST does: it happened.

#### C1.4 One-touch logging from every mode

One function, `qso_offer(draft)`, opens the card filled in; one function,
`qso_save(record)`, is the only writer.

| From | Draft filled with | When |
|---|---|---|
| FT8, FT4 | call, grid, both reports, exact time of the 73 | Offered when RR73 or 73 is sent or heard; setting "log FT8 without asking", OFF by default |
| JS8, PSK, RTTY, Olivia, Hell, FreeDV, SSTV and other card apps | whatever the app knows, through `kit_out_log` (already there) | A LOG key in each app; the record goes to the one logbook, not `APPLOG.ADI` |
| CW | call and RST from the CW contact helper or the skimmer's picked station | LOG key |
| SSB, AM, FM | nothing but the radio's state; the call is typed | LOG key on the main screen's menu |
| D-STAR, DMR, C4FM, P25, NXDN, M17 | the call from the last call received (D-STAR "MY" call; DMR ID through the ID file), the path from the radio's state | A LOG key on the RX HISTORY's rows and the call card |
| DX cluster, POTA and SOTA spots, the map, a station's info page | call, frequency, mode, park or summit | A LOG key after tuning |
| POTA, CONTEST, FIELD DAY pages | their own contact | They keep their own files (their own rules and exports) **and** hand each contact to `qso_save` with `MY_POTA_REF`, `CONTEST_ID` and so on, so the logbook has everything once |

Old files (`APPLOG.ADI`, the POTA day files, CONTEST exports) are read once
by the LOG app's import, with the same double-entry check as any import.

#### C1.5 The time rule

1. GPS time when it is current (`timeset_ok`): source **G**.
2. Else network time, 6 hours old at most (`firmware/src/app/qso_ntp.h`, on
   `crates/sntp`; OFF until the owner turns it on): **N**.
3. Else the last good time of this power-on, carried on by the radio's
   tick: **H** (held), for at most 12 hours.
4. Else the operator types it: **M**.

The source is written in `APP_SHACKBOX_TSRC`. H and M contacts are saved
and marked "check time"; they are not uploaded by themselves until the
operator confirms them. A contact is never refused for want of a clock (a
change from CONTEST and POTA today), and never saved with a made-up time.

#### C1.6 Search, import, backup

- **Search** (LOG app): by call (through the index), date range, band,
  mode, "not confirmed", "not uploaded", park or summit.
- **Import**, so "needed" is right on the first day: the operator puts an
  ADIF file in `\SHACKBOX\LOGS\IMPORT`: a full export from their logger,
  or LoTW's own download (in a browser:
  `lotwreport.adi?qso_query=1&qso_qsl=no&qso_qsorxsince=1900-01-01&qso_qsldetail=yes`,
  which lists every contact LoTW holds, whether it is confirmed, and for
  confirmed ones the state, grid and zones). Two choices: **whole log**
  (records kept, given ids, marked as already uploaded to the services the
  file says) or **awards only** (nothing kept but the award state: for a
  log of 100,000 and more). A record equal to one already there (call,
  band, mode group, within 30 minutes) only adds confirmations. Records
  are read 4 kB at a time; a bad one is skipped with its line number.
  Which confirmations to trust from which file follows
  `docs/LOGSYNC.md` section 3 (LoTW marks only from a LoTW file, by
  default).
- **Backup**: `LOG.ADI` *is* the backup format. A dated copy on demand and
  before every tidy and import; the uploads themselves are a second copy.

### C2. The NEEDED engine

#### C2.1 What the operator sets

A page "Awards I am working on". Each award ON or OFF, with its own
choices:

| Award | Choices |
|---|---|
| DXCC | Mixed, Phone, CW, Digital, Satellite; each band; Challenge; 5-band |
| WAS | Mixed, Phone, CW, Digital, RTTY; FT8 / FT4 / PSK31 / JT65 stickers; each band; 5-band; Triple Play; Satellite |
| VUCC | 6 m, 2 m, 1.25 m, 70 cm, 23 cm, Satellite; FFMA |
| WAC, WAZ, WPX, IOTA | Mixed, by mode, by band ("rules not checked" shown for WAZ, WPX, IOTA) |
| POTA | hunter (new park), park to park, activator (the 10 count) |
| SOTA | chaser (new summit), summit to summit, activator (the 4 count) |
| WWFF | hunter (new reference), activator (the 44 count) |
| Any other programme | by `SIG` name: new reference |
| Grids on HF, counties, prefixes | optional extras, OFF |
| Wanted calls | the operator's own list |

Also: which confirmations each award accepts (default: LoTW or card for
the ARRL awards; eQSL never for them), "worked is enough" or "must be
confirmed", and the home location for the 50-mile and 200-km rules.

#### C2.2 The rule table

Each award is one row of data, not code:

- **unit**: entity, state, zone, continent, grid, IOTA group, reference,
  prefix;
- **bands that count**, and bands that never do (60 m for every ARRL
  award and WAC; HF for VUCC; anything but 6 m for FFMA);
- **mode classes**: CW, PHONE (SSB, AM, FM and **all digital voice**),
  DATA, IMAGE (SSTV, FAX), and named submodes for the WAS stickers;
- **path**: DIRECT only, or DIRECT and SAT as one (POTA, SOTA, WWFF), or
  SAT as its own award (DXCC, WAS, VUCC, WAC). RPT and INTERNET count for
  no row;
- **dates** (first day that counts, last day that counts);
- **confirmations accepted**;
- **location rule**: same entity, 50 miles, 200 km, none;
- **other**: cross-band allowed or not, land stations only, aeronautical
  and maritime mobile.

The engine takes a candidate (call, band, mode and submode, path, date,
and whatever is known of grid, state, zone, entity, reference) and for
each award that is ON answers one of:

- **does not count**, with one reason;
- **new** (never worked), **new on this band**, **new on this mode**,
  **new on this band and mode**;
- **worked, not confirmed**;
- **confirmed** (nothing to gain).

The reasons, as shown (English and Japanese):

- "Via repeater: counts for no award"
- "Via hotspot or reflector: counts for no award"
- "DV through a repeater: does not count for WAS"
  (the long form on the entry card, naming the award that would have gained)
- "Digital voice counts as Phone, not Digital"
- "60 m: no ARRL award counts 60 m"
- "Satellite: counts only for the Satellite award"
- "HF: VUCC starts at 6 m"
- "30 m: WAS Phone has no 30 m"
- "Before 2009: not Triple Play"; "Before 1975: not DXCC CW"
- "Confirmed by eQSL only: not accepted for this award"
- "From this location: outside your 50-mile WAS circle"
- "Ship or aircraft: not counted" ; "Cross-band: not for VUCC"
- "State not known" (the candidate may be new: see C2.6)

#### C2.3 Priority

Highest first; the operator may reorder, and switch any off:

1. A new DXCC entity (never worked on any band or mode).
2. A new CQ zone; a new continent.
3. A new state.
4. A new entity on this band (Challenge), or on this mode.
5. A new state on this band or mode (5-band WAS, Triple Play, a sticker).
6. A new grid on a VUCC band; an FFMA grid.
7. A new IOTA group.
8. A new park, summit or reference; park to park.
9. A new prefix.
10. Worked but not confirmed, when the station is a LoTW user (from the
    weekly list) and a confirmation would add something.
11. A wanted call.

One flag is shown, the highest, with "+n" when more apply; a touch shows
all of them and every "does not count" reason.

#### C2.4 How it is shown

Never colour alone. Each flag is **a letter, a shape and a colour**:

| Flag | Letter | Shape at the left edge | Colour (safe for the common colour-blind kinds) |
|---|---|---|---|
| New one | `E` entity, `Z` zone, `S` state, `G` grid, `I` island, `P` park, `T` summit, `X` prefix | solid bar | orange |
| New on this band or mode | the letter with `b` or `m` (`Eb`, `Sm`) | hollow bar | sky blue |
| Worked, not confirmed | `?` | dotted bar | yellow |
| Does not count | `-` | none; the reason on touch | grey |
| Worked and confirmed, or a dupe | none | none | dim text |
| Not sure (state guessed) | the letter with `?` (`S?`) | hollow bar | sky blue, never orange |

No red against green anywhere. The theme editor may change the colours;
the letters and shapes stay.

**Sound**: one short two-tone for a new one, a single tick for a new band
or mode, nothing for the rest. OFF by default. Never while transmitting,
never more than once per call in 10 minutes, never for a guessed state.

| Where | What is marked |
|---|---|
| FT8 / FT4 decode list, JS8 | each decoded call (entity from the call, grid from the message, state from C2.6); "CQ" lines first |
| CW skimmer | each call found |
| DX cluster and RBN spots | each spot (the DX CLUSTER app is another branch: it gets the same call to ask) |
| POTA and SOTA spot lists | the park or summit, and the activator's state for WAS |
| Map | worked, confirmed and needed shading (the AWARDS app's pages) |
| A station's info page | every award line for that station, with reasons |
| D-STAR / DMR / C4FM last heard and RX HISTORY | the flag for the path **as it is now**: on a repeater or hotspot every row reads "-" and says why; on simplex it is a real flag |
| The entry card | the full answer before saving |

#### C2.5 Call to entity, zone and continent

From AD1C's Country Files (`cty.csv`, MIT licence, already read by
`crates/awards`): `docs/cloud/awards.md` measured 63 kB of index plus 108
kB of text. For the main program make a packed table once (`CTY.BIN`:
sorted prefixes, 8 bytes each, about 45 kB) in the LOG app or the web
tool, and load that. The DX cluster crate's own small table is dropped in
favour of this one, so there is one answer everywhere.

#### C2.6 Where state and county come from when only a call is decoded

| Source | How sure | Shown |
|---|---|---|
| A LoTW confirmation for this call (state, grid from their station location) | Sure, for that day's location | `S` |
| Said in the contact: a contest or Field Day exchange, a POTA spot's location (`US-MA`), the operator typed it | Stated | `S` |
| The grid in the FT8 message, when the whole 4-character grid lies in one state | Likely | `S` |
| The grid, when it covers two or more states | A short list | `S?` and the states |
| A lookup of the call (QRZ or HamQTH, each with the user's own login; the info page's cache) or an FCC licence table on the card (public US data): the **mailing address** | Likely for a home station, wrong for a portable one or a moved licensee | `S?` |
| The digit in the call | Not used: a call's digit no longer says where the station is | |

Sound and the orange "new one" need Stated or better. Before saving, the
entry card shows the state with its source ("MA? from grid") and the
operator can correct it. After a LoTW confirmation the record takes
LoTW's state and grid, and the award counts follow.

**County**: only from an exchange, a typed entry, a lookup that returns
it, or LoTW. The radio cannot work it out. County awards are an optional
extra, OFF.

### C3. The upload queue

- **Offline first.** Saving a contact never waits for a network. Each
  service that is ON has its own line of contacts waiting, kept in
  `LOG.STA`.
- **Where it runs**: in a card app, LOG SEND, with its own memory. The
  operator opens its SEND page and sees each service work; the main
  program gains no network code and no key ever sits in its memory. With
  a passphrase asked each time, LoTW could not be sent unattended anyway.
  Sending in the background for the services that need no passphrase can
  follow the release.
- **States per contact, revision and service**: WAITING, SENT, DONE,
  REFUSED (with the service's words), HELD (with our reason). A contact is
  DONE once and never sent again unless a new revision changes a field
  that service uses.
- **Order of work when SEND is pressed** (Wi-Fi up, uploads ON): LoTW
  file first, then the others one contact at a time, one request at a
  time, with a pause between requests (1 s; Club Log and QRZ one contact a
  request).
- **Retries**: a network failure waits 1, 5, 30 minutes, then until the
  next power-on. A "no" from the service (bad login, bad key, blocked) for
  **any** contact stops that whole service until the operator opens its
  page: Club Log blocks addresses that keep sending bad logins.
- **No double uploads**: the state is written before the request (SENT)
  and after (DONE). A cut between the two leaves SENT: for QRZ and Club
  Log send again without REPLACE (a duplicate answer counts as DONE); for
  eQSL a duplicate is reported and counts as DONE; for LoTW see B4.6.
- **What is never sent**: a contact marked RPT, INTERNET, ECH or IRL goes
  to no award service by default ("log only"); the operator may allow it
  per service for a plain station log (QRZ, Club Log, Wavelog), never for
  LoTW. A held-time contact; a contact with no certificate; a contact from
  a card app that failed the ADIF check.
- **Every service is OFF until it is set up**, one switch each, plus one
  master switch. The first time, the page says what will be sent and to
  whom.
- **Secrets**: typed on the radio or loaded from a file the radio deletes
  after reading; kept on the card masked from every screen, console
  command, web page, log line and bug bundle; passed to the request
  builder for the one call; sent only on a TLS link the module has checked
  (`TCP_STREAM_TLS`, never `..._UNCHECKED`).
- **Never a transmission**: the queue, the signer and the pages name no
  transmit entry point; `tools/test_tx_paths.py` covers the new files as
  it covers CONTEST.

### C4. Acceptance tests

#### C4.1 By part

| Part | Passes when |
|---|---|
| Journal | 50,000 records written and read back equal; a cut at every byte of a record loses only that record; 10,000 random corruptions never panic and never yield a wrong record; edit and delete win by revision; tidy survives a cut at each step; a FAT image test as `test_contest_card.c` does |
| Index and caches | Rebuilt caches equal ones built step by step; a stale `NEEDED.BIN` is refused; "worked before" equals a plain scan for 5,000 random calls |
| Import | A 50,000-record file in under the measured budget, constant RAM; importing the same file twice adds nothing; LoTW's report marks confirmations; bad records reported by line |
| Time | G, N, H and M each written; H and M held from upload; no contact without a time |
| One-touch | Each row of C1.4 produces a record with band, mode, submode, path and time right, in the simulator; FT8 at RR73 |
| Rules | The table in C4.2, every cell |
| Flags | Each surface shows the letter and shape for a prepared log; with colours removed (grey-scale picture) every flag is still told apart; no sound when OFF, on transmit, or twice in 10 minutes |
| Queue | Each state change with a cut link at each step; a bad login stops the service; nothing sent with every switch OFF; a secret never appears in any output; nothing on an unchecked link |
| Signer | B4.7 |
| Certificate loading | B5.9 |
| Memory | Heap and stack margins measured with flags ON and the LOG app open; `RAM_MARGIN` and the stack margins unchanged; `test_stack_depth` passes |
| Transmit | `test_tx_paths` as strict as before |

#### C4.2 Example contacts and the expected answers

The calls are examples only; any likeness to a real station is chance.
"Direct" means no relay. Columns: what DXCC, WAS and VUCC say; then the
others; then whether the contact is sent to LoTW. Contacts are confirmed
by LoTW unless the row says otherwise, and made from the operator's home
in the USA.

| # | Band | Mode | Path | Date | Station | DXCC | WAS | VUCC | Others | To LoTW |
|---|---|---|---|---|---|---|---|---|---|---|
| 1 | 20M | SSB | Direct | 2026-11-02 | DL1ABC, Germany | Mixed, Phone, 20M, Challenge | no (not US) | no (HF) | WAC Europe | yes |
| 2 | 20M | FT8 | Direct | 2026-11-02 | K1ABC, CA | USA: Mixed, Digital, 20M | CA: Mixed, Digital, FT8, 20M; Triple Play digital leg | no | | yes |
| 3 | 2M | D-STAR | Direct (simplex) | 2026-11-03 | W1ABC, VT, FN34 | USA: Mixed, **Phone**, 2M | VT: Mixed, **Phone**, 144 MHz | FN34 on 2 m | | yes, as DIGITALVOICE |
| 4 | 2M | D-STAR | **Repeater** | 2026-11-03 | W1ABC, VT | **nothing** | **nothing**: "DV through a repeater: does not count for WAS" | nothing | POTA, SOTA, WWFF nothing | **no** |
| 5 | 70CM | DMR | **Internet** (hotspot, talk group) | 2026-11-03 | VK2ABC, Australia | **nothing** | n/a | nothing | WAC nothing | **no** |
| 6 | 70CM | C4FM | Repeater linked to a room | 2026-11-03 | JA1ABC | nothing | n/a | nothing | | no |
| 7 | 10M | FreeDV | Direct | 2026-11-04 | G4ABC, England | Mixed, **Phone**, 10M, Challenge; **not Digital** | no | no | WAC Europe, Phone | yes, as DIGITALVOICE |
| 8 | 20M | FreeDV | Direct | 2026-11-04 | K7ABC, OR | USA: Phone | OR: Mixed, Phone, 20M; Triple Play **voice** leg | no | | yes |
| 9 | 60M | SSB | Direct | 2026-11-04 | K4ABC, GA | **nothing** ("60 m") | **nothing** | no | POTA counts if they are in a park | yes (LoTW takes it; no award uses it) |
| 10 | 60M | FT8 | Direct | 2026-11-04 | EA1ABC, Spain | nothing | n/a | no | WAC: no 60 m endorsement | yes |
| 11 | 30M | CW | Direct | 2026-11-05 | N0ABC, KS | USA: Mixed, CW, 30M | KS: Mixed, CW, 30M | no | | yes |
| 12 | SAT (2M up, 70CM down) | FM | **Satellite** SO-50 | 2026-11-05 | W5ABC, TX, EM12 | **Satellite only** | **Satellite WAS only** | EM12 on Satellite | POTA and SOTA count as a contact | yes, PROP_MODE SAT and SAT_NAME |
| 13 | 2M | FM | Repeater | 2026-11-05 | K2ABC, NY | nothing | nothing | nothing | nothing anywhere | no |
| 14 | 2M | SSB | Direct | 2026-11-06 | K2ABC, NY, FN32 | USA: Phone, 2M | NY: Mixed, Phone, 144 MHz | FN32 on 2 m | | yes |
| 15 | 6M | FT8 | Direct | 2026-06-20 | K5ABC, TX, EM12 | USA: Digital, 6M, Challenge | TX: Digital, 50 MHz | EM12 on 6 m; an FFMA grid | | yes |
| 16 | 6M | SSB | Direct | 2026-06-20 | K5ABC/AM (aircraft) | nothing | nothing | **nothing** (aeronautical) | | yes |
| 17 | 2M | SSB | Direct | 2026-06-21 | K1ABC/MM (ship), FN41 | nothing (not land) | nothing | **FN41 counts** (maritime is allowed) | | yes |
| 18 | 20M | CW | Direct | 1974-06-01 | F1ABC, France | Mixed and 20M; **not CW** (before 1975) | no | no | | yes if the certificate covers the date |
| 19 | 20M | RTTY | Direct | 2008-12-31 | K9ABC, IL | USA: Digital | IL: Digital, RTTY; **not Triple Play** (before 2009) | no | | yes |
| 20 | 40M | SSB | Direct | 2026-11-07 | K3ABC, **DC** | USA | **counts as Maryland** | no | | yes |
| 21 | 40M | SSB | Direct | 2026-11-07 | KL7ABC, Alaska | **Alaska** (its own entity) | AK | no | | yes |
| 22 | 20M | FT4 | Direct | 2026-11-07 | VE3ABC, Ontario | Canada: Mixed, Digital, 20M | no | no | | yes, as FT4 |
| 23 | 20M | SSTV | Direct | 2026-11-08 | K8ABC, OH | USA: Mixed; Digital **not confirmed** (LoTW group IMAGE) | OH: Mixed, SSTV | no | | yes, as SSTV |
| 24 | 40M | JS8 | Direct | 2026-11-08 | K6ABC, CA | USA: Digital | CA: Digital (no JS8 sticker) | no | | yes, as DATA |
| 25 | 2M up, 70CM down | FM | Direct, cross-band | 2026-11-08 | K1ABC, CT, FN31 | not addressed by the rules: **not confirmed** | not confirmed | **nothing** (no cross-band) | | yes, with BAND_RX |
| 26 | 20M | we SSB, they CW | Direct | 2026-11-08 | PY2ABC, Brazil | **nothing** (cross-mode) | n/a | no | | no (LoTW cannot match it) |
| 27 | 15M | SSB | Direct | 2026-11-09 | ZL1ABC, confirmed **by eQSL only** | worked, **not confirmed** | n/a | no | WAC: accepted by RAC, ARRL not confirmed | already sent |
| 28 | 40M | SSB | Direct | 2026-11-09 | K4ABC at park US-1234, GA | USA | GA (state said in the spot) | no | POTA hunter: new park | yes |
| 29 | 2M | FM | Repeater | 2026-11-09 | K4ABC at US-1234, we at US-5678 | nothing | nothing | nothing | POTA: **not permitted**, no park to park | no |
| 30 | 2M | FM | Direct | 2026-11-10 | W1ABC on W1/AM-001 | USA | their state | their grid on 2 m | SOTA chaser: counts | yes |
| 31 | 2M | FM | Repeater | 2026-11-10 | W1ABC on W1/AM-001 | nothing | nothing | nothing | SOTA: **no points** | no |
| 32 | 70CM | FM | Internet (EchoLink) | 2026-11-10 | DL1ABC at a WWFF reference | nothing | n/a | nothing | WWFF: **not valid** | no |
| 33 | 20M | SSB | Direct | 2026-11-11 | K7ABC, WA, **we are 120 miles from home** | USA (same entity: counts) | WA counts only in a second "location group", not the home WAS | no | | yes, with that day's location |
| 34 | 10M | D-STAR (DV on HF) | Direct | 2026-11-11 | JA1ABC, Japan | Mixed, **Phone**, 10M, Challenge | n/a | no | WAC Asia, Phone | yes |
| 35 | 70CM | DMR | Direct (simplex) | 2026-11-12 | K1ABC, NH, FN43 | USA: Phone, 70CM | NH: Mixed, Phone, 432 MHz | **FN43 on 70 cm** (no mode rule) | | yes |
| 36 | 20M | SSB | Direct | 2026-07-04 | K0ABC, MN | USA | MN; **America250 WAS** (in 2026) | no | | yes |
| 37 | 20M | SSB | Direct | 2027-01-01 | K0ABC, MN | USA | MN; **not America250** | no | | yes |
| 38 | 20M | FT8 | Direct | 2026-11-12 | K1ABC, state unknown, grid FN31 (CT and NY share it) | USA | `S?` CT or NY: a guess, no sound | no | | yes |

Rows 4, 5, 6, 13, 29, 31 and 32 are the owner's case: each must show "-"
and the reason on every screen in C2.4, and must not be sent to LoTW.
Rows 3, 7, 8, 34 and 35 are the other half: direct digital voice must be
flagged as real Phone credit.

#### C4.3 What must be checked on the radio

1. Log one contact from each row of C1.4; pull the card and read
   `LOG.ADI` in a PC logger.
2. Power off in the middle of a save, ten times: at most one record lost,
   the file still reads.
3. Import the owner's own LoTW download; the DXCC, WAS and VUCC counts
   match the LoTW account's own award pages.
4. On FT8 with the owner's log loaded: a station from a needed state shows
   `S` and a worked one is dim; switch the same decode list to 60 m: every
   flag turns to "-".
5. D-STAR: on a repeater every heard row shows "-"; on simplex a real
   flag. The entry card's PATH is preset right in both.
6. Colour-blind check: a photograph of the screen in grey-scale still
   tells every flag apart.
7. Heap and stack margins with flags ON, the LOG app open, and an upload
   running.
8. With every upload switch OFF, a Wi-Fi capture shows no packet to any
   log service.
9. Loading a certificate: B5.9's on-radio items, with a made-up
   certificate first.
10. The signer: B4.7's on-radio items and the one real upload.
11. `test_tx_paths`: nothing in the new files can key the radio.

### C5. What must be in the release candidate, in order

Nothing is cut. The list is in the order things depend on each other; the
branch names are the work orders in `CLOUD_PROMPTS.md` beside this file.

**Release candidate**

1. The journal format and its reader, index and import (library).
   `cloud/b4-log-core`
2. The rule table and the NEEDED engine with reasons (library), built on
   the awards crate without changing it. `cloud/b4-log-rules`
3. The one writer in the main program, the time rule, SNTP wired.
   `cloud/b4-log-store` (needs 1)
4. The entry card and one-touch logging from FT8/FT4, CW, voice, digital
   voice and the card apps; POTA, CONTEST and FIELD DAY also write to the
   logbook. `cloud/b4-log-entry` (needs 3)
5. The LOG app: browse, search, edit, delete, import, export, backup,
   tidy, rebuild; and the file exports that need no network (POTA per
   park, WWFF by its file name, SOTA, plain ADIF, the TQSL-ready file).
   `cloud/b4-log-app` (needs 1, 3)
6. NEEDED flags in the main program and on every list; the settings page
   "Awards I am working on". `cloud/b4-log-needed` (needs 2, 3; meets the
   AWARDS app and the DX CLUSTER app at one function)
7. The awards crate's rule fixes (A.5), after `cloud/b4-awards` is merged.
   `cloud/b4-log-awards-fix`
8. The signer library (the `.p12` reader, the sealed store, the `.tq8`
   writer) and its host tool. `cloud/b4-log-tq8`
9. Loading the certificate: the web route and page, the card finder, the
   six screens, the doors shut. `cloud/b4-log-cert` (needs 8)
10. The upload queue and the senders: the LoTW file upload; then QRZ,
    eQSL, Club Log, HamQTH and Wavelog behind the checked-TLS gate.
    `cloud/b4-log-upload` (needs 3, 8, 9)
11. On the radio, by the owner: C4.3; the real LoTW test; the ARRL note;
    the Club Log key; issue #108 (root certificates), without which no
    upload that carries a password can run.

**Can follow the release**

12. The radio's side of the PC companion (`cloud/b4-log-sync-radio`).
13. Contacts sent to a PC logger on the home network (N1MM-style UDP,
    N3FJP's TCP, others once a clean description is found)
    (`cloud/b4-log-pcout`).
14. State data: the grid-to-state table and an FCC call-to-state card file
    with its build tool (`cloud/b4-log-state`). Until then states come
    from exchanges, spots, lookups and LoTW.
15. Confirmations fetched by the radio (LoTW report, eQSL inbox, DXCC
    credits) once TLS is checked; until then the operator drops the file
    on the card.
16. The `.p12` old format; a device secret in the Wi-Fi module so a PIN is
    safe (B5.8); a renewal made on the radio (B5.6); LoTW through Club
    Log.
17. WAZ, WPX, IOTA, USA-CA, JARL, RDA and DOK rows moved from "rules not
    checked" to checked, one at a time, each from its own rules.
18. HRDLog, World Radio League.

---------------------------------------------------------------------------

## D. Not confirmed (do not build on these without reading the source)

1. **DXCC rules page**: read through a page reader that quotes; the 60 m
   sentence and rule numbers should be read once in a browser by a person.
   QRP DXCC; whether SSTV counts for DXCC Digital; cross-band contacts.
2. **WAS**: QRP and EME endorsements; the exact sticker list (taken from a
   summary of rule 9).
3. **WAC**: which confirmations the ARRL accepts for US applicants.
4. **WAZ, WPX, USA-CA**: everything about modes, digital voice, 60 m,
   repeaters and who runs them now (CQ's site does not resolve).
5. **IOTA**: everything (site error).
6. **JARL WAJA / JCG, RDA, DARC DOK / DLD**: band, mode, relay rules.
7. **SOTA**: the current General Rules (1.20 of 2015 was read from a
   mirror); the file format its database accepts.
8. **Club Log**: the exact wording on real-time use and API keys (help
   pages answered 404 to an automated reader today; the facts here come
   from search summaries and from `docs/LOGSYNC.md`'s reading of
   2026-12-18); whether it forwards to LoTW for every user.
9. **HRDLog, World Radio League, Cloudlog**: their APIs.
10. **WSJT-X / JTDX UDP messages**, and the network inputs of Log4OM, Ham
    Radio Deluxe, MacLoggerDX, DXKeeper and GridTracker.
11. **LoTW**: any stated rate limit; whether its server takes a gzip file
    with stored blocks; the exact tSTATION field names and the signature
    tag as TQSL writes them today (to be settled against a real TQSL
    file); how a lost certificate is cancelled; the form of the answer
    from the certificate status address; whether the ARRL minds an
    independent signer.
12. **Certificates**: the steps the ARRL takes to check a new applicant
    and whether a renewal signed by a valid certificate needs no person;
    the issuer name in a real certificate; whether TQSL's `.p12` holds the
    ARRL's own certificates as well as the ham's; which check-value hash
    (SHA-1 or SHA-256) the TQSL builds in use today write; the name of
    TQSL's menu and of its old-format tick box; the extension and form of
    TQSL's backup file.
13. **The Wi-Fi module's own storage** as a place for a device secret
    (B5.8): whether this firmware can reach it.
14. **aLog365**: not found.
15. **Events for 2027**: none found; America250 ends 2026-12-31.
16. **VARA** in LoTW's mode list.
17. **Every size, RAM and time figure** in B4.5, B5.3 and C1.2: estimates.
18. **Whether each service's server accepts TLS 1.2**, which is all the
    Wi-Fi module speaks.

