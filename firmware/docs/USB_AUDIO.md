# USB audio (receive)

The radio's receive audio to the PC as a USB sound card's input, on the
same USB cable as the console (and the CI-V port, docs/CIV.md), for
WSJT-X, fldigi, a recorder. Turned on in SET > Function > **USB Audio**
(OFF by default).

**Receive only.** The radio's audio goes to the PC; nothing goes the
other way. The USB function has no OUT streaming endpoint at all, so the
PC cannot feed the modulator through it, and nothing in its code names
a transmit entry point (`tools/test_tx_paths.py`, `src/tests/test_usb_desc.c`).
Keying from the PC goes only to PC TX (below), and only once the
operator has turned its CAT on: CI-V's PTT is otherwise answered NG, as
every other transmit command always is (docs/CIV.md), and DTR and RTS key
nothing.

**PC-tested only.** The descriptors, the sample packer and its rate
matching, and the setting are tested on the PC; the isochronous pipe on
the real USB controller is not yet (see "What needs the radio").

**Not the radio's other sound card.** The IC-705 has a USB sound chip of
its own, a PCM2901 on the hub's port 4 ("USB Audio CODEC" on the PC, 48
kHz; stock's USB Audio/MOD path). It is hardware: whenever the cable is in
and the hub powered, the PC sees it, whatever this setting says, and
docs/ic705/DSP.md has recorded the receive audio through it. USB Audio
here is a second, separate device, the firmware's own ("ShackBox RX
audio"), fed by the DSP's 16 kHz audio feed. Pick one in the PC program;
which is better on the air is for the radio to show.

## Setting it up on the PC

1. On the radio: SET > Function > USB Audio: ON. The USB cable is detached
   and attached again (the console's port goes for a moment and comes
   back; `ic705_hub.py` opens it again by itself).
2. Windows: Settings > System > Sound > Input now lists a microphone named
   "ShackBox RX audio" (or "Microphone (ShackBox RX audio)"). Its format
   is fixed: 1 channel, 16 bit, 16000 Hz. No driver is needed (Windows'
   own USB Audio 1.0 driver). Linux: `arecord -l` shows it; macOS: Audio
   MIDI Setup.
3. **WSJT-X**: File > Settings > Audio > Soundcard > Input: the "ShackBox
   RX audio" device, Mono. The rate needs nothing: Windows converts the
   device's 16 kHz to what WSJT-X asks for. Output: whatever you like (nothing reaches the radio's
   transmitter through it). Rig: the CI-V port (docs/CIV.md), PTT method
   none or VOX; WSJT-X then decodes only.
4. **fldigi**: Configure > Sound Card > Devices > PortAudio > Capture: the
   "ShackBox RX audio" device; Settings > Sample rate: Capture 16000 (or
   Native).
5. The level: the feed is the receive audio as the speaker gets it
   *before* the AF gain (src/dsp/armlink.h, the 7F word), so the AF knob
   does not change it; it is squelched as the speaker is (open the
   squelch for FM digital work). Set the level with the PC's input
   volume (Windows: the device's Properties > Levels) for WSJT-X's meter
   at about 30 dB on a quiet band.

## How it is built

### The USB device

The device stays one composite device (class EF/02/01) with interface
associations (docs/CIV.md). With USB Audio ON a USB Audio Class 1.0
function follows the serial ports:

| | USB Audio OFF | USB Audio ON |
|---|---|---|
| CI-V USB OFF | as always: 75 bytes, bcdDevice 1.00 | 174 bytes, 4 interfaces, bcdDevice 1.02 |
| CI-V USB ON | as with CI-V: 141 bytes, bcdDevice 1.01 | 240 bytes, 6 interfaces, bcdDevice 1.03 |

With USB Audio OFF the bytes are exactly the ones before
(`test_usb_desc.c` compares both). With it ON: interfaces 0-1 the
console (as with CI-V: named "ShackBox console"), 2-3 the CI-V port if ON,
then the audio function on the next two (2-3 or 4-5):

- an interface association, class 01 (audio), named "ShackBox RX audio";
- audio control (subclass 01), no endpoint: a header (ADC 1.00), an
  input terminal (type 0201 "microphone": the receiver, one channel), and
  an output terminal (type 0101, USB streaming) fed by it. Nothing else:
  no feature unit (no volume control on the radio's side), no speaker;
- audio streaming (subclass 02): alternate setting 0, no endpoint (idle);
  alternate setting 1, PCM, Type I, 1 channel, 2-byte subframes, 16 bits,
  one rate, 16000 Hz, and one isochronous IN endpoint, 87,
  asynchronous, 34 bytes, every frame. No sampling-frequency control is
  declared; a host that sets it anyway (SET_CUR) is answered and the
  value let go, GET_CUR answers 16000.

### Why 16 kHz

That is what reaches the ARM: the DSP sends the receive audio at 16 kHz
(the 7F word, `SCOPE_TAG_AUDIO` in scope_rx.h, `radio_want_audio`), the
feed the web page, FT8, the recorder and the others share
(`radio_audio_use`, main.c `audio_sample`). USB Audio is one more user of
it (`RADIO_AUDIO_USB`), asked for only while the PC has the stream open.
16 samples a millisecond: one USB frame's packet. 48 kHz would mean
inventing two of every three samples; the PC programs resample anyway.

### The pipes

USB0's isochronous-capable pipes are 1 and 2 only (docs/CIV.md, "The
controller's pipes"), and the console had both. With USB Audio ON:

| pipe | endpoint | use | buffer |
|---|---|---|---|
| 1 | 87 IN isochronous, double-buffered | the receive audio | 12-13 |
| 5 | 01 OUT bulk | console (was pipe 1) | 8 |
| 2 | 82 IN bulk | console | 9 |
| 6 | 83 IN interrupt | console's notifications | 4 |
| 3, 4, 7 | 04, 85, 86 | CI-V, when ON | 10, 11, 5 |

The PC sees the console's endpoints exactly as before; only the pipe
inside the controller changes. Pipes 8 and 9 stay free. Audio both ways
would need pipe 2 as well, which the console's IN has: the PC-to-radio
direction does not fit with both serial ports, and is not offered
anyway.

### Rate matching (src/app/uac_rate.c)

The DSP's 16 kHz and the PC's millisecond frames come from different
crystals, and the samples come in bursts (the radio task every 10 ms or
so, about 160 at a time). The endpoint is asynchronous (USB Audio 1.0,
3.7.2.2): the device sends at its own rate, the PC takes what each packet
holds. So the packer keeps a ring of 2048 samples (4 KB, from the heap,
only while ON) about 320 samples full (20 ms) and sizes each packet from
the ring's fill, averaged over about 128 frames: 16 samples, 17 when it
runs full, 15 when it runs low, through a phase accumulator, so the sizes
stay 15..17 and the long-run count equals the feed's exactly.

Nothing waits for anything:

- the PC not taking (ring full): the new samples are dropped;
- a long stall (more than 1536 waiting, 96 ms): the oldest go at once,
  down to the target;
- the feed stopping (ring empty): the last packet holds what there is,
  then the packets are empty until the ring has the target again;
- `usb_poll()` (the remote task, every millisecond) late: the PC gets an
  empty packet that frame; the double buffer covers 2 ms; the ring fills
  and the next packets are 17 until it is back at the target.

`src/tests/test_uac_rate.c`: exactly 16 a frame at exactly 16 kHz; with
the clocks 100 ppm, 0.1 % and 1 % apart, 10 ms bursts with jitter and the
PC missing one frame in 20 or 50, only 15..17, every sample in order,
none dropped; the underrun, the overrun and the stall cut. The console
`info` shows the counts ("USB Audio: ON, streaming; packets, samples,
stream starts, dropped, underruns").

### In the firmware

- `src/drivers/usb_desc.c`: the descriptors (host-tested).
- `src/drivers/usb.c`: the isochronous pipe, SET_INTERFACE (the PC opens
  the stream with alternate setting 1 and closes it with 0), the console's
  OUT on pipe 5 (needs the radio).
- `src/app/uac_rate.c`: the ring and rate matching (host-tested).
- `src/app/usb_audio.c`: the setting, the ring from the heap, the feed
  while the PC streams (host-tested with the driver stood in for).
- `src/rtos/settings.h`: `usb_audio`, byte 386, ON only for exactly 1.
  Every older settings file is 386 bytes or shorter and reads OFF.
- SET > Connectors' "USB Audio/MOD" row shows it: OFF, ON (16 kHz), or
  OFF for want of memory.
- BOOT.BIN never asks for it: it always has the console alone.

## What needs the radio

None of this has run on the radio. To check, with USB Audio ON:

1. **Enumeration**: Windows shows the "ShackBox RX audio" microphone and
   the console's COM port (and the CI-V port's, if ON);
   `tools/ic705_update.py` still finds the console. Then turn USB Audio
   OFF: the device goes. The new parts: the 174/240-byte configuration in
   three or four packets, pipe 1 as isochronous with DBLB and buffers 12-13,
   the console's OUT on pipe 5 (a `put` through the console proves it).
2. **The stream**: record from the device (Windows' Voice Recorder,
   Audacity at 16000 Hz mono) while receiving a broadcast station: the
   station is heard, without clicks. The console's `info` shows the
   packets going up by about 1000 a second, the drop and underrun counts
   staying put. If there are clicks: the underruns or drops tell which way.
3. **WSJT-X**: input "ShackBox RX audio", on 14.074 USB: the waterfall
   shows the FT8 signals, decodes come, and the time offsets (DT) stay
   near 0 (the 20 ms the ring holds is well inside WSJT-X's tolerance).
4. **The sample rate**: a carrier recorded in Audacity (16000 Hz) shows
   at its right audio frequency, and a long recording keeps its length
   against the PC's clock (the 15/17 packets doing their work).
5. **Both at once**: a `put` on the console while the PC streams: the
   put is unharmed, and the audio, too, but for gaps while the remote
   task is busy (the remote task polls USB between its card work; a long
   card write is a gap in the audio: to be seen).
6. **Turning it on and off** from the menu: the console comes back by
   itself, the radio stays up; with the PC streaming, too.

## Transmitting the PC's sound (MENU > DIGITAL > PC TX)

The other way, the PC's sound on the air, goes through the radio's own
USB sound card (the PCM2901 codec, the SHARC's transmit source 3), not
through this receive-only function: app/usb_tx.c puts it on the shared
transmit path's PC carrier. One touch of TX on the PC TX page (Transmit
ON, USB or LSB) is one transmission; it ends when the PC goes quiet, when
the PC's sound is at full scale (turn it down), with no level to watch,
on STOP, or at 30 s. NOT BENCH-TESTED; locked by `GEN_TX_BENCH_USBAUDIO`
0 and off at compile time with the ARM's transmit audio
(`TX_AUDIO_ARM_ENABLED` 0). docs/TX_STATUS.md has the bench checks.

### CAT PTT (the PC's own PTT, for PC TX only)

Bruce, 2026-12-18: the PC may key the radio through CAT PTT for PC TX
only (VARA keys a frame at a time). On the PC TX page, **CAT ON** (a
touch: Transmit ON, the bench lock open, as TX) arms PC TX for the PC's
PTT: CI-V's 1C 00 01 (hamlib's "CAT" PTT, VARA's CAT) then starts a PC TX
transmission exactly as TX would (gen_tx and tx_guard: Transmit ON, Max
TX Power, the band plan, the SWR trip, the watchdog, TXG_SRC_USBAUDIO's
limits), and 1C 00 00 ends it at once. It also ends at once when the USB
link goes (the CI-V port no longer set up: cable out, the program gone),
when the PC goes quiet, at full scale, and at 30 s. Refused (NG, nothing
asked) whenever CAT is off: the page not open, CAT OFF, STOP, another
mode armed since, Transmit OFF, something else on the air, a mode other
than USB or LSB, out of band; and while `GEN_TX_BENCH_USBAUDIO` or
`TX_AUDIO_ARM_ENABLED` is 0 (both are, in this build). A PTT off never
ends a transmission TX started.

**The CAT session's limits** (Bruce, 2026-12-18; docs/TX_WATCHDOG.md, the
second exception). CAT ON also starts tx_guard's PC TX session: up to 240
key-ups an hour, each 31 s at most, with no touch a frame. CAT OFF, STOP,
closing the page, Transmit OFF and the USB link going end it (CAT ON
needs the PC on the CI-V port). Outside it PC TX keeps its own limits (5
key-ups with no touch, 60 an hour), and with CAT OFF the PC's PTT keys
nothing at all. The operator-idle stop still holds: with nobody touching
the radio for 10 minutes (SET's limit) every automatic transmission
stops, a VARA session included; a touch on the radio carries on.
`src/tests/test_usb_tx.c` runs a VARA-paced session (a 3 s frame every
4.5 s): 240 frames keyed (18 minutes, a touch every 7.5 minutes), the
241st refused; with no touch at all, the idle stop at 10 minutes.

## Not done

- The PC-to-radio direction through this function (transmit audio,
  stock's "USB MOD"): deliberately not offered. There is no OUT streaming
  endpoint; the PC's sound goes on the air only by PC TX, through the
  radio's own codec (above), and CAT PTT keys only PC TX.
- 48 kHz, stereo, a volume control on the radio's side.
- A level setting on the radio: the PC's input volume is the level.
