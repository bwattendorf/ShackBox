# Emergency mode

Emergency mode turns the 705 into an ARES / go-kit radio with one quick
run of key presses: it loads the operator's own net list, dims the screen,
trims power use, shows the battery time left and opens the net log. This
page describes the radio-independent logic in `crates/emergency` and its C
interface (`crates/shackbox-ffi/include/shackbox_emergency.h`,
`sbx_emg_*`). **The screens, the key driver and the firmware hooks are not
built yet**; see "Not done" at the end.

Emergency mode **never transmits and never turns transmit on**. It has no
transmit setting to change: anything that keys later (APRS beacons, ICS-213
over packet) goes through the firmware's transmit switch, power cap and
watchdog like everything else. Tests check that neither the crate's
activation API nor the C interface has any transmit, PTT or power-limit
item.

## Starting it

Press one key quickly 4 or 5 times (a setting; default 5), like a phone's
emergency SOS.

| Setting | Default | Meaning |
|---|---|---|
| presses | 5 | 4 or 5 presses |
| window | 3000 ms | first press to last press (starts) |
| longest press | 400 ms | held longer: a hold, never counted |
| longest gap | 800 ms | release to the next press |
| bounce | 15 ms | edges closer than this to the last one are ignored |
| confirm timeout | 10 s | no answer: cancel |
| confirm arm | 1 s | a confirm sooner than this is ignored |

- A **hold never counts**. Power-off and holding POWER to start the stock
  firmware are long holds: a hold clears the run, and the run is judged at
  each release, so four taps followed by a hold do nothing.
- The presses only open a confirm screen ("Emergency mode?" with Confirm
  and Cancel). **Cancel is the default**: with no answer the screen closes
  by itself after the timeout, and a confirm in the first second is
  ignored, so a pocket-press burst is harmless.
- Which key: POWER if it reaches ShackBox while it runs (the sub-CPU
  handles keys and power: not checked yet), otherwise another key.

## Net list file

A plain CSV text file on the card that the operator writes. ShackBox ships
no frequencies. Example (made-up nets):

```text
# County ARES nets
name,freq_hz,mode,tone,offset_hz,schedule
ARES VHF,146940000,FM,100.0,-600000,Sun 2000 local
ARES SIMPLEX,146550000,FM,,,
HF STATE,3940000,LSB,,,Daily 1800 local
DSTAR RPT,145670000,DV,,-600000,
```

Rules (the file is checked strictly; the first problem is reported with its
line number and field, and nothing is loaded):

- LF or CR LF line ends; a UTF-8 byte-order mark at the start is skipped.
  Blank lines and lines starting with `#` are ignored. At most 160 bytes a
  line; at most 32 nets.
- The first other line is the header, exactly
  `name,freq_hz,mode,tone,offset_hz,schedule` (any letter case).
- Exactly six fields a line, separated by commas. No quoting: a field may
  not hold a comma or a double quote. Spaces around a field are trimmed.
  Printable ASCII only.

| Field | Rule |
|---|---|
| `name` | 1 to 16 characters, unique (letter case ignored) |
| `freq_hz` | whole hertz, 100000 to 1300000000 (whether the radio can tune it is checked when it tunes) |
| `mode` | FM, NFM, AM, USB, LSB, CW, RTTY, DV (D-STAR), DMR, YSF, P25, NXDN, M17, PKT |
| `tone` | empty, or a CTCSS tone in Hz with one decimal, 60.0 to 260.0; FM and NFM only. The value is not checked against a list of standard tones |
| `offset_hz` | empty, or a signed repeater offset in whole Hz (`+600000`, `-5000000`, `0`), at most 100 MHz; not with AM, USB, LSB, CW or RTTY |
| `schedule` | empty or up to 32 characters, a note for the operator (not interpreted) |

Error kinds (C: `SBX_EMG_NET_E_*`): no header, bad header, line too long,
wrong field count, quote, not printable, bad name, duplicate name, bad
frequency, bad mode, bad tone, tone not allowed, bad offset, offset not
allowed, schedule too long, too many nets.

## Net log

Each check-in, check-out, message (routine, welfare, priority, emergency)
or note is kept with its UTC date and time, whether the time came from GPS
or the radio's clock, the station's call, the net, the frequency, the mode
and up to 64 characters of text. The station must be a call sign (letters
and digits with at least one of each; tactical names go in the text).

- **ADIF**: written with the logbook crate's record writer (CALL,
  QSO_DATE, TIME_ON, BAND, FREQ, MODE, STATION_CALLSIGN), plus SUBMODE
  USB/LSB under MODE SSB, and a COMMENT such as
  `PRIORITY NET=ARES VHF MODE=FM TIME=GPS: Shelter 2 needs water`.
  Digital voice modes use ShackBox's short names (DV, DMR, C4FM, P25,
  NXDN, M17), which are not all ADIF enumeration values; another logging
  program may flag them.
- **Text**: one line an entry,
  `2026-12-17 15:53:00Z GPS | #2 | ARES VHF | 146.940000 MHz FM | N1XYZ | PRIORITY | Shelter 2 needs water`.
- 64 entries in RAM. A full log **refuses** the next entry (never
  overwrites): the screen should save and clear. The firmware is meant to
  append each record to the card as it is made.

## Battery estimate

Level samples (per mille, with a time in seconds) go in; the estimator
keeps up to 32 of them over the last 2 hours and fits a straight line. It
says **unknown** until it has at least 6 samples over 15 minutes; if the
level has fallen less than 2 % by then it gives only a lower bound
("at least N minutes"). A rise of 3 % or more (charger, new battery), or a
time going backwards, starts over.

No hardware figures are built in:

- A level from a voltage needs the operator's own voltage-to-level table
  (`VoltageCurve`), measured on their battery.
- The effect of the power-saving profile is worked out from current-draw
  figures the caller supplies (base receive, backlight at full, GPS,
  Wi-Fi, Bluetooth): the same charge at the new draw. **These must be
  measured on the radio with a meter**; the backlight draw is taken as
  proportional to brightness, which also needs checking.

## ICS-213 general message

The blocks of the FEMA ICS 213 form: 1 Incident Name (optional), 2 To,
3 From (each a name and/or a position), 4 Subject, 5 Date, 6 Time,
7 Message (required: 2 to 7), 8 Approved by (optional), 9 Reply and
10 Replied by with its date and time (together or not at all). The paper
form's signature boxes (8 and 10) cannot be carried in text; an optional
typed signature ("/s/ J. Example") stands in for each. The message and the
reply keep their line breaks. Limits: names, positions and signatures 40,
subject 60, message and reply 1000 characters.

Two texts are made from it. **Nothing sends either yet.**

The screen view below: every line at most a chosen width (40 to 120,
default 64), CR LF or LF.

```text
ICS 213 GENERAL MESSAGE
1. Incident Name: Test County Flood
    Exercise
2. To: Jane Example, EOC Logistics Chief
3. From: W1BAW, Shelter 2 Radio Operator
4. Subject: Supplies needed at Shelter 2
5. Date: 2026-12-17
6. Time: 1553
7. Message:
Shelter 2 has 85 residents. Need 40
cots, 200 bottles of water and one
...
END ICS 213
```

The layout that reads back, for a Winlink message body, a BBS message or
a file (`ics213_text`; C `sbx_ics213_build` / `sbx_ics213_parse`): one
`LABEL: value` line a field, the message and reply between their label
and an `END` line, lines as typed. Empty fields are left out; label lines
are at most 80 characters and message lines at most a chosen width (40 to
120: a longer line is refused until the body is re-wrapped). Reading
skips anything before the first line and after the last, takes labels in
any case and dates as `YYYY-MM-DD` or the form's month/day/year.

```text
ICS-213 GENERAL MESSAGE
INCIDENT: Test County Flood Exercise
TO NAME: Jane Example
TO POSITION: EOC Logistics Chief
FROM NAME: W1BAW
SUBJECT: Supplies needed at Shelter 2
DATE: 2026-12-17
TIME: 1553
MESSAGE:
Shelter 2 has 85 residents. Need by 2000 local:
- 40 cots
END MESSAGE
END ICS-213
```

## ARRL radiogram

The NTS message (`radiogram`; C `sbx_rgram_*` in `shackbox_traffic.h`),
written and read in the usual text form:

```text
NR 207 W HXG W1BAW 18 ANYTOWN RI 1830Z DEC 20
JANE EXAMPLE
12 SAMPLE STREET APT 3
OTHERTOWN CT 06000
401 555 0142
BT
ALL SAFE AT SHELTER 2
X ROAD CLOSED BY FLOOD
X WILL CALL WHEN PHONES
WORK X LOVE
BT
BOB SAMPLE
AR
```

- Precedence R, W, P or EMERGENCY (always spelled out), TEST before it for
  an exercise; handling HXA (miles) to HXG, combined after one HX when no
  code carries a number (`HXCE`), else each on its own (`HXA50 HXC`).
- The check counts every group of the text: anything between spaces is
  one group (`X`, `QUERY`, `ARL`, `34TH/CMD`, `7013R5`). `ARL` goes before
  the check when the text holds an ARL numbered radiogram. A relay keeps
  the check it received and adds its own count (`13/12`).
- A wrong check, a missing or extra ARL, X as the last group, characters
  a radiogram does not carry, more than 25 groups and a TEST message that
  does not say so are **warnings**: the message still builds and reads.
- Operator notes follow the phone number or the signature as `OP NOTE ...`
  lines; `RCVD` and `SENT` record lines may follow `AR`.
- Plain text converts to radiogram text: capitals, periods to X (never the
  last group), decimal points to R, `?` to QUERY, `-` to DASH, e-mail
  symbols spelled (AT, DOT), commas and quotes dropped; what changed is
  counted for the screen.

Rules from the ARRL's public documents, in our own words (see
docs/PROVENANCE.md). Text written for a radiogram is read and checked; it
is not decided for the operator what the message should say.

## Not done

- The screens (confirm, net list, log, battery, ICS-213 entry) and the
  firmware glue: card file reading and writing, the settings, applying the
  effects (dimming, power profile) and restoring them on leaving.
- The key driver, and whether POWER presses reach ShackBox at all while it
  runs (the sub-CPU handles power and keys).
- Real battery figures: the radio's battery reading, its voltage curve and
  current draws are all unmeasured.
- Nothing has run on a radio.

## Sending (built closed, RC1 job 08)

The APRS emergency beacon and sending ICS-213 / radiograms over packet are
the EMERGENCY page's own transmit moves, and those **wait for Bruce's yes
and a safety review** (CLAUDE.md, 2026-12-24). So the logic for them is
built and host-tested in `firmware/src/app/emg_send.c` (`emg_send.h`) but
kept **closed**: the gate `EMG_SEND_ENABLED` is 0, the file is not in
`APP_SRC`, and the page does not reach it (so `app/emg*` still name no
transmit path; `tools/test_tx_paths.py` holds that).

- `emg_beacon_comment()` makes an APRS comment `"<PRECEDENCE> <message>"`
  (ROUTINE / WELFARE / PRIORITY / EMERGENCY) sanitised to an APRS comment's
  rules (1..36 printable ASCII, no `|` or `~`). The position itself is the
  GPS's, taken by the existing APRS beacon path (`app/aprs_tx.c`) at send
  time.
- `emg_form_lines()` splits a built form (the library's `sbx_ics213_build`
  / radiogram text, `shackbox_traffic.h`) into lines for the existing
  attended packet link (`app/pkt_link.c` `pkt_link_connect` / `_send` /
  `_bye`), each within the link's line length.
- `emg_peer_ok()` checks a packet peer call for a CONNECT.

Opening it (a later step, with Bruce): set `EMG_SEND_ENABLED` to 1, add
`app/emg_send.c` to `APP_SRC`, and wire the EMERGENCY page's two new keys
to the existing transmit paths — the beacon through `app/aprs_tx.c` (its
`TXG_SRC_BEACON`), forms through `app/pkt_link.c` (bench-locked by
`GEN_TX_BENCH_BBS` until its own bench check). Each starts by the
operator's own touch, keeps Transmit-ON / band-plan / SWR / watchdog, and
gets the separate transmit safety review. Then `tools/test_tx_paths.py`'s
EMERGENCY block is rewritten for the new, allowed paths.
