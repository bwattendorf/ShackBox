# POCSAG paging (MENU > DIGITAL > POCSAG)

Pager messages heard on an FM channel, shown as a list and saved to the
card. **Receive only**: while the page is open every keying is refused
(the PTTs, the console, FT8 and every automatic source; the screen says
"TX refused: a receive-only page is open").

Built and tested on the PC (host tests, the screen simulator). On a radio a
tester (datosg, #136) read three pages of a real VHF transmitter with rc.2:
1200 bit/s, alphanumeric. The rest is under *Not yet checked* below. The log
never holds a pager's address (RIC).

## Using it

MENU, page 2, DIGITAL, POCSAG.

- If the radio was in FM (or a digital voice mode) the page stays on that
  frequency; otherwise it tunes DAPNET's amateur paging channel,
  **439.9875 MHz**. CHAN switches between the two.
- The page puts the radio on the digital modes' receive path (DMR's, in
  ShackBox's DSP program from the card): a 12.5 kHz channel and the flat
  FM discriminator at 24 kHz, without FM's de-emphasis and 3 kHz audio
  filter, which would smear the data. The speaker is quiet meanwhile.
  This needs ShackBox's `DSPPROG.BIN` on the card (the same as DMR, P25,
  NXDN and the others); without it the page says it cannot tune.
- Closing the page (EXIT or the return key) puts the radio back on the
  frequency and mode it had, then allows transmit again.

The list shows the newest page first, a row each:

    UTC        RIC     F BAUD TEXT
    15:04:18   99001   3 1200 A LONGER MADE-UP PAGE: ...
    15:04:13   99001   3 1200 ERR! K1ABC DE N0CALL: ...
    15:04:10 1234565   1 1200 TONE

- **RIC**: the pager's address (21 bits, 1 to 2097151).
- **F**: the function bits (0 to 3). Function 0 is read as numeric, 1 to
  3 as alphanumeric, the common custom (some networks differ).
- **BAUD**: the bit rate it came at: 512, 1200 or 2400.
- **ERR!** (amber): codewords the decoder could not put right; the text
  may be wrong there. Up to two wrong bits a codeword are put right.
- **TONE**: a tone-only page (an address, no text).

A touch on a row, or MULTI and READ, opens the page whole: its address,
function, kind, bit rate, time, frequency, and how many bits were put right
(or codewords not). A touch on its head, LIST, or BACK goes back.

Keys:

| Key | What it does |
|---|---|
| CHAN | the frequency the page found (if it was FM) or DAPNET's 439.9875 |
| BAUD | ALL (512, 1200 and 2400 side by side, the default), 512, 1200, 2400 |
| RIC | the address filter: type a pager address to keep only its pages; empty for all. Pages to other addresses are counted ("other RIC") |
| SAVE | ON (the default): each page appended to the card |
| READ / LIST | the page picked, whole; back to the list |

The line under the list counts batches, pages and codewords not put right,
and the decoder's share of the CPU. "No discriminator samples" there means
nothing is coming from the DSP (no ShackBox DSP program, or the radio left
the digital receive path).

## The card

With SAVE on, each page is appended to `\SHACKBOX\POCSAG\POCSAG.TXT`
(`\IC-705\POCSAG` on a card whose `\SHACKBOX` folder could not be made;
docs/SD_LAYOUT.md):

    2026-12-17 15:04:09 UTC 439.987500 MHz RIC 1234565 function 3 ALPHA 1200 bit/s
    K1ABC DE N0CALL: SAMPLE PAGE

    2026-12-17 15:04:10 UTC 439.987500 MHz RIC 208 function 0 NUM 512 bit/s, 1 codewords NOT put right
    555-0100

The time is the GPS's (UTC); without a fix the line starts "(no GPS time)".
Past 256 KB the file becomes `POCSAG1.TXT` (an older one deleted), so the
two together stay under 512 KB. With no card, or the card too slow,
records are counted lost on the page, not kept waiting. The file is
private: pagers carry personal messages.

## Is it legal to listen?

Not everywhere. Amateur paging (DAPNET) is meant to be heard, but many
countries forbid listening to, keeping or passing on commercial or public
service paging. That is the listener's responsibility; the page says so.

## How it works

- `src/apps/pocsag/pocsag_ui.c`: the page.
- `src/apps/pocsag/pocsag_rx.c`: a listener on the discriminator
  (`voc_link_listen`, `src/app/voc_cmd.h`, in the app `src/apps/kit/kit_disc.c`; setting it refuses every
  keying, `tx_guard` `TXG_RX_PAGE`) copies the 24 kHz samples into a ring;
  a task of its own, made when the page opens, feeds shackbox-modes'
  POCSAG decoder (`include/shackbox_pocsag.h`, `sbx_pocsag_*`) and keeps
  the pages. The ring, the list and the card's queue are one heap block
  lent while the page is open (about 30 KB with the task's stack), given
  back when it closes, after the card has had the last pages.
- `src/apps/pocsag/pocsag_msg.c`: the list, the rows, the card's records (pure, host
  tested).

The decoder (shackbox-modes, crates/pocsag) finds batches by their sync
word in either polarity, puts right up to two wrong bits a codeword
(BCH(31,21) and parity), and decodes all three bit rates side by side.

## Tests

- `src/tests/test_pocsag_msg.c`: the list (dropping the oldest by count
  and by text), the filter and what may be typed for it, rows, the reader's
  text, the card's records, rotation.
- `src/tests/test_pocsag_rx.c`: the listener set only once the decoder is
  there and let go at once on close; the card on a FAT image (append,
  rotation, SAVE off, the filter, a full queue, no card); the heap block
  given back (and refused without the room, with no listener set). With a
  host build of libshackbox_modes.a (`SBX_MODES_HOST_LIB`), pages made in
  the test from ITU-R M.584 (BCH, sync, idle, address and message
  codewords, 7-bit and BCD text) as +-4.5 kHz FSK at 24 kHz go through the
  listener, the ring, the task and the real decoder: 1200 alphanumeric,
  512 numeric and 2400 bit/s pages read back exactly, the filter, and 1200
  only. Without the host library that part says it did not run.
- `src/tests/test_tx_guard.c` (`rx_page_hold`), `tools/test_tx_paths.py`:
  every keying refused while the listener is set; the page tunes only by
  `radio_request()` on the receive path, only after the listener is set,
  and names no transmit entry point.
- `sim/scripts/app_pocsag.txt`: the page in the simulator with made-up pages.

## Not yet checked (on the radio)

- That the DSP's digital-mode path passes POCSAG cleanly: the 12.5 kHz
  channel filter (+-6.25 kHz) against +-4.5 kHz deviation (2400 bit/s
  pages reach a little past it), and the discriminator's level and
  polarity on a real signal.
- Real pages: DAPNET on 439.9875 MHz (or a pager transmitter on the bench,
  into a dummy load, by its owner), at each bit rate.
- The decoder's share of the CPU on the ARM (shown on the page), and that
  the vocoders' task keeps up with the listener.
- That closing the page puts the radio back and transmit is allowed again
  (the host tests check the logic, not the radio).
