# The packet BBS and the packet link (MENU > DIGITAL > BBS)

NOT BENCH-TESTED. Since 2026-12-25 (Bruce) it is no longer locked: it keys
when Transmit is ON and AUTO or CONN is used (both are OFF at every
start). The bench check below against a second TNC has still to be done.

## What it does

The BBS page has always listened: every frame heard (HEARD), the connect
requests to the BBS's call (CONNECTS), and the mail kept on the card
(MAIL, `\SHACKBOX\BBS\MSGnnnnn.TXT`, one file a message). This adds
transmit, two ways, one link at a time:

- **AUTO** (the switch at the top left): the BBS answers a station that
  connects to its call by itself, under automatic control (FCC 47 CFR
  97.221), and gives the caller the BBS's commands on the mailbox.
- **TERM** (the fourth view): the operator connects to another station
  by hand (CONN, then the call), types lines (SEND), and ends it (BYE).
  This is attended operation: the operator at the radio is the control
  operator.

The link is shackbox-modes' AX.25 connected-mode link (`sbx_ax25_*`,
version 2.0, modulo 8), already linked into the firmware with the APRS
modem. Its frames go out as 1200-baud Bell 202 AFSK sent as FM deviation
(the APRS beacon's way: the SHARC's digital modulator, gen_tx's FREQ
carrier, FM only, 3 kHz peak deviation), and come in on the APRS receive
path the BBS's monitor already uses.

The BBS's call is My Call (SET > My Station, the `ft8 call`) with the
BBS's SSID (SSID on the page, -1 by default). The owner (My Call) may read
and kill every message.

## Automatic control (AUTO), Bruce's decisions (2026-12-18)

AUTO is **OFF at every start** (never saved) and is turned ON only by a
touch on the panel, with Transmit ON (SET > Function) and the BBS unlocked.
It goes OFF again by itself when Transmit is turned OFF, when the lock is
put back, or when another transmit mode is armed (only one mode is armed
at a time). While ON the switch is amber and the line beside it says what
the BBS would do now ("answering", or why not).

It answers only while all of these hold, and checks them again all
through a connection (a connection is ended when one stops holding):

1. **The 97.221 segments, 6 m and up only** (tx_guard_auto_digital,
   `src/drivers/tx_guard.h`). 97.221(b) allows automatic control of a
   station sending RTTY or data "on the 6 m or shorter wavelength bands"
   and on nine HF segments; Bruce: 6 m and up only, the HF segments
   refused too. On 6 m and up the segments are where 97.305(c) authorizes
   RTTY and data:

   | Band | Segment | From |
   |---|---|---|
   | 6 m | 50.100 - 54.000 MHz | 97.221(b), 97.305(c) |
   | 2 m | 144.100 - 148.000 MHz | 97.221(b), 97.305(c) |
   | 70 cm | 430.000 - 450.000 MHz (420 with `TX_GUARD_70CM_FROM_420`, Line A) | 97.221(b), 97.305(c), 97.303(m) |

   ShackBox keeps out of these inside them (band plans, not the rule):
   50.0-50.3 (CW, SSB, beacons, the DX window), 144.0-144.3 (weak signal,
   beacons), 144.38-144.40 (APRS on 144.39), 145.8-146.0 and 435-438
   (satellites), 432-433 (weak signal, EME). The whole FM emission
   (+-8 kHz) must be inside a segment and touch no keep-out. FM only.
   With any band plan but the US one (a J radio, or TX Band Plan Japan,
   UK, EU, Narrowest) AUTO never answers: 97.221 is US law, and other
   countries' rules for unattended stations are not modelled.
   Read 2026-12-18 from the eCFR text (law.cornell.edu's copy). A
   programmer's reading, not legal advice.
2. **Its own limits** (`src/app/pkt_auto.h`, settable: below): by
   default 4 connections answered an hour (from the first), 60 s rest
   after each, 10 minutes a connection, 2 minutes with nothing from the
   caller, 60 s keyed in a rolling hour; frames of at most 128 bytes of
   text, 2 frames before an acknowledgement; at most 4 frames and 5 s a
   transmission (fixed).
3. **tx_guard's** (every keying): Transmit ON, Max TX Power (100 % by
   default), the band plan, the region hold, the SWR trip, the time-out
   timer, TXG_SRC_BBS's rule (10 s key-down, 5 key-ups without a reply,
   30 key-ups an hour, 120 while AUTO answers (Bruce, 2026-12-28), 3 s
   apart). **The automatic-transmit watchdog
   (no touch for SET > Function > Auto TX minutes: every automatic
   keying refused) does not hold the BBS while AUTO is ON**: Bruce,
   2026-12-18, its one named exception (`tx_guard_bbs_auto`,
   `src/drivers/tx_guard.h`). It covers only TXG_SRC_BBS answering under
   AUTO, and only on a dial inside the 97.221 segments on 6 m and up in
   FM; outside them the watchdog holds the BBS as before. Every other
   automatic source, the timed APRS beacon included, and the operator's
   own connection (TERM) still stop after Auto TX minutes without a
   touch, if a time is set (OFF by default since 2026-12-27). A cut (SWR, TOT, key-down) still stops the BBS until a touch,
   and AUTO is still OFF at every start and goes OFF with Transmit OFF.
4. **The channel is clear** (`src/app/pkt_csma.h`): never keyed while
   the squelch is open or a frame was heard in the last 300 ms; then
   p-persistence (64/256 a slot) on 100 ms slots, as a KISS TNC's PERSIST
   and SLOTTIME. Set the squelch so it closes on a quiet channel: with it
   open the BBS never sends.

### Setting AUTO's limits (Bruce, 2026-12-18)

The BBS page's AUTO LIMITS view (VIEW until it shows; a touch on a limit
types a new value) and the USB console's `bbs` (list) and
`bbs set NAME VALUE` (the USB console only, not Wi-Fi or Bluetooth) set
them. Each has a hard range in the code (`src/app/pkt_cfg.c`); a value
outside it is refused and nothing changes (never clamped):

| Name (console) | What | Range | Default |
|---|---|---|---|
| `conns` | connections answered an hour | 1-10 | 4 |
| `conn` | minutes a connection at most | 1-30 | 10 |
| `idle` | minutes with nothing from the caller | 1-10 | 2 |
| `keyed` | seconds keyed in a rolling hour | 10-300 | 60 |
| `rest` | seconds after a connection before the next | 10-600 | 60 |
| `frame` | bytes of text a frame | 32-256 | 128 |
| `window` | frames before an acknowledgement | 1-7 | 2 |

They take effect at once (frame and window when the link is next down)
and are kept on the card in `\SHACKBOX\BBS\BBS.CFG` (24 bytes: "PKTC", a
version, the values, a CRC-16/X.25), read when the BBS page first opens;
a file that is missing, damaged, of another version or with a value out
of range gives the defaults (the log says so). Not in the radio's
settings. A change made with `bbs set` before the page was opened is
written when it is.

They only move AUTO's own limits inside these ranges. Nothing else
changes: TXG_SRC_BBS's rule (10 s, 5 tries, 120 key-ups an hour under
AUTO, 3 s), the 97.221 segments and keep-outs, Transmit OFF, AUTO OFF at every start, the
watchdog (and its one exception for AUTO) and 5 s / 4 frames a
transmission are as above. With a connection over 10 minutes the call still goes out at
least every 10 minutes (97.119(a)): it is in every frame the BBS sends,
and the link polls the caller every 2 minutes when nothing else is sent.

Outside the segments (or with AUTO OFF) the link's call is changed to
`Q0DEAF`, a call no station has, so the link does not even answer a
connect with DM: nothing is sent at all.

**Station identification (97.119).** Every AX.25 frame the BBS sends
carries its call in the source address (ASCII, the emission's digital
code, 97.119(b)(3)); a connection lasts 10 minutes at most and ends with a
DISC from that call. So the call is sent at the end of each communication
and at least every 10 minutes without an extra ID frame.

## The BBS's commands (what a caller types)

Lines end in CR; small letters, whole words (`LIST`, `READ 3`) and `R3`
are taken too.

| Command | What |
|---|---|
| `L`, `L n` | list: the caller's mail, mail the caller sent, the bulletins; N marks new mail; `L n` the newest n |
| `LM`, `LN`, `LB` | only mail to the caller, only the new, only bulletins |
| `R n`, `RM` | read message n; the caller's next new one |
| `S call` (`SP`) | send: the subject on the next line, then the text; `/EX` alone on a line ends it |
| `SB topic` | a bulletin, for everyone to read (`ALL`, `SALE`, `NET`: a name without a digit) |
| `SR n` | reply to message n (alone: to the last one read) |
| `K n`, `KM` | kill message n (the caller's own); all the caller's read mail |
| `G`, `G n` | the games; play one. `/Q` leaves it, `/NEW` starts it afresh |
| `W`, `D n` | the operator's text files on the card (`*.TXT` in the BBS folder, up to 32 kB); read file n |
| `J` | the stations heard; `U` the last callers |
| `T` | talk to the operator (the lines come on the TERM view; SEND answers); `/Q` ends it |
| `I`, `V` | about this station (`INFO.TXT` in the BBS folder, up to 4 kB); the version |
| `B`, `H`, `HELP` | bye (73, then the BBS disconnects); help, short and long |

The mailbox holds the 24 newest messages in RAM, each also a file on the
card as before.

### The games

- **Zork I, II and III** (Infocom), released by Microsoft under the MIT
  licence in November 2025: `ZORK1.Z3`, `ZORK2.Z3`, `ZORK3.Z3` in the BBS
  folder, put there by setup. Any other version 3 story file (`*.Z3`) you
  have the right to use can be copied beside them; at most 12 files are
  listed. The player (`src/app/zmach.c`) is ours, written from the public
  Z-Machine Standards Document 1.1. It checks everything a file says: a
  damaged one stops with a message and nothing else happens.
- Each caller has their own game: `SAVE` and `RESTORE` in the game, and
  the game as it was left (`/Q`, `B` or a lost connection) goes on at the
  next `G`. They are files `CALL.Snn` and `CALL.Ann` in the BBS folder.
- **GUESS**, **HANGMAN**, **TICTAC**, **LANDER**: short ones, no files.
- On the air each answer takes at least one transmission, and tx_guard
  allows the BBS 120 an hour under AUTO. AUTO's own limits hold too (10
  minutes a connection, 2 without a line, 60 seconds keyed an hour); the
  game waits. A move takes about a second or two of air, so at the default
  the 60 seconds are used first: for long games raise `keyed` (to 300 at
  most) on the AUTO LIMITS view.

### LOCAL: on the radio itself

VIEW to TERM, then **LOCAL**: the BBS as a caller has it, on the radio's own
screen, for its mail, bulletins and games. Nothing is sent and Transmit may
be OFF. SEND types a line, the MAIN dial scrolls back, BYE ends it (so do 10
minutes without a line). While it is on, the BBS answers nobody.

Not there: connecting onward to another station from the BBS, NET/ROM
nodes, and passing mail to other BBSes.

## The operator's own connection (TERM)

TERM shows the link's last lines. CONN asks for a call (`W1AW-4`) and
connects (SABM from the BBS's call); the far station's text shows as it
comes; SEND types a line (up to 72 characters); BYE ends it.
Held by tx_guard only (Transmit ON, the band plan, TXG_SRC_BBS's rule with
30 key-ups an hour, what AUTO sent in that hour counted too, the watchdog), anywhere packet is allowed. AUTO's limits do not apply.

## On the web page

The radio's web page (`http://<radio>/`) links the BBS's own page, `/bbs`
(BBS in its top bar, in a new tab): the connect requests to the BBS's
call, what was heard and the mail list, a message opened by a click
(`/bbs.json`, `/bbs/msg`, behind the console password as the rest of the
web page; with no `CONSOLE_PASSWORD` the page is closed and both are
`403`). Read only: nothing on the web sends, deletes, writes or turns
AUTO on. Until the BBS page has been opened on the radio, `/bbs` says so.

## RAM

The link's state (`ax25_if::G`, 4424 bytes, with its 8 x 256-byte window
and 1 kB queues) was already in APP.BIN's .data with the APRS modem; it
costs nothing new. The firmware's own (pkt_link.c: the BBS's text queue
4 kB, the command state with one draft message, the terminal's lines,
AUTO's counts) is in .bss; see the commit for the numbers. A story takes
about 140 kB of the heap while it is played (the story, its changed part
twice, the player's stack); with less free the BBS says "No room for it
now".

## Bench check (Bruce, before `GEN_TX_BENCH_BBS 1`)

On the bench, never on an antenna:

1. Dummy load on the antenna jack, Max TX Power 1 %, Transmit ON, a
   second station: another radio with a TNC (or a PC sound-card TNC
   program) on 145.010 MHz FM (or another 2 m data frequency inside the
   segments), set to 1200 baud. The SDR or a service monitor on the
   frequency.
2. MENU > DIGITAL > BBS open.
3. **Deviation**: with the service monitor, the AFSK's peak deviation
   2.5-3.5 kHz (3 kHz set); the spectrum inside the FM channel.
4. **A connection by the second TNC**: AUTO ON; from the second TNC
   connect to N0CALL-1 (your call and the SSID shown). The welcome comes;
   `L`; `S <your call>`, a subject, two lines, `/EX`: "Message n saved";
   the file appears on the card (`\SHACKBOX\BBS\`); `R n` reads it back;
   `B`: 73 and the disconnect.
5. **Busy channel**: open the squelch (or key the second station) and
   connect again: the BBS does not key while the squelch is open; close
   it: it answers.
6. **AUTO resets OFF**: power off and on: AUTO OFF; a connect from the
   second TNC gets nothing (not even DM). Transmit OFF while connected:
   AUTO OFF at once, nothing more sent.
7. **Refused outside the segments**: AUTO ON at 144.390 (APRS), at
   145.900 (satellites), at 28.150 FM (below 6 m): the line says why;
   a connect gets nothing at all (the monitor still shows the requests).
8. **Transmit OFF stops everything**: during a connection, Transmit OFF:
   the transmitter does not key again; the link times out.
9. **The operator's connection**: TERM, CONN, the second TNC's call;
   SEND a line; it shows on the second TNC; BYE.
10. The log (`log get`, tag `pkt`) shows AUTO ON/OFF, each connection
    and its end, and any transmission tx_guard refused ("not sent: ...").

11. **No touch needed under AUTO**: SET > Function > Auto TX minutes 1; AUTO ON
    at 145.010; leave the panel alone 2 minutes; a connect from the
    second TNC is answered. The same at 144.390 (outside the segments):
    nothing. The timed APRS beacon (if unlocked) still stops after the
    minute. Auto TX minutes back to OFF (it is saved: it stays at 1 over
    a restart otherwise).
12. **The limits**: `bbs set conns 1` on the USB console; the second
    connect within the hour gets nothing; the page's AUTO LIMITS shows 1
    (amber). `bbs set conns 11`: refused, still 1. Power off and on: still
    1 (the card), AUTO OFF. `bbs set conns 4` back.

13. **A game**: from the second TNC `G 1`, a few moves, then pull the
    second TNC's cable: the link times out; connect again, `G 1`: "goes
    on where you left it".
