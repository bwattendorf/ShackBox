# ACARS receive (MENU > LISTEN > ACARS)

Since beta.4 the page is a card app, `\IC-705\APPS\ACARS.BIN` (`src/apps/acars`,
docs/APP_PLATFORM.md), started by its tile.

ACARS is the text link between aircraft and the ground on the VHF airband:
2400 bit/s MSK (1200 and 2400 Hz tones) on an AM carrier, on a handful of
channels. ShackBox decodes it from the AM receive audio the radio already
sends the ARM, with shackbox-modes' ACARS decoder (`crates/acars`, its C
interface `src/include/shackbox_acars.h`).

**Receive only.** Nothing on this page transmits, and airband transmit is
not possible: the transmit band plan (`drivers/tx_guard.c`) allows the
amateur bands only, so 108 to 137 MHz is refused before anything keys
(`tests/test_tx_guard.c` checks it on the ACARS channels), and
`tools/test_tx_paths.py` checks that the page's sources name no transmit
entry point.

**The law where you are.** Listening to airband data, keeping it, or
passing it on is restricted in some countries: in the UK it is an offence
to listen to it without authority (Wireless Telegraphy Act 2006 s.48), in
Germany too, and Japan forbids divulging or using what is heard. In the US
listening is allowed. Whether you may use this page, and keep what it
saves, is your responsibility. SAVE can be turned off.

## The page

Opening it tunes the radio to the ACARS channel chosen last (131.550 MHz at
first) in AM, and starts the decoder; leaving it stops the decoder and puts
the radio back on the frequency and mode it had.

- **The list:** the newest message first: UTC (from the GPS; `--:--`
  without it), registration, flight, label, the start of the text. A
  message whose block check (BCS) failed is shown amber with `BCS!`: its
  text may be wrong. One carrying a position is shown cyan.
- **A touch on a row**, or MULTI and READ: the message whole. Its head
  (registration, flight, label, block), when and where it was heard, the
  BCS's answer, the position, and the text; a touch on the text pages down,
  a touch on the head (or BACK, or LIST) goes back to the list.
- **Positions** (labels H1 and 20, `POS` then N/S five digits and E/W six)
  are shown as text, for example `43.312N 123.174W`, marked **UNCONFIRMED**:
  the decoder reads the digits as thousandths of a degree, which has not
  been confirmed on enough real messages. They are not drawn on the map.
- **CHAN:** the next channel: 131.550 (worldwide), 131.725 (Europe),
  130.025, 129.125, 130.450, 131.125 MHz (North America and others). The
  key shows the channel the radio is on, `-` if none. Where the radio
  cannot receive AM, the page says so and does not tune.
- **SAVE** (on at start): each message appended to the card (below).
- The line under the list: blocks decoded, blocks whose BCS failed, and the
  decoder's share of the CPU over the last second of audio. With the radio
  not in AM, or the squelch closed, it says that instead.

The squelch must be open: the audio the decoder hears is what the speaker
gets before the volume. Since #288 SQL from 1 % up closes it in AM on an
empty channel, and opens some 50 ms into a burst, whose start is then lost:
set SQL to 0 here.

## On the card

`\SHACKBOX\ACARS\ACARS.TXT` (`\IC-705\ACARS\` if the new folder could not
be made, `docs/SD_LAYOUT.md`), a record a message, appended:

```
2026-12-17 15:04:00 UTC 131.550 MHz N0SBX1 XX1234 H1 block 3 mode 2 BCS ok
M01AXX1234POSN43312W123174,350
Position (UNCONFIRMED scaling): 43.312N 123.174W, sent as N43312W123174

```

(`(no GPS time)` without a clock; `BCS FAILED`, `incomplete` and `parity
errors` when so; control characters as `.`; CR LF line ends.) When
`ACARS.TXT` would pass 256 KB it is renamed `ACARS1.TXT` (an older
`ACARS1.TXT` is deleted) and a new `ACARS.TXT` begins, so the two files
together stay under 512 KB. The records wait in a 2 KB queue for the
card's task; with no card, or the card too slow, they are counted as lost,
not kept. `tools/release.py` and `tools/shackbox_setup.py` treat the
folder as private, like NAVTEX's.

## Memory and time

While the page is open its block comes from the heap (the audio ring, the
16 to 12 kHz filter, the list of the newest 40 messages with 8 KB of text:
about 19 KB) with the task's 8 KB stack; both go back when it closes. Kept
all the time: the card's queue and the page's reader buffer (about 6 KB of
.bss) and the decoder's own state inside the library (5.9 KB).

The decoder's time: about 0.5 ms per second of audio on a PC (the host
test, `tests/test_acars_rx.c`). **Not measured on the radio's ARM yet**;
the page shows it (CPU %) once it runs there.

## Tested

- Host tests: `tests/test_acars_msg.c` (the list, rows, records,
  rotation) and `tests/test_acars_rx.c` (the card on a FAT image: append,
  rotation, SAVE off, a full queue, no card; the heap block taken and given
  back; and the whole path, synthetic ACARS audio made from the format at
  the feed's 16 kHz, through the 16 to 12 kHz filter and the real decoder
  into the list, a position and a failed BCS included).
- The simulator: `sim/scripts/app_acars.txt` (made-up messages; the simulator
  does not run the real decoder).
- **Not yet on a radio**: the AM audio on the airband, the decoder on the
  ARM, its CPU time and stack.

Not done yet: positions on the map/radar (waits for the scaling to be
confirmed), VDL Mode 2 (needs a wider IQ path than the audio).
