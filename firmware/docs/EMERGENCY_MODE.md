# Emergency mode: MENU > FIELD > EMERGENCY (receive and logging only)

Emergency mode turns the 705 into an ARES / emergency go-kit receiver in
one step: it loads **your** net frequencies from a list on the SD card,
dims the screen to save power, shows how long the battery should last,
and logs check-ins and messages, with the GPS's time, to the card.

**It never transmits.** Emergency mode has no transmit setting, never
keys the radio, never asks for transmit and never touches SET > Function >
Transmit or the power cap. It only tunes the receiver. Transmitting stays
exactly as you have set it elsewhere (`tools/test_tx_paths.py` checks the
page's code names no transmit entry point).

**No frequencies are shipped.** ShackBox comes with no nets: you write
your own list (below). The examples here are made up.

Not tested on a radio yet: the host tests (`src/tests/test_emg.c`) and
the simulator only.

## Starting it

Two ways, and both open the same short confirm screen first:

- **MENU > FIELD > EMERGENCY** (the last row of DIGITAL).
- **The Emergency Key** (optional, OFF by default): SET > Function >
  Emergency Key (its last row), set to **CALL x5** or **CALL x4**. Then pressing the
  **CALL** key quickly that many times opens the confirm screen from any
  page. "Quickly": each press shorter than 0.4 s, at most 0.8 s from one
  release to the next press, and all the presses within 3 s (first to
  last). A press held longer never counts and starts the count over.
  With the key set, CALL's presses are taken for this (CALL has nothing
  else to do in ShackBox yet: it only ever said "not yet"). If the screen
  saver has the screen dark, the first press only wakes it.

The confirm screen:

```
EMERGENCY MODE?
Loads your nets from EMNETS.CSV, dims the screen and starts the net log.
Receive only: nothing transmits. EXIT puts it all back.
Cancels by itself in 9 s
[      CANCEL      ]   [  CONFIRM  ]
```

**Nothing changes until you touch CONFIRM.** CANCEL, EXIT, or 10 s with
no answer close it with nothing changed. A CONFIRM touched in the first
second is ignored, so a run of presses in a pocket or bag cannot carry
on into a confirm. Opened by the Emergency Key, CANCEL goes straight back
to the radio's screen; opened from the menu, back to the FIELD folder.

### Why CALL, and why not POWER

Bruce's first idea was the POWER key pressed 4 or 5 times. POWER is not
used, because:

- it is not known whether POWER presses reach ShackBox at all: the
  sub-CPU handles POWER and switching off, and ShackBox's key list
  (`src/drivers/keys.h`) has no POWER key;
- POWER already means power-off, and holding it starts the stock
  firmware; a quick-press trigger on it could clash with both.

CALL was picked because the radio's sub-CPU reports it to ShackBox (found
on the radio: register 0x33, bit 5), it is a real front-panel key, and
ShackBox gives it no meaning yet (a "not yet" note), so its quick presses
cannot also do something else. AUTO TUNE, XFC and VOX were ruled out
(transmit features), SPEECH, RIT, MPAD, SCAN, the knobs' pushes and the
microphone's keys all already do something. If POWER is ever found to
reach ShackBox safely, the setting can offer it.

## What CONFIRM does

- **The screen dimmed**: the backlight to 15 % (a fixed backlight already
  lower is kept), and the screen saver on at 15 minutes if it was OFF or
  longer (a touch or a key wakes the screen). These are not saved: SET >
  Display's own settings are untouched, and leaving, or switching off,
  brings yours back.
- **Your nets loaded** from `\IC-705\EMNETS.CSV` (below). MULTI picks a
  net, a touch on its row, TUNE or MULTI pushed tunes the receiver to it
  in its mode. The net's schedule note shows under the list.
- **The battery**: its voltage and the current out of it (the charger's
  readings), and, with your `\IC-705\EMBATT.CSV` table, the time left:
  "measuring" for the first 15 minutes, then "About 5 h 20 min left" (or
  "At least ..." while it has fallen less than 2 %). A rise of 3 % or more
  (a charger plugged in, a fresh battery) starts the measuring over.
- **The net log**: LOG asks for the station's call, then a note (may be
  empty, up to 16 characters); KIND picks what the next entry is:
  CHECK-IN, CHECK-OUT, ROUTINE, WELFARE, PRIORITY, EMERGENCY or NOTE. Each
  entry gets the UTC time and goes to the card at once.

Leaving the page (EXIT, its return key) ends emergency mode: the
backlight and the screen saver as they were, and the radio back on the
frequency and mode it had before the first net was tuned. Nothing is
kept on, and no setting was changed.

### What it does not do

- It never transmits (no beacon, no ICS-213 over packet, no keying). The
  logic for an APRS emergency beacon and for ICS-213 / radiogram forms over
  packet is built but **closed** (`app/emg_send.c`, RC1 job 08): the gate
  `EMG_SEND_ENABLED` is 0 and the page does not reach it, because the
  page's own transmit moves wait for a safety review. See docs/EMERGENCY.md
  "Sending (built closed)".
- It does not set a repeater offset or a CTCSS tone squelch: listening is
  on the net's frequency (a repeater's output), and the tone and offset
  are shown for you.
- It trims power by the screen only. Wi-Fi, Bluetooth and the GPS are
  left as they are (the GPS gives the log its time).
- ICS-213 message entry is not there yet (the library can already check
  and lay out the form).
- Without a GPS time since the radio started, a log entry is refused ("No
  time yet"): the radio has no clock of its own.

## The net list: `\IC-705\EMNETS.CSV`

A plain text file you write on a PC. Example (made-up nets):

```text
# County ARES nets (made up)
name,freq_hz,mode,tone,offset_hz,schedule
ARES VHF,146940000,FM,100.0,-600000,Sun 2000 local
ARES SIMPLEX,146550000,FM,,,
HF STATE,3940000,LSB,,,Daily 1800 local
DSTAR RPT,145670000,DV,,-600000,
```

The file is checked strictly; the first problem is shown on the page with
its line and field ("EMNETS.CSV line 3, field 2: bad frequency (whole
Hz)") and then no net is loaded, so a half-read list can never mislead.

- LF or CR LF line ends; a UTF-8 byte-order mark at the start is skipped.
  Blank lines and lines starting with `#` are skipped. At most 160 bytes
  a line, 32 nets, 8 KB the file.
- The first other line is the header, exactly
  `name,freq_hz,mode,tone,offset_hz,schedule` (any letter case).
- Exactly six fields a line, separated by commas. No quoting: a field may
  not hold a comma or a double quote. Spaces around a field are trimmed.
  Plain printable ASCII only.

| Field | Rule |
|---|---|
| `name` | 1 to 16 characters, unique (letter case ignored) |
| `freq_hz` | whole hertz, 100000 to 1300000000; whether the radio receives there is checked when it tunes |
| `mode` | FM, NFM, AM, USB, LSB, CW, RTTY, DV (D-STAR), DMR, YSF, P25, NXDN, M17, PKT (tuned as FM) |
| `tone` | empty, or a CTCSS tone in Hz with one decimal, 60.0 to 260.0; FM and NFM only (shown, not used) |
| `offset_hz` | empty, or a signed repeater offset in whole Hz (`+600000`, `-5000000`), at most 100 MHz; not with AM, USB, LSB, CW or RTTY (shown, not used) |
| `schedule` | empty or up to 32 characters, a note for you |

## The battery table: `\IC-705\EMBATT.CSV` (optional)

ShackBox has no battery figures built in: a level from a voltage needs a
table measured on **your** battery. One `millivolts,percent` pair a line,
the volts rising, the percent never falling, 2 to 16 points; `#` lines,
blank lines and a first line `mv,percent` are skipped. Between points the
level is a straight line; outside them, the end point. Example (made up,
not a real battery's figures):

```text
mv,percent
6600,0
7000,20
7400,80
8200,100
```

Without the file (or with a bad one) the page says "Time left: no
EMBATT.CSV on the card" and shows only the voltage and current. The level
is sampled once a minute while the page is open; the estimate is the
straight line through the last two hours.

## The log on the card

Both files are appended to as each entry is made, in `\IC-705`; nothing
is ever overwritten. The page keeps the session's last 64 entries; the
card keeps all of them.

- `EMLOG.TXT`: a line an entry, for reading or printing, e.g.
  `2026-12-17 15:53:00Z GPS | #2 | ARES VHF | 146.940000 MHz FM | N0CALL | PRIORITY | SHELTER 2 NEEDS WATER`
- `EMLOG.ADI`: the same entries as ADIF (CALL, QSO_DATE, TIME_ON, BAND,
  FREQ, MODE, STATION_CALLSIGN, a COMMENT with the kind, the net and the
  note), the header first in a new file. The digital voice modes use
  ShackBox's short names (DV, DMR, C4FM, P25, NXDN, M17), which another
  logging program may flag.

The time is the GPS's UTC. When the GPS has gone quiet (out of view,
switched off) the entry gets its last time carried on by the radio's own
count: "held" on the page, and not marked GPS in the files. The station must be a
call sign (letters and digits); put a tactical name in the note. Our own
call (STATION_CALLSIGN) is SET > My Station's, else FT8's.

## Memory

The page takes about 15 KB from the heap for the files while it is open
and gives it back when it closes. At CONFIRM it also takes the library's
net list and net log (about 12.6 KB, `sbx_emg_work_*` and the `*_in`
functions, through `emg.c`'s `emg_work_*`) and gives that back when the
page closes, so they are not in RAM the rest of the time. If the heap has
not the room the page says so and holds no nets and logs nothing; EXIT
works as ever. Activation (the quick presses) and the battery estimate are
small and stay the library's own.
