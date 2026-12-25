# dPMR receive (SET > DV MODES > dPMR)

dPMR calls heard: who called whom (the 24-bit IDs), the channel code,
voice or data, emergency, and how each call ended; voice through the
radio's AMBE+2 decoder. **Receive only**: while the page is open every
keying is refused (the screen says "TX refused: a receive-only page is
open").

Built and tested on the PC only (host tests, the screen simulator). It has
not heard a real dPMR radio. **Voice is untested**: see below.

## Using it

MENU, SET, DV Modes, the last row (dPMR).

- If the radio was in FM (or a digital voice mode) the page stays on that
  frequency ("found"); otherwise it tunes dPMR446 channel 1,
  446.103125 MHz. CH steps through dPMR446's 16 channels (446.103125 to
  446.196875 MHz, 6.25 kHz apart) and back to the frequency found.
- The page puts the radio on the 6.25 kHz digital receive path (NXDN48's,
  in ShackBox's DSP program from the card): a 6.25 kHz channel and the flat
  FM discriminator at 24 kHz, which suits dPMR's 4FSK (2400 symbols a
  second, +-1050 and +-350 Hz). Without ShackBox's `DSPPROG.BIN` it says it
  cannot tune and leaves the radio alone.
- Closing the page (EXIT or the return key) puts the radio back on the
  frequency and mode it had, then allows transmit again.

The page shows the call now (calling ID > called ID, voice or data, the
communications mode M, frames and those whose control channel failed its
CRC, EMERGENCY), the last calls (newest first, up to 8, kept while the
radio is on):

    15:04:09 1234567 > 7654321 CC 12 VOICE 37 END
    15:04:16 1000001 > 2000002 CC 12 DATA 12 END
    15:04:18 4242 > 7654321 CC 12 VOICE 80  EMERG

and, at the top, the channel code heard next to the one this frequency
should carry by the standard's rule (shackbox-modes' `cc_for_freq`).
A call ends with its END frame ("END"), the decoder's lost call
("LOST"), or 3 s without a frame ("--").

| Key | What it does |
|---|---|
| CH | the frequency found, or dPMR446 channels 1 to 16 |
| VOICE | ON (the default): voice calls to the AMBE+2 decoder and the speaker |
| POL | NORM or INV: the discriminator's polarity, if a receiver has it turned over |
| CLEAR | the list of calls emptied |

IDs are shown as the 24-bit numbers sent; dPMR radios often show them
differently (as 7-digit "common IDs" with wildcards), which is not done
here.

## Voice: untested

dPMR (ETSI TS 102 658) carries AMBE+2 voice at 3600 bit/s (2450 voice
and 1150 FEC), four 72-bit blocks in each 80 ms payload frame. DMR carries
the same vocoder's 72-bit frames, and the firmware's AMBE+2 decoder plays
those (`modes/dmr.c`, `dv_voice(1, frame, 9)`). The page hands dPMR's
blocks to the same decoder the same way, as they come from shackbox-modes
(its reading: voice TCH is not scrambled). Whether dPMR's 72-bit blocks are
exactly DMR's, bit for bit and in the same order, has not been checked:
no dPMR recording or radio was available, and the library's decoder was
tested only on its own test encoder's signals. If the speaker gives
noise on a real dPMR call, turn VOICE off; the IDs and the call list do
not depend on it.

Data calls (communications mode 2 and up) and calls opened by a packet
header are never sent to the vocoder. That modes 0 and 1 are voice is
from TS 102 658's communications mode field, read here but not checked
against a real radio.

## How it works

- `src/apps/dpmr/dpmr_ui.c`: the page.
- `src/apps/dpmr/dpmr_rx.c`: a listener on the discriminator (`voc_link_listen`,
  `src/app/voc_cmd.h`, in the app `src/apps/kit/kit_disc.c`; setting it refuses every keying, `tx_guard`
  `TXG_RX_PAGE`). Its samples go straight to shackbox-modes' dPMR decoder
  (`include/shackbox_dpmr.h`) in the vocoders' task, as the digital voice
  modes' receivers run there; its events become calls, and a voice call's
  blocks go to `dv_voice` as DMR's do. No heap and no task of its own: the
  calls are a few hundred bytes.
- It is not a `struct dv_mode` (that has a transmitter); it is a
  `struct dv_listen`, which has none.

## Tests

- `src/tests/test_dpmr_rx.c`: the listener set and let go, the decoder
  restarted with the polarity chosen, a polarity change reaching it;
  headers, frames, IDs, END and lost calls as calls (IDs cut to 24 bits,
  channel code, voice or data, packet, emergency, frames, CCH failures,
  late entry, the same IDs again soon: the same call, quiet for 3 s: over);
  voice blocks to the vocoder (codec 1, 9 bytes, four a frame), never with
  VOICE off or for data or a packet call; the ring of 8; CLEAR; the rows;
  dPMR446's channels. The decoder's events are scripted in the test (the
  decoder is tested in shackbox-modes).
- `src/tests/test_menu_nav.c`: the page goes back to DV MODES.
- `src/tests/test_tx_guard.c`, `tools/test_tx_paths.py`: every keying
  refused while the listener is set; the page tunes only by
  `radio_request()` on NXDN48's receive path, only after the listener is
  set, and names no transmit entry point.
- `sim/scripts/app_dpmr.txt`: the page in the simulator with made-up calls.

## Not yet checked (on the radio)

- A real dPMR signal: sync, channel codes, IDs, END.
- Voice (above).
- That the 6.25 kHz channel and the discriminator's level suit real dPMR
  radios, and whether POL is needed.
- The decoder's share of the vocoders' task on the ARM.
