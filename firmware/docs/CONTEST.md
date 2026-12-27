# MENU > DIGITAL > CONTEST: Field Day and contest logging

A contest log on the radio: ARRL Field Day first, then four general
contest kinds. It checks dupes as you type, keeps the score, QSO count and
rate, and writes Cabrillo 3.0 and ADIF files to the card. The rules,
scoring and Cabrillo lines come from shackbox-modes (`crates/contest`, its
C interface `src/include/shackbox_contest.h`).

**Logging (and the bonus claims).** Nothing on this page keys, tunes, or
changes the mode: the band and mode are read from the radio, and
`tools/test_tx_paths.py` checks that the page's sources name no transmit
entry point, change no setting, and never tune. The CW keyer's memories
are on MENU > DIGITAL > KEYER; a SEND key on the contest page keys the
radio, so it is a bench-reviewed change (the plumbing that fills the
keyer's macros from the log, `contest_keyctx`, is here already).

## The page

```
 [ FIELD DAY   ] [ MY 1B CT  ] [ 5W batt x5 ]                [  LOG  ]
 20M  CW  14.025.00                        2026-06-27 18:05  [ MODE  ]
   42  QSOs     SCORE 410        10 min  36/h                [  DEL  ]
                82 pts x5        60 min  42/h                [EXPORT ]
 UTC   CALL        BAND MODE EXCH          PTS               [  NEW  ]
 18:04 K1ABC       20M  CW   3A CT           2
 18:02 N0CALL      20M  CW   1D ENY       DUPE               [return ]
 K1ABC logged, 2 points
```

- **The contest** (top left; touch it to step through the list): FIELD
  DAY, RST + SERIAL, RST + STATE, RST + ZONE, GRID SQUARE. It can only be
  changed while the log is empty. NEW starts another log.
- **MY** is your part of the exchange. For Field Day that is your class
  and section, for example `1B CT`. For RST + STATE it is your state, for
  RST + ZONE your zone, and for GRID your square (filled in from the
  grid FT8 sends, if one is set). You set it once, and it
  is locked while the log has contacts. RST + SERIAL sends 599 (59 on
  phone) and the next serial number, so there is nothing to set.
- **Power** (Field Day only; touch it to step): 5 W on batteries or
  another natural source (x5), 5 W on mains (x2), up to 100 W (x2), or
  over 100 W (x1). It sets Field Day's power multiplier and can change at
  any time.
- **The radio line**: the band, the mode and the frequency the contact
  will be logged with, and the UTC date and time from the GPS.
- **QSOs, SCORE**: the contact count and the claimed score. Field Day's
  score is points times the power multiplier, plus the bonus points. In the
  other contests it is points times multipliers (states, zones per band,
  squares per band).
- **BONUS** (a key, Field Day only): the bonus points claimed. It opens the
  keyboard with the current claims as a line of short codes (see below); the
  score and the Cabrillo CLAIMED-SCORE follow at once.
- **Rate**: contacts in the last 10 minutes (shown per hour, x6) and in
  the last 60 minutes, by the GPS clock.
- **The list**: the five newest contacts. DUPE or BAD shows a contact
  that scored no points.

## Logging a contact

1. **LOG** opens the keyboard. Type their call and their exchange on one
   line, separated by spaces: `K1ABC 3A CT`.
2. While you type, the keyboard's title shows the check:
   - **DUPE 20M CW** (red): already worked on this band and kind of mode.
     CW, phone and data are the three kinds, so FT8 and RTTY are both
     data.
   - **EXCH?** (amber): a field that cannot be right, for example class
     `3G` or a one-letter section.
   - **NEW**, **NEW MULT** (green): not worked yet, or a new multiplier.
3. **ENT** logs it with the radio's frequency and mode and the GPS's UTC
   time. If the exchange is missing or wrong, a second keyboard asks for
   the exchange alone. In RST contests the RST can be left out: `12` is
   logged as `599 12` (`59 12` on phone).

A dupe is still logged, because it happened, but it scores no points.
Cabrillo keeps it, and the log checker scores it.

- **MODE** sets the logged mode by hand: FT8, FT4, RTTY or PSK31, for
  data sent on SSB. Press it again to step on and back to the radio's
  mode. `(MODE)` on the radio line shows that it is set by hand.
- **DEL** removes the last contact. Press it twice within 4 seconds.
- **NEW** keeps this log on the card and starts an empty one. Press it
  twice within 4 seconds.
- **EXPORT** writes the Cabrillo and ADIF files (see below).

Nothing is logged without the GPS's UTC time ("No UTC time from the GPS:
not logged"). The log holds 500 contacts. After that, NEW starts another.

The keyboard is the on-screen one. The firmware has no USB or Bluetooth
keyboard support yet, so there is no physical keyboard path.

## On the card

All files are in `\SHACKBOX\LOGS` (docs/SD_LAYOUT.md). If the log is
already in `\IC-705` (the logs' old place), it is used there.

| File | What |
| --- | --- |
| `CONTEST.TXT` | the log as it is now: one line per change, only ever appended |
| `CONT0001.TXT` ... | logs kept by NEW (renamed, not copied) |
| `FD260627.LOG` | Cabrillo 3.0: the contest's code, then the date of the first contact |
| `FD260627.ADI` | the same contacts as ADIF 3.1.4 |

**The log survives a restart.** Each contact is appended to `CONTEST.TXT`
as a single line as soon as it is logged. The file is never rewritten.
When the page opens, it reads the log back. A pulled card or a power cut
can lose at most the line being written. That line is skipped when the
log is read, and the next line starts on a line of its own. Every line
carries a checksum, so a damaged line is skipped, never misread. The page
says how many lines it skipped.

```
S|FD|N0CALL|1B CT|0*59
Q|20260627|180100|14025000|CW|K1ABC|1B CT|3A CT*0D
X|20260627|180100|K1ABC*13
B|1|1*72
```

`S` is the contest, your call, your exchange and the power. `Q` is a
contact: date, UTC time, Hz, mode, call, sent, received. `X` removes a
contact (DEL). `B` is a Field Day bonus claim: the kind (0..18, as
`shackbox_contest.h` numbers them) and the count (0 unclaims it; a plain
yes/no bonus is 1). `*HH` is the XOR of the characters before it.

Lines wait in RAM for the card, 16 at most. With no card, or after a card
error, the page says how many are waiting and writes them when the card
answers again, retrying every 10 seconds. The page refuses new contacts
while 16 are waiting.

**Exports** replace any older file of the same name. The Cabrillo header
has the contest name (`ARRL-FD` for Field Day), your call from SET > My
Station, your section or state as `LOCATION`, `CREATED-BY: ShackBox` and
the claimed score. Check and complete the header (category, operators,
name, address) before you submit the log. The ADIF records carry
`CONTEST_ID`, the sent and received exchange (`STX_STRING`, `SRX_STRING`)
and each field on its own (`CLASS`, `ARRL_SECT`, `STATE`, `CQZ`,
`GRIDSQUARE`, `RST_SENT`/`RST_RCVD`, `STX`/`SRX`), for import into a
general logbook.

## Memory

The page's copy of the log (about 38 kB) is taken from the heap when the
page opens and given back when it closes. The log file is read into a
block of its own size (64 kB at most) only while it is read. The
library's contest log (sbx_contest_work_size(), about 62 kB) is taken from
the heap too, with the book, and given back when the page closes: the page
uses only the library's lent-memory functions (sbx_contest_work_* and the
*_in calls, src/app/contest_lib.c), so the library's static log is not
linked and costs no RAM while the page is closed. If the heap has not the
room for both, the page says so and does nothing.

## Networked Field Day logging

Field Day stations in one tent can share a log over Wi-Fi (`app/fd_net.c`,
`app/fd_net.h`, the library's `fdnet`): every station is a node 1..255, and a
contact logged or struck out is broadcast at once over UDP (port 52705) so
the others pick up what they missed; every five seconds a STATUS says what a
node holds. The shared log lives in heap lent only while the page is open
(about 42 kB) and nothing here keys or tunes the radio — the page reads the
radio's frequency and mode to log them. Contact numbering survives a restart
(the node's highest own entry number is kept in the settings). Built and
host-tested; **not tried on a radio** (no Wi-Fi tent to test against yet).

## Field Day bonus points

**BONUS** (Field Day only) opens the keyboard with the current claims as a
line of short codes; edit it and ENT. The codes, in kind order:

```
EMERG <n>   MEDIA   PUBLIC   INFO   MSGSM   MSGS <n>   SAT   ALTPWR
BULLETIN   EDU   ELECTED   AGENCY   GOTA <n>   COACH   WEB   YOUTH <n>
SOCIAL   SAFETY   SITE
```

A counted bonus takes a number after it (`EMERG 4`, `YOUTH 3`, `MSGS 2`,
`GOTA 25`); the others are claimed by their code alone (`MEDIA`). The line
replaces all claims, so leave out what you no longer claim. A code the
editor does not know is counted and reported. The library (`crates/contest`
`fieldday.rs`) applies the caps and the classes each bonus is allowed for,
so a claim the class may not make, or one over its cap, adds only what the
rules allow. The claims are kept as `B` lines in the journal, so they
survive a restart, and NEW carries them into the next log.

## Not built yet

- CW and voice keyer memories sent from this page (the plumbing is here,
  `contest_keyctx`; a SEND key keys the radio, so it is a bench-reviewed
  change). The keyer's memories are on MENU > DIGITAL > KEYER.
- A USB or Bluetooth keyboard.
- Contests beyond the five kinds above (named contests with their own
  rules).

## Tests

- `src/tests/test_contest.c`: exchange parsing, including garbage; the
  crate's own field checks; dupes across band and mode; the rate meter's
  maths; the journal written, read back, cut at every byte and fuzzed;
  ADIF read back. With the PC build of shackbox-modes
  (`SBX_MODES_HOST_LIB`), it also runs the crate's hand-scored Field Day
  log through the journal and checks its Cabrillo lines character by
  character; the bonus claims (the `B` journal line, the codes, the score
  and the Cabrillo claimed score, a new log clearing them); and
  `contest_keyctx` filling the CW keyer's macros from the log (checked by
  expanding memories with it).
- `src/tests/test_contest_card.c`: on a FAT card image, it checks
  appending, restart recovery, a power cut at every byte of a line, card
  write and read errors, no card, a log too big to read, NEW, exports,
  and the heap.

**Not yet tried on a radio.**
