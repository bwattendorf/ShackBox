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
form's signature boxes cannot be carried in text and are left out. Limits:
names and positions 40, subject 60, message and reply 1000 characters.

The rendering is plain text, every line at most a chosen width (40 to 120,
default 64), CR LF or LF, ready for packet later. **Nothing sends it yet.**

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

## Not done

- The screens (confirm, net list, log, battery, ICS-213 entry) and the
  firmware glue: card file reading and writing, the settings, applying the
  effects (dimming, power profile) and restoring them on leaving.
- The key driver, and whether POWER presses reach ShackBox at all while it
  runs (the sub-CPU handles power and keys).
- Real battery figures: the radio's battery reading, its voltage curve and
  current draws are all unmeasured.
- APRS position beaconing and sending ICS-213 over packet (both transmit:
  they will go through the transmit switch, power cap and watchdog).
- Nothing has run on a radio.
