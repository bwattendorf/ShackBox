# SCOUT: which bands are open, and to where (receive only)

MENU > MAPS > SCOUT. The radio hops FT8's dial frequencies band by
band, listens a few 15-second slots on each, decodes what it hears with the
FT8 receiver already on the radio, and puts each station on the CLOCK
page's world map by its locator, in its band's colour. A rough picture of
which bands are open and to where, worked out on the radio alone: no
network, no PC. Nothing is ever transmitted.

**Status: built and host-tested only, not yet run on a radio or on real
bands.** The screenshots come from the simulator's made-up decodes.

## The page

| | |
|---|---|
| a row a band | its colour on the map, its name, DEC (decodes this scan), FAR km and CALL (the farthest station placed by its locator), SL (slots listened to to their end), LAST (UTC of the last of them) |
| a touch on a row | ticks or unticks the band (one stays ticked); the band being listened to is highlighted |
| START / STOP | starts a new scan (the last one cleared) / stops |
| SLOTS | slots a band: 1, 2 (the default), 3, 4, a touch steps |
| MAP | the CLOCK page (its return goes to the radio's screen, as always) |
| return key, EXIT | DIGITAL, on SCOUT's row. Scout goes on running with the page closed |

Under the table: what it is doing ("Scouting 20m (2 slots a band), 17m in
9 s"), or how the last scan went ("Last scan 14:30-14:35 UTC, stopped"),
and why nothing would be heard (no UTC yet, the squelch closed, the
decoder's memory held by WSPR).

The ticks and SLOTS are kept until the radio is switched off (not saved
in SETTINGS.BIN).

## The bands

FT8's dial frequencies as the firmware already has them for the FT8
page's TUNE (`ft8_dials(0)`, app/ft8_view.c): 1.840, 3.573, 7.074, 10.136,
14.074, 18.100, 21.074, 24.915, 28.074, 50.313 and 144.174 MHz, all in USB,
all inside the IC-705's receive range. Nothing new was added to that
table.

## Timing

The slots are FT8's, from the GPS's UTC (the same clock the FT8 receiver
uses, `ft8_rx_utc_ms`); without the GPS's time Scout tunes the first band
and waits.

A band's last slot ends with its signals off the air by about 13.2 s;
Scout hops to the next band 14.5 s into it, between that slot's signals
and the next slot's. If the radio was busy then, the hop may still be made
up to 1 s into the next slot (as the FT8 receiver joins a slot late), and
otherwise waits for the next gap: never in the middle of a slot. Each slot
used is recorded with its band, and a decode is put on the band its slot
was on, even when it comes out after the hop. The slot under way when
Scout stops is dropped.

With 2 slots a band and all 11 bands ticked, a round takes 5.5 minutes.

## The map

On the CLOCK page, the scan (running, or the last one) is drawn over the
other stations: a small square for each locator heard on each band, in
the band's colour (the bands of one locator set a little apart so each
shows). Under the map, in the place of the digital voice calls while there
is a scan, "SCOUT 14:30-14:35" (and "now" while it runs) and the bands
listened to in their colours (dim: nothing decoded there). The scan's
stations also appear as FT8's green dots, as any FT8 decode does. The last
scan stays until the next START (or the radio is switched off).

Distances are great circles from the GPS's fix, else from SET > My
Station's grid; with neither, no FAR.

## One receiver

| | |
|---|---|
| HOTSPOT (MENU > DV > DV GW) | START is refused while LINK is on ("HOTSPOT is linked: unlink it first"); LINK is refused while Scout runs ("SCOUT is running: stop it first"), on the page and from the console |
| the FT8 page, the WSPR page | opening either stops Scout (the frequency and mode given back first) with a note |
| FT8 in background | held off while Scout runs; goes on by itself afterwards on an FT8 dial |
| anyone else tuning the radio | the main dial, a band key, MEMORY, SAT's TRACK ...: Scout notices 3 s after its last hop and stops, leaving the new frequency |

At STOP (and when the FT8 or WSPR page stops it) the frequency and mode
from before START are given back.

## Receive only

Scout never keys the transmitter: it only tunes (`radio_request`, USB)
and asks the FT8 receiver to decode (`ft8_rx_scout`), whose decodes for
Scout never reach the contact's sequencer (`ft8_tx_heard` is the page's
only). `tests/test_scout.c` runs every Scout path against counting stubs
of the transmit entry points (radio_tx_ask, tx_guard, ft8_tx_*, the
console's ft8 unlock) and checks none is called and the FT8 TX lock is
unchanged; `tools/test_tx_paths.py` checks Scout's sources name none.

## Memory

No new buffers for the receiver: the FT8 task's audio ring and the
decoder's work area are the FT8 page's. Scout's own state (the band
summary, 8 slots' bands, 128 map places of 4 bytes) and the page's labels
add about 1 KB of static RAM.

## Code and tests

| | |
|---|---|
| app/scout.c, scout.h | the hopping, the slot record, the summary and the places: pure, host-tested |
| app/scout_run.c, scout_run.h | the glue: the gui task's 100 ms poll, tuning, the FT8 receiver, the hotspot |
| app/scout_ui.c, scout_ui.h | the page |
| app/world_ui.c | the squares and the legend on the CLOCK map |
| app/ft8_rx.c, ft8_bg.c | `ft8_rx_scout`: FT8 decoded for Scout, background held off |
| tests/test_scout.c | the order, unticked bands, the wrap, hops only between slots, midnight, no time, the stop and the frequency given back, the hotspot, the FT8 page, the summary and the map's places from fed decodes, no transmit call |
| sim/scripts/scout.txt | the simulator's screenshots |

## Not tested

Everything on a real radio and real bands: how long a hop takes and
whether the first slot on a new band decodes as well as a later one (AGC,
the filters settling), the decode rate across bands, the squelch and AGC
on real signals, and how the page and map read in daylight.
