# Repeater directory (MENU > DV > RPT DIR)

The repeaters nearest the radio, from **your own list** on the card,
nearest first. Receive only: nothing on this page transmits.

## No list ships with ShackBox

Published directories have their own terms: RepeaterBook's and
RadioReference's data may not be redistributed, so ShackBox carries no
repeater data at all. You put your own list on the card, for example one
you typed, one your club publishes for its members' use, or an export you
are allowed to keep for yourself.

## The file

`REPEATER.CSV` in `\SHACKBOX\CONFIG` (where MEMORY.CSV is; a copy found in
`\IC-705` on an older card is moved there once at start-up, as the other
CONFIG files are: docs/SD_LAYOUT.md). The radio only reads it. Its format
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
- **The shift and the tone are shown, not set**: this firmware has no
  repeater offset (duplex) and no CTCSS/DCS (memory.h's channel is a
  frequency, a mode and a name). You hear the repeater's output; to talk
  through it, set the radio up the usual way.
- **SAVE**: the row picked into the first empty MEMORY channel: output
  frequency, mode, and "CALL NAME" cut to 16 characters (no shift or tone,
  for the same reason).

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

## Tests

`src/tests/test_rptdir.c` (the library stood in for by a few lines; a FAT16
card image in RAM): the filters, tuning and the radio's coverage, the row
texts, the MEMORY channel, lines across any split, and the card job (no
card, no file, empty, a long file over many turns, cancel, an answer not
taken, a refused position, no heap, all memory given back).
`tools/test_tx_paths.py`: the page's files name nothing that transmits and
tune by `radio_request()` only.

## Not yet tried on a radio

Everything above has run on the PC only. To check on the radio: the page
opens and closes with the heap back where it was; a real list (a few
hundred lines) is found and read without slowing the card; touching a row
tunes and the mode changes (DV, DMR, ...); SAVE fills a MEMORY channel;
AHEAD while driving.
