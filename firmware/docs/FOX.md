# FOX: fox hunting, the hound's side (MENU > FIELD > FOX)

Since beta.4 the page is a card app, `\IC-705\APPS\FOX.BIN` (`src/apps/fox`,
docs/APP_PLATFORM.md), started by its tile.

Receive only. The page never transmits and names no transmit function
(`tools/test_tx_paths.py` checks the sources). The fox's side (the 705 as
the hidden transmitter) is not part of this page.

## What it does

- **RUN** starts a reading a second; the key then shows **PAUSE**. Each
  reading: the S-meter in dB over S9 (`radio_smeter_db`, the same number
  the S-meter and the console's `smeter` give, -54 at S0 to +60), the band
  scope's level at the tuned frequency (the highest of the five bins
  around it, dB over the scope's bottom, 0..60; empty when the frequency
  is outside the scope's window), the GPS's position and UTC, whether ATT
  is on and the RF gain.
- **The map**: you in the middle (the green cross), north up, range rings
  1-2-5 apart. Each reading with a position is a dot coloured from blue
  (the weakest kept) through cyan, green, yellow and orange to red (the
  strongest). The eight strongest readings of the run are ringed in white,
  the very strongest with a thicker ring. The **MULTI** dial changes the
  range (5 m to 50 km a pixel; 10 m a pixel at the start, 1.5 km to the
  sides).
- **The best guess** (the violet cross, and a violet ring for its spread
  when that is more than a few pixels): see below. The panel gives its
  distance and bearing from you.
- **Bearings**: the **MAIN** dial sets a bearing, 5 degrees a click (the
  thin line from you shows it); **MARK** drops it from where you are (a
  GPS fix is needed; without one MARK says so). Each mark is an amber line
  from where it was dropped. Where two or more cross, a red square marks
  their crossing and the panel gives its distance and bearing. Use it with
  a directional antenna (a Yagi, a tape-measure beam) or the body-fade
  turn: point at the loudest (or away from the quietest), dial that
  bearing, MARK; walk a few hundred metres across, do it again.
- **ATT** (HF only so far: on V/UHF the radio's attenuator word is not
  known yet, and the key says so) and **RF** (the RF gain, 100 % then 50,
  25, 13 and 6 % and back) so the strength still changes close in, when
  the S-meter would sit at its top. The readings record both, so a jump in
  the numbers at a change is explained in the file. The dB values are
  not corrected for them (the exact dB of ATT and RF gain on the 705 are
  not measured yet).
- **CLEAR**, touched twice within 3 s, empties the map and the guess and
  starts a new file; RUN stays as it was.
- The return key and EXIT go back to where FOX was opened from (the FIELD folder).
  Leaving the page ends the run (the track on the card is kept).

## Without a GPS fix

The readings go on, with no position: they are written to the card with
empty `lat` and `lon` (and an empty `utc` if the GPS has no time either),
counted in the panel, but not drawn on the map and not used by the guess.
The status line says "No GPS fix: strength still logged, with no position
(not on the map)" in amber. The map stays centred on the last place there
was a fix; before any fix it says "No GPS fix: no map yet". Chosen over
pausing so a walk under trees or between buildings still leaves its
strength record (you can line it up by time afterwards).

## The best guess, and its limits

The strength-weighted centroid of the 8 strongest readings of the run
that have a position (kept for the whole run, not only the last 1024 on
the map), each weighed by its power over the weakest of the 8,
10^(dB/10), capped at 30 dB; no guess with fewer than 3 readings with a
position. In the host tests (`src/tests/test_fox_log.c`), with a made-up
transmitter whose strength falls as the inverse square of the distance
(20 dB a decade) plus +-3 dB of noise, a search grid of lines 100 m apart
over a 1.2 km square lands the guess within 60 m of the transmitter for
ten places (35 m the worst seen).

What it cannot do:

- It only ever lands among the places you have been. Walk round the
  transmitter and it lands near it; walk past it on one side only and it
  lands on your path, as far off as your path was (the tests show a road
  passing 200 m away: the guess is on the road, about 200 m off).
- Reflections, terrain, your body's shadow, the antenna's pattern and how
  you hold it move the strongest readings, and so the guess.
- The S-meter steps by 1 dB and saturates near S9+60; close in use ATT
  or RF, or the readings stop changing.
- It is a hint where to walk next, not a fix. Bearings crossing are the
  better tool once you have a directional antenna; the two together are
  better still.

The bearings' crossing: every two marks whose lines cross in front of
both (not within 2 degrees of parallel, not behind either, within 50 km)
give a point; the red square is their mean. Two parallel or diverging
bearings give none.

The map's sums use a flat local projection about you (a sphere of
6371 km): within a metre or so at fox-hunt distances (tens of km), not for
hundreds.

## The file

`\SHACKBOX\LOGS\FOX\FOXnnnn.CSV`, a new number each time the page is opened and
after CLEAR, after the highest number there or in an older card's
`\IC-705\FOX` (left where it is; with no `\SHACKBOX` the tracks go there
as before). The folder is named in one place with the card's other names,
`SDP_FOX` in `src/fs/sd_paths.h` (`docs/SD_LAYOUT.md`). The lines go to the
card every 5 s (or sooner when the buffer is half full); when the page is
left the rest are written before its memory is given back. With no card,
or the card too slow, lines are counted as lost and the status line says
so.

    kind,utc,t_s,lat,lon,s_db,scope_db,att,rf,bearing_deg
    S,2026-12-16T14:46:55Z,12.0,41.714000,-72.727000,-12,34,0,255,
    S,,13.0,,,-11,,0,255,
    B,2026-12-16T14:47:10Z,27.0,41.714100,-72.727000,,,,,135

`S` a reading, `B` a bearing marked; `t_s` seconds since the run started
(a tenth); `rf` the RF gain 0..255; `att` 1 with ATT on.

## Memory

The page's block (the last 1024 readings for the map, 8 bearings, the 8
strongest and two 1.5 kB halves of lines for the card: about 28 kB) is
taken from the heap when the page opens (`page_mem_take`) and given back
when it closes. With no room the page says "Not enough memory: close the
page, try again" and its keys say so; nothing is allocated, nothing
crashes. Always in RAM: a few pointers and the page's widgets' handles.

## Tests

- `src/tests/test_fox_log.c`: a reading a second (an uneven 7 ms loop
  gives 60 in a minute; a stall is not made up; the clock's wrap), the
  track's wrap, the map's projection and bearings, the guess on made-up
  hunts (above), bearings crossing (perpendicular, oblique, parallel,
  head on, behind, too far), readings with no position, the colours, the
  scope's level, the CSV lines written and parsed back, bad lines refused.
- `src/tests/test_fox_card.c`: on a FAT16 card image: the folder and file
  made, the head first, lines read back and parsed, the flush timing,
  CLEAR's new file, the next free number, no card, a full buffer; the
  page's block taken only when opened, refused with no room (and the
  malloc-failed hook never reached), written out and given back after the
  page closes, a page opened meanwhile waiting, fifty open-close rounds
  leaving nothing taken.
- `src/tests/test_menu_nav.c`: FOX's row and its way back.
- `tools/test_tx_paths.py`: the FOX sources name no transmit entry point.
- `sim/scripts/app_fox.txt`: a made-up hunt in the simulator (its `fox` and
  `gps` lines, docs/SIMULATOR.md), the screenshots.

Not tested: anything on the radio. Real signals, the real S-meter's and
scope's behaviour on 2 m and 70 cm, what ATT and RF gain do to the
readings, the real GPS's fixes and their jitter on foot or in a car, the
card's speed, and how the page feels in a hunt.
