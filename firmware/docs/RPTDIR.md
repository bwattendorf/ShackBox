# Repeater directory (MENU > DV > RPT DIR)

The repeaters nearest the radio, from **your own list** on the card,
nearest first. Nothing on this page transmits.

## No list ships with ShackBox

Published directories have their own terms: RepeaterBook's and
RadioReference's data may not be redistributed, so ShackBox carries no
repeater data at all. You put your own list on the card, for example one
you typed, one your club publishes for its members' use, or an export you
are allowed to keep for yourself.

## The file

`REPEATER.CSV` in `\SHACKBOX\CONFIG` (where MEMORY.CSV is; a copy found in
`\IC-705` on an older card is moved there once at start-up, as the other
CONFIG files are: docs/SD_LAYOUT.md). This page only reads it; MEMORY's SAVE
TO REPEATERS writes it (below). Its format
is shackbox-modes' `docs/REPEATERS.md`: a header line naming the columns,
then one repeater a line. The columns understood include the output
frequency, the offset (or the input frequency), the CTCSS tone or DCS
code, the mode (FM, NFM, D-STAR/DV, DMR, YSF/C4FM, P25, NXDN, M17),
latitude and longitude, the call and a name. A line the library cannot
read is counted ("not understood" on the page) and skipped. Up to 4 MB;
the file is read in 8 KB steps between the card's other work, so a long
list never holds up recording or logging.

A made-up example:

```
Output,Offset,Tone,Mode,Lat,Lon,Call,Name
146.940,-0.600,100.0,FM,45.0500,-75.0100,K1ABC,Hill
442.100,+5.000,,DMR,45.1000,-74.9000,K1ABC,Town
```

## The page

- **Where from**: the GPS's position when it has a fix, else the middle
  of the grid square in SET > My Station; without either the page says so.
- **The list**: up to 16 repeaters: output (MHz), shift, tone (`100.0`,
  or `D023` for DCS), mode, distance and bearing, call and name.
- **RANGE**: 25, 50 (the start), 100, 250 km, Any.
- **BAND**: All, 2 m, 70 cm, 6 m, 10 m.
- **AHEAD**: only the repeaters within 60 degrees of the GPS's course,
  when moving faster than 7 km/h (otherwise all directions).
- **RELOAD**: the file read again (after you changed it on a PC).
- The list is searched again by itself when the radio has moved about a
  kilometre (looked at every 5 s), or a GPS fix comes or goes.
- **Touching a row** (or MULTI to step through them, then touching) picks
  it and tunes the radio to the repeater's **output** in its mode
  (FM, DV, DMR, YSF, P25, NXDN 6.25 kHz, M17), by `radio_request()` like
  every receive-only page. A frequency the receiver does not cover is
  refused with a note.
- **The shift and the tone are set** (#263), as MEMORY's recall sets them:
  refused while transmitting, off a code plug channel first, then the
  frequency, then `mem_extra_apply()`: the shift in FM and the digital voice
  modes, the tone or DCS code and the width in FM. As there, the band's
  offset becomes the repeater's. A tone that is not one of the radio's is
  left out and shown `-`.
- The library gives kHz: `.x12`, `.x37`, `.x62` and `.x87` are 12.5 kHz
  channels it cut, and are tuned 500 Hz higher (`rptdir_hz`).
- A repeater without a position comes last, distance `-`.
- **SAVE**: the row picked into the first empty MEMORY channel: output
  frequency, mode, shift, tone, and "CALL NAME" cut to 16 characters.

## SAVE TO REPEATERS (#263)

MEMORY, for 10 s after WRITE, in FM and the digital voice modes: the
radio's frequency, shift, tone and mode into REPEATER.CSV, with a name and,
if the operator says so, the GPS's position.

`src/app/rptlist.c`, on the remote task: LOOK reads the whole list and gives
the best line on the same frequency (within 1 kHz: first one with the same
shift, tone and mode, then the same shift, then any); the page asks REPLACE,
ADD (only when it differs) or CANCEL; WRITE reads the list again, checks the
line is still on that frequency, and changes its fields only, in the list's
own column order, or adds a line at the end. `csv_edit.c` writes the new
list whole as REPEATER.TMP, renames the old one REPEATER.OLD and the new one
REPEATER.CSV; RPT DIR and LOOK finish that after a power cut between the
two. No list yet: one is made, `Frequency,Offset,Tone,DCS,Mode,Call,Name,
Lat,Lon`. A column this repeater needs and the list has not is named and
nothing is written. Lines over 250 characters are not changed.

## Memory

About 1.2 KB from the heap for the list while the page is open, and about
3.5 KB for the card job only while a search runs (the file's cluster
places, a sector, a line); both are given back when the page closes. No
static buffers.

## The code

- `src/app/rptdir.c/.h`: the filters' steps, a repeater to the radio's
  mode and frequency, the texts, a MEMORY channel, the file cut into lines.
- `src/app/rptdir_file.c/.h`: the search on the remote task (the card's
  owner), a few sectors a turn; each line to the library
  (`shackbox_rptdir.h`: the parsing, distances, bearings, filters and the
  16 nearest are the library's, shackbox-modes `crates/repeaters`).
- `src/app/rptdir_ui.c/.h`: the page.
- `src/app/rptlist.c/.h`: a repeater into the list, and one of the list to a
  MEMORY channel; `src/app/memory_ui.c` has the key and the questions.

## Tests

`src/tests/test_rptdir.c` (the library stood in for by a few lines; a FAT16
card image in RAM): the filters, tuning and the radio's coverage, the row
texts, the MEMORY channel, lines across any split, and the card job (no
card, no file, empty, a long file over many turns, cancel, an answer not
taken, a refused position, no heap, all memory given back).
`tools/test_tx_paths.py`: the page's files name nothing that transmits and
tune by `radio_request()` only, and set a shift in one place only.
`src/tests/test_rptlist.c`: the list written and found again, its columns in
any order, a missing one, a long list, and the power cut at every write.

## Not yet tried on a radio

Everything above has run on the PC only. To check on the radio: the page
opens and closes with the heap back where it was; a real list (a few
hundred lines) is found and read without slowing the card; touching a row
tunes, the mode changes (DV, DMR, ...) and the shift and tone are the
list's; SAVE TO REPEATERS adds a line and replaces one; SAVE fills a MEMORY channel;
AHEAD while driving.
