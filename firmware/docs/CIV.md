# CI-V over USB

A second serial port on the radio's USB cable that speaks Icom's CI-V, so
that PC programs can follow and tune the receiver: wfview, WSJT-X and
fldigi through hamlib's "Icom IC-705", logging programs. Turned on in
SET > Function > **CI-V USB** (OFF by default). The console the USB cable
has always carried (`tools/ic705_update.py`, a terminal) stays exactly as
it was, on its own port.

**Receive only, but for PC TX's PTT.** The PC can read the frequency,
mode, filter and S-meter and set the frequency, mode and filter, through
the same tuning the pages use, and read and set the AF/RF-SQL knob's three
levels (AF, RF gain, SQL). Nothing it sends changes the transmit
switch, the power cap or the band limits (or any other setting). The one
keying command is the PTT, 1C 00 01 / 00, and only for PC TX (Bruce,
2026-12-18; docs/USB_AUDIO.md "CAT PTT"): it keys only after the
operator turned CAT on on MENU > PACKET > PC TX, through the same
checks as PC TX's own TX key; or (Bruce, 2026-12-30) while SET > Function >
MOD Input is USB, as a second PTT button beside the hand microphone's, in
LSB, USB, AM and FM (drivers/mod_in.h). Otherwise it is answered NG, as every other
command that touches transmit always is.
`tools/test_tx_paths.py` checks the sources for it, `src/tests/test_civ.c`
the behaviour.

**PC-tested only.** The protocol and the USB descriptors are tested on the
PC; the second port on the real USB controller is not yet (see "What needs
the radio" at the end).

## How the USB device is built

The path (service manual p87): the USB socket, a MAX14656, a TUSB2046 hub
(USB 1.1), and on the hub's port 2 the RZ/A1H's USB0 in function mode,
full speed, 64-byte packets. `src/drivers/usb.c` drives USB0 by polling
(no interrupts, no DMA): `usb_poll()` every millisecond or so from the
remote task. The descriptors are in `src/drivers/usb_desc.c`.

The device is 1209:0001 (pid.codes' test ID), class EF/02/01: a composite
device whose functions are grouped by interface association descriptors
(IAD). It always was one: the console is a CDC-ACM function, interfaces 0
(communication) and 1 (data), behind one IAD. That is why a second
function fits without changing the console:

| | CI-V USB OFF (as always) | CI-V USB ON |
|---|---|---|
| bcdDevice | 1.00 | 1.01 |
| configuration | 75 bytes, 2 interfaces | 141 bytes, 4 interfaces |
| console: interfaces 0-1 | EP 83 (interrupt), 01 OUT, 82 IN | the same |
| CI-V: interfaces 2-3 | - | EP 86 (interrupt), 04 OUT, 85 IN |
| strings | 1 "IC-705 homebrew", 2 "IC-705 SD boot" | the same, and 3 "ShackBox console", 4 "ShackBox CI-V" (the IADs' and communication interfaces' names) |

With CI-V USB OFF the bytes are exactly the old ones
(`src/tests/test_usb_desc.c` compares them). The new release number makes
a PC that remembers a device by its release read the new layout afresh.

### The controller's pipes

USB0 has a control pipe (DCP) and pipes 1 to 9 (those usb.c addresses;
the RZ/A1H hardware manual's USB chapter is the reference for the rest):
1-2 isochronous or bulk, 3-5 bulk, 6-9 interrupt, each with its own buffer
in the controller's buffer memory (64-byte blocks; 0-3 are the DCP's, the
interrupt pipes have 4-7, the others are given numbers from 8 up). Each
CDC-ACM function needs two bulk pipes and one interrupt pipe, so two fit
easily.

| pipe | endpoint | use | buffer |
|---|---|---|---|
| 1 | 01 OUT bulk | console | 8 |
| 2 | 82 IN bulk | console | 9 |
| 6 | 83 IN interrupt | console's notifications (never sent) | 4 |
| 3 | 04 OUT bulk | CI-V | 10 |
| 4 | 85 IN bulk | CI-V | 11 |
| 7 | 86 IN interrupt | CI-V's notifications (never sent) | 5 |

That leaves pipes 5, 8 and 9 free. USB audio through USB0 (stock's
"USB Audio/MOD" goes through the hub's PCM2901 instead) needs an
isochronous pipe, and only 1 and 2 can be; the console has them. SET >
Function > USB Audio (docs/USB_AUDIO.md) takes pipe 1 for the receive
audio and moves the console's OUT endpoint (01, unchanged for the PC) to
pipe 5: one audio direction plus both serial ports fit (the four bulk
endpoints on pipes 2-5); audio both ways and both ports would not, and
the PC-to-radio direction is not offered anyway.

### How the console and the CI-V port share the cable

They do not share anything but the controller. Each port has its own
interfaces, endpoints, pipes and queues (`struct chan` in usb.c: the
console's 1 KB in / 4 KB out as before, CI-V's 256 B / 512 B), its own
line coding and DTR state. A class request (SET_LINE_CODING,
SET_CONTROL_LINE_STATE) goes to the port its wIndex names (interface 2:
CI-V; anything else: the console). `usb_poll()` moves the console's
packets first, then CI-V's.

- The console: `usb_read()` / `usb_write()`, as before; "port open" is
  still the console's DTR (`usb_state()`).
- CI-V: `usb_civ_read()` / `usb_civ_write()`. A reply goes in whole or not
  at all (never half a frame). CI-V answers whether DTR is up or not
  (programs differ in raising it); when a program opens or closes the port
  (a SET_CONTROL_LINE_STATE) whatever was queued for the last one is
  dropped. **DTR and RTS key nothing** (stock can be set to key on them;
  this firmware never does).
- The bytes are parsed in the remote task, between transfers
  (`civ_usb_poll()` in app/main.c `card_poll()`): while the console runs
  a transfer (`put`, `load`, `shot`) CI-V waits.

Turning CI-V USB on or off changes the layout the PC must see, so the
remote task detaches and attaches the cable again (`usb_stop()`,
`usb_civ_enable()`, `usb_init()`): the console's port goes away for a
moment and comes back (`ic705_hub.py` opens it again by itself). BOOT.BIN
never asks for the CI-V port: it always has the console alone.

`tools/ic705_update.py` (and `ic705_hub.py`) find the console by its USB
ID as before, and now skip the CI-V port: pyserial ends a port's location
with the interface (":x.2" on Windows, ":1.2" on Linux) and on Linux gives
its name ("ShackBox CI-V"). `tools/test_ic705_update.py` checks it.

## The protocol

From Icom's CI-V reference for the IC-705 (docs/PROVENANCE.md):

    FE FE <to> <from> <cmd> [sub] [data] FD

The radio is A4h by default (SET > Function > **CI-V Address** steps A4h,
94h, A2h, 98h, 88h, 70h; saved). A controller (the PC) is usually E0h; the
answer goes to whatever address asked. OK is `FE FE E0 A4 FB FD`, NG
`FE FE E0 A4 FA FD`.

The parser (`src/app/civ.c`) takes the bytes in any pieces: anything
before a preamble is skipped, more than two FE are taken, a preamble
inside a frame starts a new one (the old is dropped), FC (the jammer code
a station sends on a collision) drops the frame, and a frame of more than
32 bytes between the preamble and FD is dropped whole. Frames for another
address, for everyone (00), from 00 or from our own address (an echo) are
ignored. Over USB there is no bus and no echo; the rules are kept anyway.

| command | | answer |
|---|---|---|
| 03 | read the frequency | 03 + 5 BCD bytes, least significant first (14.074 MHz: 00 40 07 14 00) |
| 04 | read the mode and filter | 04 mode filter (filter 01..03; none, as WFM: 01) |
| 05 + 5 bytes | set the frequency | OK; NG outside what the receiver covers (`radio_can_tune`), where the mode cannot be (`radio_mode_ok`), not BCD, or not 5 bytes |
| 06 mode [filter] | set the mode (and FIL1..3) | OK; NG for a mode not here (RTTY-R 08, CW-R until its code is known), DV without the program, a filter not 01..03. In LSB/USB FIL1..3 are stock's three filters; the 5.0k and 4.0k (eSSB) are not reachable by CI-V and read back as FIL1 |
| 00, 01 | the same as 05, 06, sent as transceive frames | no answer |
| 07, 07 00 | VFO mode, VFO A | OK (B, A=B, exchange: NG; there is one VFO) |
| 14 01, 14 02, 14 03 | read the AF gain, the RF gain, SQL | 14 sub + 0000..0255, BCD (128: 01 28) |
| 14 01/02/03 + 2 bytes | set it | OK; NG over 0255, not BCD, or not 2 bytes |
| 15 01 | squelch open? | 15 01 00/01 (here with the tone squelch, as 15 05) |
| 15 05 | squelch open, the tone squelch counted? | 15 05 00/01 |
| 15 02 | S-meter | 15 02 + 0000 (S0) .. 0120 (S9) .. 0241 (S9+60 dB), BCD |
| 19 00 | transceiver ID | 19 00 + our address |
| 1C 00 | transmitting? | 1C 00 00/01 |
| 1C 00 01, 1C 00 00 | PTT on, off: PC TX, or MOD Input at USB | OK when PC TX's CAT is on (it keys PC TX, or ends it at once), or when MOD Input is USB in LSB, USB, AM or FM; NG otherwise |
| anything else | | NG |

Mode codes: 00 LSB, 01 USB, 02 AM, 03 CW, 04 RTTY, 05 FM, 06 WFM, 07 CW-R,
17 DV. DMR, YSF, P25, M17 and NXDN have no Icom code; they are received
through FM's front end and read as FM (05).

Setting goes through `radio_request_hz()` and `radio_request_mode()`, the
receive tuning the pages use (SCAN, ACARS, SAT): the radio task does it,
inside the band records the receiver has, the mode kept unless 06 says
otherwise. 06 then 05 before the radio task's turn: both; the filter goes
in one step with its mode.

A level set (`set_level()`) is the knob's own: the same variables
(`radio_sql()`, `radio_want_rf_gain`, `radio_want_volume`), saved as the
knob's are, shown in the knob's box the next time it opens, and on the
web page. AF is the headset's own level while the Bluetooth headset alone
has the audio, as the knob. A level set while transmitting is kept: SQL at
once, AF and RF gain when the radio receives again. A read answers the last
level asked.

**Of Icom's commands 14 and 15, not here yet (NG):** 14 06 NR level, 07 and
08 twin PBT, 09 CW pitch, 0C key speed, 0D notch, 12 NB level, 15 monitor
level, 19 backlight; 15 07 OVF, 11 to 16 the transmit meters. 14 0A RF
power, 0B mic gain, 0E COMP, 0F break-in delay, 16 and 17 VOX change what
transmit does and stay NG. 15 01 should leave the tone squelch out (Icom's
guide: the noise or S-meter squelch); it does not yet.

**Refused (NG), always:** PTT (1C 00 xx) unless PC TX's CAT is on or MOD Input is USB, any
other value of it, the tuner (1C 01),
CW (17), voice memories (28), VOX (16 46), RF POWER (14 0A), split and
duplex (0F), settings (1A 05), TX band edges (1E), TX power settings (24),
DV data (22), power on/off (18), memories (08, 09, 0B) and every command
not in the table above. `src/tests/test_civ.c` sends each of those, every
command x every sub-command x a few data, and 2 million random bytes, and
checks that nothing is tuned outside the radio's range, nothing but 00,
01, 05 and 06 tunes the radio, nothing but 14 01..03 changes a level, the
transmit state is never touched and every reply is whole.

## Pointing a program at it

Turn on SET > Function > CI-V USB. On Windows, Device Manager > Ports now
shows two "USB Serial Device (COMx)". The CI-V port is the one whose
Hardware Ids (Properties > Details) end in `MI_02`; or
`python -m serial.tools.list_ports -v` shows its location ending `x.2`.
The other one (`x.0`) answers with the `ic705>` prompt: that is the
console.

- **wfview**: radio "IC-705", the CI-V COM port, CI-V address A4h, any
  baud rate (USB does not use it). Its transmit controls do nothing (NG);
  its scope, the levels but AF, RF gain and SQL, and the other VFO are not
  here yet.
- **hamlib** (WSJT-X, fldigi, loggers): rig "Icom IC-705", the CI-V COM
  port, baud 115200 (any works), data/stop bits as offered. **PTT
  method: CAT** keys PC TX with CAT ON on its page
  (docs/USB_AUDIO.md), or the PTT with MOD Input at USB; otherwise CAT PTT is refused and WSJT-X reports an
  error when it tries to transmit. VOX keys nothing. Split: none (or "fake
  it" off). `rigctl -m 3085 -r COM6 f` reads the frequency (3085 is
  hamlib's IC-705 number in the 4.x series; `rigctl -l` lists it).

Some programs poll commands answered NG here (data mode 1A 06, split 0F,
levels 14 xx but 01 to 03, other meters); what each one makes of NG is to be seen with
the program (below).

## What needs the radio

None of this has run on the radio. To check, with CI-V USB ON:

1. **Enumeration**: Windows shows two COM ports (MI_00 and MI_02);
   `usb` in the console's `info` is still "port open" on the console's;
   `tools/ic705_update.py` still finds the console. Then turn CI-V USB
   OFF: one port again. The new parts: the 141-byte configuration in three
   packets, pipes 3, 4 and 7 with buffers 10, 11 and 5 (the buffer numbers
   for pipe 7 are as the interrupt pipes' are laid out: to confirm), the
   string descriptors 3 and 4.
2. **The port**: open the CI-V port in a terminal that sends hex, send
   `FE FE A4 E0 03 FD`: the frequency comes back. `FE FE A4 E0 05 00 40 07
   14 00 FD` tunes 14.074 MHz on the screen and answers FB.
3. **Both at once**: a `put` on the console while a program polls CI-V:
   the put is unharmed, CI-V answers again after it.
4. **wfview** (and `rigctl -m 3085`): frequency and mode follow the dial;
   tuning from the PC moves the radio; PTT in wfview does nothing (NG)
   unless PC TX's CAT is on (then docs/TX_STATUS.md's PC TX checks).
5. **The levels**: `FE FE A4 E0 14 03 01 28 FD` answers FB; the knob's box
   then shows SQL 50 % and an empty FM channel is quiet; `FE FE A4 E0 14 03
   FD` reads 01 28 back; the level is there after a power-off. The same
   with 14 01 (AF) and 14 02 (RF gain).
6. **Turning it on and off** from the menu: the console comes back by
   itself (`ic705_hub.py`), the radio stays up.

## Files

- `src/app/civ.c`, `civ.h`: the frames and commands (host-tested).
- `src/app/civ_usb.c`, `civ_usb.h`: the setting, the port, the bytes
  between them (host-tested with the USB driver stood in for).
- `src/drivers/usb_desc.c`, `usb_desc.h`: the descriptors (host-tested).
- `src/drivers/usb.c`, `usb.h`: the second port (needs the radio).
- `src/rtos/settings.h`: `civ_usb` (byte 384, ON only for exactly 1) and
  `civ_addr` (byte 385; 0 or not 01..DF: A4h). Every older settings file
  is 384 bytes or shorter and reads OFF, A4h.
- Tests: `src/tests/test_civ.c`, `test_usb_desc.c`, `test_settings.c`;
  `tools/test_tx_paths.py` (CI-V names no transmit entry point and no
  setting, tunes by `radio_request_hz()` and `radio_request_mode()`
  alone; USB's DTR and RTS reach no radio code); `tools/test_ic705_update.py` (the console, not the CI-V
  port).
