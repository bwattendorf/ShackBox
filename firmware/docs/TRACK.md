# GPS track logger

ShackBox keeps the radio's GPS track on the SD card, as stock's GPS
Logger does: SET > Function > **GPS Logger** ON, or a touch on the GPS
page's **Track** row (MENU > MAPS > GPS). Receive only: nothing here keys the
radio.

## What is kept

- **Interval Auto** (the default): the library's choice
  (shackbox-modes `crates/track`, `shackbox_track.h`): the first fix; a
  fix 25 m or more from the last point kept; a turn of 20 degrees or more
  while moving; a heartbeat every 5 minutes while parked. GPS jitter while
  parked is not logged. A gap over 10 minutes starts a new GPX segment.
- **1, 5, 10, 30 or 60 s**: a point that often while there is a fix,
  moved or not (stock's fixed intervals).
- Only fixes with a position and the GPS's date and time (before a
  satellite has given the time, nothing is kept). Altitude only with a 3D
  fix. Speed and course come from the GPS's RMC sentence (the CSV has
  them; GPX 1.1's core has no field for them).

## The files

`\SHACKBOX\LOGS\TRACK\TRK0001.GPX` (or `.CSV`, SET > Function > **GPS
Log Format**), then `TRK0002`, ..., the next free number in either that
folder or the old place `\IC-705\TRACK` (used only when `\SHACKBOX`
could not be made: docs/SD_LAYOUT.md). A new file:

- each time the logger is turned on, and after every restart;
- when Interval or Format is changed while it is on (the old file is
  closed first);
- when a file passes 1 MB (closed, and the next begun).

GPX is GPX 1.1 with one track, `ele` and `time`; most map programs read
it. CSV has a header line, then `time_utc,lat,lon,alt_m,speed_kmh,
course_deg`. The track is private: it says where the radio was.
`release.py` and `shackbox_setup.py` never copy logs.

## Card wear and power cuts

- The text is kept in RAM and appended about once a minute (sooner when
  4 KB wait), not at every point: a few writes a minute at the most.
- Turning the logger off, switching the radio off with POWER, and
  `restart` write what waits and close the file.
- A power cut (battery pulled) loses at most the last minute. The GPX
  file is then left without its closing tags; at the next start, before
  its first new file, the logger looks at the newest file and adds them
  if they are missing (a CSV file needs none). The setting is kept, so
  logging goes on by itself.

## Memory

About 6 KB from the heap while the logger is on, given back when it is
turned off; nothing in `.bss` but a few words. If the heap has not the
room, the Track row says so and nothing is kept until the logger is
turned off and on again. While a GPX file is checked at the start of a
run, 2.5 KB more for a moment.

## Where the code is

- `src/app/track_log.c`: the settings' values, a GPS fix as the library
  takes it, the interval, the text waiting.
- `src/app/track_card.c`: the remote task's side: the setting taken up,
  each new fix offered, the files named, written and closed, the GPX
  file left open closed.
- `src/drivers/gps.c`: RMC's speed and course.
- SET > Function's three rows (`src/app/menu_ui.c`), the GPS page's Track
  row (`src/app/gps_ui.c`).

## Tests

`src/tests/test_track.c` (host, a FAT16 card image in RAM, a stand-in for
the library's functions; the library's own tests are in shackbox-modes):
the settings' values; GPS dates to UTC seconds against Python's
`calendar.timegm`; a fix from the GPS's fields (no fix, no time, 2D,
off the globe); the interval; text held until a minute or 4 KB;
closing tags on OFF, a change of interval, switch-off, a long file;
after a power cut the newest GPX closed, an older one and a CSV left
alone; the next free number; no card; the GPS off; no fix; no room in
the heap. `test_settings` (bytes 396..398, older files read OFF),
`test_sd_layout` (the TRACK folder made).

Made-up positions only (45 N, 75 W).

## Not tested

Nothing here has run on a radio: the GPS's real RMC speed and course,
files read by map programs from a real card, the minute's writes on a
real card, a real power cut.
