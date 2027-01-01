# AIS ship tracking (MENU > DIGITAL > AIS)

Ships' AIS messages on 161.975 MHz (channel A) or 162.025 MHz (B), as a
list and on a radar around the GPS's position, saved to the card as NMEA.
**Receive only**: while the page is open every keying is refused (the
screen says "TX refused: a receive-only page is open"). **Not for
navigation.**

## Read this first: what does not work yet

1. **The channel (widened 2026-12-31, issue #256).** AIS is 9600 bit/s
   GMSK in a 25 kHz channel. The page used the digital modes' 12.5 kHz
   channel (`src/dsp/armlink.c`), which cuts into the signal. It now asks
   the DSP for a 20 kHz one (the word 5A, `KIT_DISC_25K`): the card's
   `DSPPROG.BIN` must be of the same update. `src/tests/test_link_wide.c`
   runs bursts in noise through the DSP program's own code and the decoder,
   narrow and wide: the wide one is worth about 1 dB (28 ships of 40
   against 24 at 12 dB carrier to noise in 25 kHz; the same when strong).
   So the narrow channel was not why the page heard nothing on the radio;
   the bottom line now shows the strongest signal since the channel was
   tuned, to tell "nothing on the antenna" from "there, and not read".
2. **The decoder's bit order (fixed).** ITU-R M.1371-1 section 3.3.7:
   data "should be grouped in bytes of 8 bits from top to bottom of the
   table ... Each byte should be output with least significant bit first"
   (its example: the byte `TTTTTTDI` goes out as `IDTTTTTT`). The library
   used to reverse each byte once more (shackbox-modes 09c4476c), which
   the CRC does not catch; that was put right in shackbox-modes b5464d99
   (`crates/ais` `rx.rs` `frame()`, with a test burst built from the
   standard). This firmware's host test (`src/tests/test_ais_rx.c`) makes
   bursts the M.1371 way and passes against a library with that fix, so
   the whole path (decoder, listener, ring, task, table, card) is checked
   on the PC. Build with a library from b5464d99 or later.
3. Nothing here has run on a radio or heard a real ship.

## Using it

MENU, page 2, DIGITAL, AIS.

- The page tunes channel A, 161.975 MHz, on the digital modes' receive
  path (DMR's in ShackBox's DSP program from the card). The speaker is
  quiet meanwhile. Without ShackBox's `DSPPROG.BIN` it says it cannot
  tune and leaves the radio alone.
- One receiver hears one channel. CHAN switches A and B.
- Closing the page (EXIT or the return key) puts the radio back on the
  frequency and mode it had, then allows transmit again.

The list (newest first; a ship not heard for 10 minutes is grey):

| Column | What it is |
|---|---|
| MMSI | the ship's identity, 9 digits |
| NAME | from its voyage data (type 5) or class B static data (type 24); the call sign until then; "-" none yet |
| POSITION | degrees and minutes, "---" none yet |
| COG SOG | course over ground (degrees) and speed (knots), "---" not available |
| AGE | since it was last heard |

A touch on a row (or MULTI) opens the ship: name, call sign, MMSI, class
(A, B), ship type number, navigational status, position, distance and
bearing from here (with a GPS fix), course, speed, heading, when heard and
how many messages. A touch on its head, or BACK, closes it.

RADAR draws the ships with a position around you (the cross; north up),
with range rings; IN and OUT (or MULTI, in the radar) change the scale. Without a GPS fix it says so and draws none (the list still has
their positions).

| Key | What it does |
|---|---|
| CHAN | channel A (161.975) or B (162.025) |
| RADAR / LIST | the view |
| IN, OUT | the radar's scale (1-2-5 steps, 5 m to 50 km a pixel) |
| SAVE | ON (the default): each message appended to the card |

The line under the list counts bursts with a good CRC, short ones, card
losses and the decoder's share of the CPU. "No discriminator samples"
means nothing comes from the DSP.

## The card

With SAVE on, each message's `!AIVDM` sentences (as a chart program reads
them, with the channel) are appended to `\SHACKBOX\AIS\AIS.TXT`
(`\IC-705\AIS` on a card whose `\SHACKBOX` could not be made;
docs/SD_LAYOUT.md). The file has sentences only (no times), so programs
that take an NMEA log can read it. Past 256 KB it becomes `AIS1.TXT` (an
older one deleted). No card, or the card too slow: counted lost on the
page, not kept waiting.

## How it works

- `src/apps/ais/ais_ui.c`: the page.
- `src/apps/ais/ais_rx.c`: a listener on the discriminator (`voc_link_listen`,
  `src/app/voc_cmd.h`, in the app `src/apps/kit/kit_disc.c`; setting it refuses every keying, `tx_guard`
  `TXG_RX_PAGE`) copies the 24 kHz samples into a ring; a task of its own,
  made when the page opens, feeds shackbox-modes' AIS decoder
  (`include/shackbox_ais.h`) and keeps the ships. The ring, the ship table
  (32 ships) and the card's queue are one heap block (about 23 KB, and 8
  KB for the task's stack) lent while the page is open, given back when it
  closes.
- `src/apps/ais/ais_msg.c` (pure, host tested): the ship table (fields merged
  by MMSI; the one heard longest ago makes room), the list's columns,
  positions as text, and where a ship is from here: flat earth near us
  (a minute of latitude 1852 m, of longitude times the cosine of the
  latitude, by its series in integers), distance and bearing, no floats.
- The radar is drawn here: shackbox-modes' radar (`shackbox_radar.h`)
  places APRS's stations only.

## Tests

- `src/tests/test_ais_msg.c`: merging (types 1, 3, 5, 18, 24 A and B), "not
  available" values, making room, newest first, position text and its
  rounding, the columns, the cosine (0, 45, 60, 90 degrees), offsets (a
  minute north 1852 m, east at 60 degrees 926 m, across the date line),
  distance, bearing in all quadrants, rotation.
- `src/tests/test_ais_rx.c`: the listener, the card on a FAT image
  (append, rotation, SAVE off, full queue, no card), the heap block and
  its drain, no room. With a host build of libshackbox_modes.a: class A
  and B bursts made from M.1371 through the whole path (see 2 above:
  passes with shackbox-modes b5464d99 or later, fails with 09c4476c).
- `src/tests/test_tx_guard.c`, `tools/test_tx_paths.py`: every keying
  refused while the listener is set; the page tunes only by
  `radio_request()` on the receive path, after the listener, and names no
  transmit entry point.
- `sim/scripts/app_ais.txt`: the page in the simulator with made-up ships.

## Not yet checked (on the radio)

- Everything above in "what does not work yet".
- The decoder's share of the CPU on the ARM (on the page).
- Real ships, on both channels, near a harbour.
