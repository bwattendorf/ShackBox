# XARA.BIN: XARA on the radio

XARA.BIN is a ShackBox app (docs/APPS.md): the XARA ARQ modem of
shackbox-modes (a port of x0rro's XARA, MIT; shackbox-modes
docs/XARA_PORT.md), a VARA-compatible HF data link, running on the
radio with nearly all of its RAM. Start it from **MENU > TOOLS >
APPS**; **EXIT** brings ShackBox back where you left it.

**Receive only, for now.** It cannot transmit until both of these are
set after their bench checks (docs/TX_STATUS.md): `TX_AUDIO_ARM_ENABLED`
(`src/drivers/radio.h`, 0) and `GEN_TX_BENCH_XARA` (`src/app/gen_tx.h`, 0).
Until then CONNECT says "TX locked (bench check first)". Receiving needs
neither. For the bench, XARA.BIN's own USB console has `gen_tx` as
APP.BIN's: `gen_tx unlock xara` (USB only, not saved, gone at the next
start), `gen_tx lock xara`, `gen_tx` alone for the list. SET > Function >
Transmit and TX on Test FPGA come from ShackBox with the hand-over
(docs/APPS.md); a power-on starts XARA.BIN with Transmit OFF.

## The screen

    XARA   listening                                      RX
    Us W1AW   Peer -
    Mode HF 2300 Hz (next CONNECT 2300)   14.105 MHz
    Bytes in 0  out 0  waiting 0   level 0
    S/N 0.0 dB   frames 0   CPU 21 ms/s
    Heap 6916 KB, 5390 used, peak 5420
    [note line]
    CONNECT  DISC  STOP  MODE  EXIT

- **State**: listening (ready, never answering by itself), calling,
  connected, ending; "no station" until our call is set (the console's
  `ft8 call CALL`, the same call FT8, WSPR and ARDOP use); "not memory
  enough" if the heap is short.
- **RX / TX**: TX while a frame of ours is on the air.
- **CPU**: the receiver's milliseconds per second of audio, the last
  second: under 1000 keeps up; the radio's other work needs some room.
- **CONNECT** calls `TARGET=` from `\SHACKBOX\XARA\XARA.TXT` at the
  bandwidth MODE shows (locked: see above). **DISC** ends the session in
  order, **STOP** at once (nothing more keyed), **MODE** steps 2300, 2750,
  500 Hz (500 needs 9 MiB: refused on the radio, see below), **EXIT** stops
  and goes back to ShackBox.

Tune with ShackBox before starting XARA: the app starts on ShackBox's
frequency and mode (USB for HF data) and does not change them.

## Getting data in and out: the card queue

The smallest link that needs no program on a PC: files in
`\SHACKBOX\XARA` (made by the app if missing), read and written while
no frame is on the air:

| File | |
|---|---|
| `XARA.TXT` | settings you write on a PC: `TARGET=CALL[-SSID]`, `MODE=500\|2300\|2750` (`#` comments) |
| `SEND.BIN` | bytes to send: in the next connected session it is given to the session from the start, then renamed `SENT.BIN` |
| `RECV.BIN` | every byte received, appended |

Over USB the console does the same by hand: `xara send TEXT` queues
bytes, `xara read` prints what came in (and not yet written to
`RECV.BIN`). A PC link that speaks VARA's TCP command and data ports
(so Winlink Express or Pat could drive it) is the next step: it is a PC
program bridging the USB serial port to two TCP ports, and is not done.

## The console (USB)

    xara                    the session, the receiver's time, the heap, the bench's result
    xara mode 2300          the bandwidth for the next CONNECT
    xara bench [HZ [S]]     the receive-only timing (below)
    xara send TEXT          bytes to the session
    xara read               bytes from it
    xara stop               STOP
    exit                    back to ShackBox (as EXIT)
    info                    the heap of FreeRTOS and XARA's

`put`, `get` and `load` are refused while XARA runs: their staging area
is part of XARA's heap (docs/APPS.md).

## The receive-only timing: `xara bench`

`xara bench 2300 60` feeds 60 s of noise (xorshift32, fixed seed: the
same every time, on the radio and the PC) through a receiving station at
2300 Hz, as fast as the CPU goes, and gives the time one second of audio
took. It runs in XARA's own task with no session (refused during one);
nothing is keyed. `xara` shows the result when it is done:

    bench: HF 2300 Hz, 60000 ms of audio in 1800 ms: 30 ms a second (heap peak 5400000)

The same on the PC, for comparison (`make -C src xara-bench-pc`, the
host build of the library):

    src/build/test/xara_bench_pc 2300 60

It prints the noise figure, then a second one: a call recorded from a
calling station and played to a listening one (decoder and answer). On
the PC (32-bit build, 2026-12-18) the library takes 26.6 ms a second at
HF 2300, 28.0 at 2750, 37.4 at 500, in two-station runs
(shackbox-modes `tests/xara_cost.rs`).

## Memory

XARA.BIN lends the library everything it does not use itself, in four
spans (`app_kit_spans`, docs/APPS.md): 4.98 MB above the program, 768 KB
of the staging area, 704 KB after BOOT.BIN, 92 KB of APP.BIN's high
RAM: **6,819,840 bytes (6.50 MiB)** with update 10, 4 KB more than a
station needs, printed (and refused if short) at each build
(`tools/app_room.py`). A station needs `sbx_xara_heap_need(mode)`:
HF 2300 and 2750 6.5 MiB (the calling station's measured peak is
5.4 MB, the answering one's 6.0 MB, 32-bit), HF 500 and FM 9 MiB, more
than the radio has: refused. If the library runs out anyway it stops
(its panic handler); the screen and console show the heap's use and
peak so that this can be watched on the radio.

## Transmit (when unlocked)

Every frame is one transmission on the shared path (`app/gen_tx.c`,
AUDIO at 12 kHz), under tx_guard's source `TXG_SRC_XARA`: at most 9 s a
frame, 10 frames in a row with none heard back, 60 an hour, or 240 an
hour **only** inside a session started by the operator's CONNECT (a
touch on the panel; console input is no touch), 1 s apart; the session's
limit ends with DISC, STOP, Transmit OFF, or 10 minutes with no frame.
The operator-idle stop, the band plan, the SWR trip, the time-out timer,
Max TX Power (100 % unless saved) and the Transmit switch (and a touch since
the start) hold as for everything else. A frame refused or cut ends the
session; nothing retries by itself. The station's CW ID is the
library's own (at the end of a session and every 10 minutes in it),
part of the modem's audio. The firmware never turns the library's
listen on: it never answers a call by itself.

## Checks on the radio (receive only)

1. Copy `build/card/IC-705/APPS/XARA.BIN` to `\IC-705\APPS\` on the card.
2. MENU > TOOLS > APPS: XARA 0.1, about 1 MB, "TX". START. The screen
   goes from the APPS page to XARA's with nothing between.
3. `info` and `xara` on the console: the heap (6.75 MiB lent), "TX locked".
4. Tune a quiet HF frequency in ShackBox first, or a VARA HF signal:
   `xara` shows the CPU figure, S/N and frames heard.
5. `xara bench 2300 60` (about a minute or less): note the ms a second;
   compare with `xara_bench_pc 2300 60` on the PC.
6. EXIT: ShackBox back on the APPS page, same frequency and mode.
