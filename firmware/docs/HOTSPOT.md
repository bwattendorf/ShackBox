# The built-in hotspot (MENU > DV > DV GW)

A simplex digital voice hotspot inside ShackBox, in place of a Raspberry Pi
and an MMDVM board: a handheld (an AnyTone, a GD-77, a Yaesu, an M17 radio)
talks to the IC-705 on one simplex frequency, and the IC-705 talks to the
network over Wi-Fi. It is part of ShackBox, not a separate app.

NOT TRIED ON A RADIO. Everything here is tested on the PC against packets
built from the published documents (docs/PROVENANCE.md) and against
simulated servers; nothing has linked to a real network from ShackBox.

## What was there before (survey, 2026-12-18, branch ram-boot-heap 9e8cee8)

- `app/hotspot.c` (MENU > DV > DV GW, the console's `hotspot`): one task,
  started the first time the page opens, that links to one D-STAR DExtra
  reflector module over Wi-Fi (`app/dextra.c`: link, unlink, keep-alive;
  `wifi/udp_peer.c`: the socket) and plays what the reflector sends
  through the radio's own D-STAR receive path (`app/dvstream.c` puts the
  DSVT frames back in order at 20 ms; `call_rx_frame(2, ...)` to the
  AMBE vocoder; `call_rx_post` for the call display and RX HISTORY).
- Receive only: it never sent a voice header or a voice frame; the
  transmitter was never keyed. No other network, no RF side at all (a
  handheld's call was only heard on the radio's speaker, never passed on).
- `app/hotspot_ui.c`: LINK, the reflector (XRF and three digits), its
  module, an optional host; the call now and the last three.
  `app/hotspot_json.c` and `wifi/hotspot_page.html`: the same on the web
  page `/hotspot` (behind the console password; with no `CONSOLE_PASSWORD`
  the page is closed and `/hotspot.json` is `403`). The CLOCK page's panel
  shows the link and the last call.
- Settings: `hs_ref`, `hs_mod`, `hs_host` (bytes 220..267); the call sign
  is SET > My Station's.
- One receiver: LINK is refused while Scout runs, and Scout does not start
  while LINK is on.

## The general hotspot (this branch)

Three parts:

1. **The RF side**: the radio's own mode receivers and transmitters
   (`src/modes`). Every mode already hands each received voice frame to
   the vocoder (`modes.h dv_voice`) and its call to the call display
   (`drivers/call_rx.h`); the hotspot takes the same frames. The AMBE+2
   modes (DMR, YSF V/D, NXDN) all give their frames in DMR's 72-bit form
   (codec 1), so a frame heard in one is a frame for any other.
2. **The network side**: one protocol at a time (`hs_core.h` HSN_*):
   DMR Homebrew (`app/hbp.c`), YSF reflector (`app/ysfnet.c`), M17
   reflector (`app/m17net.c`), D-STAR DExtra (`app/dextra.c`).
3. **The router** (`app/hs_core.c`, pure, host-tested): where a call goes
   (`hs_route_rf`, `hs_route_net`), who has the one channel
   (`hs_floor`: half duplex, one call at a time, a hang time for the side
   that last spoke), and the calls heard (`hs_heard`).

What is allowed, in order:

| Direction | Needs |
| --- | --- |
| network -> speaker and screen | the hotspot on and linked |
| RF (handheld) -> network | the hotspot on, that RF mode on, RELAY on, the radio on FREQ (if one is set), the same codec as the network |
| network -> RF (to the handheld) | all of the above, RF TX on, the bench lock open (`GEN_TX_BENCH_HOTSPOT`), and tx_guard at key-up (Transmit ON, power cap, band plan, time-out, SWR trip) |

Sending a handheld's call to the network is not a transmission on the air
(nothing keys), so it is not behind the transmit switch; it needs the
operator to have turned the hotspot and RELAY on.

## Cross-mode

With SETUP > RF > XCODE OFF (the default):

| RF mode | DMR net | YSF net | M17 net | DExtra net |
| --- | --- | --- | --- | --- |
| DMR | same | reframed | no (codec) | no (codec) |
| YSF (V/D) | reframed | same | no | no |
| NXDN | reframed | reframed | no | no |
| D-STAR | no | no | no | same |
| M17 | no | no | same | no |
| P25 | no | no | no | no (no P25 network) |

With XCODE ON every "no" above becomes "transcoded" (P25 included, both
ways: P25 handhelds reach every network, and network calls go on the air
in P25 when TX MODE is P25). Same-codec pairs stay as they were.

"Reframed": the AMBE+2 voice frames go across untouched; the framing
around them (DMR bursts with their LC, YSF V/D mode 2 frames with their
FICH and callsigns, NXDN frames with their SACCH) is built new.

"Transcoded": each 20 ms voice frame is decoded to 8 kHz audio by the
radio's own decoder for its codec and encoded again by the other codec's
encoder (`app/hs_xcode.c`). The codecs on the ARM (src/vocoder, modes/):

| Codec | Modes | Frame | Decoder | Encoder |
| --- | --- | --- | --- | --- |
| AMBE+2 3600x2450 | DMR, YSF V/D, NXDN | 9 bytes | yes | yes |
| D-STAR AMBE 3600x2400 | D-STAR | 9 bytes | yes | yes (`ambe_enc_init_dstar`) |
| IMBE 4400 (P25 phase 1) | P25 | 18 bytes | yes | yes |
| Codec 2 3200 | M17 | 8 bytes | yes (`c2dec.c`) | yes (`modes/c2enc.c`, ShackBox's own) |

(The earlier text here said there was no D-STAR AMBE encoder and no
Codec 2 encoder; both are there and used by the radio's own D-STAR and
M17 transmitters.)

## Not done, and why

- **NXDN networks have no sound**, either way: no published description of
  where the voice is in the reflector's 43-byte packet was found
  (Vexillum's reference calls it opaque), and the GPL sources that define
  it may not be read. The parser, the player and the tests are there; one
  line is missing, `LAYOUT` in `crates/hsnet/src/nxdn.rs`, and
  `tools/dv_capture.py` finds it from a recording (docs/HS_NETWORKS.md).
  NXDN handhelds still work on the RF side and reach DMR and YSF networks
  by reframing.
- **Sending to a P25 network** is built but closed (`SEND_PROVEN` false in
  `crates/hsnet/src/p25.rs`; the screen says "not proven on this network
  yet"). The voice records are published (docs/PROVENANCE.md) and P25
  receives with sound, but nothing says what bytes 1 to 9 of records 62 and
  6B, the tails of 63 and 6C and the headers mean. For a test with an echo
  reflector of one's own, `hotspot p25send on` at the USB console opens it
  until power-off or `hotspot p25send off`. It sends network packets only
  and keys nothing.
- D-STAR DPlus (REF) and DCS: no published description found; DExtra
  stays the D-STAR network.
- YSF's FCS rooms: no published description found.
- P25's network takes no calls yet, so a P25 handheld reaches the others
  only through XCODE (below).

## Transcoding (XCODE, `app/hs_xcode.c`)

Every pair of the four codecs (12 pairs) goes the same way: decode one
frame of A to 160 samples, encode them in B. All codecs use 20 ms frames,
so one frame comes out for each frame in; the superframes (3 a DMR burst,
5 a YSF frame, 9 a P25 LDU, 2 an M17 packet, D-STAR's 21 with slow data)
are built afterwards by the same framing code the same-codec calls use.

Per call, per direction:

- RF -> network: in the tap the voc task already runs for each RF frame
  (`hotspot.c rf_tap`, `hs_xtap_event`). The transcoded frame goes into
  the relay's ring in the network's codec; the relay sends it as for a
  same-codec call. Call metadata: to DMR our DMR ID and SETUP's talk
  group (BrandMeister's cross-mode rule: a registered DMR ID as source);
  to YSF our call; to M17 and DExtra the handheld's call when its mode
  sent one (D-STAR MY, YSF, M17 source), else ours.
- network -> RF: in `hs_air_take`, where the mode's transmitter takes its
  next frame through `dv_feed` (also in the voc task). P25's transmitter
  now takes frames from `dv_feed` as the others do; its header gets the
  network call's source ID (24 bit) and talk group.
- The encoders of AMBE+2, D-STAR AMBE and IMBE look one frame ahead: the
  first frame comes out one frame late and the last is flushed at the
  call's end with a silent frame, so the frame count holds.
- Lost frame (a Codec 2 frame M17 marked not to play, a missing or short
  frame): the last frame's audio again at half level, at most twice, then
  silence; the count still holds.
- Same codec: never transcoded (no memory lent, frames untouched).
- XCODE turned OFF during a transcoded call stops that call at its next
  frame (RF -> network: the relay ends what it sent, "other voice codec:
  XCODE off"; network -> RF: the hotspot lets go, `HSA_STOPPED`).
- Encrypted calls are not transcoded (their voice decodes to noise): a
  call the receiver marks encrypted (P25's encryption sync; told with the
  next IDs) is refused, or ended if it already began, "encrypted: not
  transcoded" (`HSW_CRYPT`). An encrypted DMR call is passed on in no way at
  all, same codec or not: "Encrypted DMR calls", below.

Memory: the decoder and encoder states are lent from the heap only while
a transcoded call runs (6.4 to 22.9 KB a call, by pair; D-STAR AMBE ->
AMBE+2 the largest), and given back at the call's end, at a refusal, or
after the floor's lost-call time with no frame. `heap_room` keeps the
32 KB floor free as for every other lender: short of it, the call is
refused, never squeezed.

- Network -> RF: the hotspot task takes the memory in `hs_air_begin`
  BEFORE it asks tx_guard to key (`pvPortMalloc`, integer code); without
  it the call is refused and the radio is never asked, so a call that
  cannot be transcoded never keys the radio. The voc task sets the
  transcoder up in that memory at the call's first frame (`hs_xc_air`).
  The hotspot task gives it back once the call is over and the voc task
  is not inside its take; a call right after another gets the last one's
  block back first, so it is not refused for it.
- RF -> network: the voc task's tap takes it at the call's start, but
  not for a call the relay would refuse anyway: the hotspot's word to the
  tap (`hs_relay_xc_want`) carries no codec while the network has the
  floor (its call, the hotspot keying, its hang time) or there are no
  call or IDs of ours to send with. A call the relay refuses after all
  (it took the floor in between) has its transcoder stopped at the next
  frame (`hs_relay_tap_stop`, the tap's `stop_id`).

A network call that is not put on the air while RF TX is ON says why, until
the next one: on DV GW's page ("RF TX: No P25 ID: SET > DV My Station"), in
the console's `hotspot` ("last: ...") and on the web page (`rf` in
/hotspot.json). It is the hotspot's own reason, or the one radio.c and
tx_guard refused the key-up for. A mode whose call or ID is not set
(SET > DV My Station) is refused first of all: the receiver is not brought
to the mode, and neither the channel nor the transcoder is taken.

CPU guard: every frame is timed. One frame over 40 ms, or the last 8
averaging over 14 ms (70 % of a frame), stops the transcoding: RF ->
network the relay ends what it sent and refuses the rest ("transcoding
too slow"); network -> RF the hotspot lets go of the key the same way as
for a network loss (`HSA_XC_SLOW`). Never a stall. Short of memory:
"no memory to transcode" (`HSW_XC_MEM`, `HSA_XC_MEM`).

The voc task is the only task that runs vocoders; it declares
`portTASK_USES_FLOATING_POINT`. The hotspot task calls nothing in
hs_xcode.c, only the inline size checks in its header (`hs_xc_size`) and
integer code in hs_relay.c and hs_air.c. This is by design and review:
tools/test_task_fp.py checks only the tasks' calls into the Rust library
(`sbx_*`), not the C vocoders. tools/stack_depth.py shows the voc task's
deepest path through the transcoder and its 32 KB stack.

Quality and delay (host test `tests/test_hs_xcode.c`, our own made-up
voice: a pulse train through three formant filters, a vowel each 400 ms
at 100..175 Hz): every pair keeps the level within the test's bounds
(0.25..4; measured 1.5..1.8 against 1.2..1.3 for one codec alone), the
spectral envelope of each vowel (correlation 0.97..0.98 against
0.98..0.99 for one codec alone, and 0.10..0.13 against the next vowel),
the pitch (within 10 % on 8 of 8 vowels for 11 pairs, 6 of 8 for D-STAR
-> Codec 2), silence as silence. Delay through the pair: 62..95 ms
(Codec 2 alone 20, the others alone 42..45). Two vocoders in a row
always sound worse than one: expect a duller, more "robotic" voice than
a same-codec call. None of this was listened to; it is a measure on a
synthetic voice, not on speech.

Host time per frame (decode + encode; `voc xbench` on the radio measures
the same thing on the ARM, in firmware built with `make XBENCH=1` only;
its figures are below). The radio refuses `voc xbench` and
`voc bench` while it transmits or the hotspot has a call on the air, and
the hotspot keys nothing while one runs. Host PC,
x86-64, -O1, 250 frames, average (most):

| From \ To | AMBE+2 | D-STAR | IMBE | Codec 2 |
| --- | --- | --- | --- | --- |
| AMBE+2 | - | 421 (951) us | 165 (335) | 134 (236) |
| D-STAR | 392 (1096) | - | 240 (670) | 191 (457) |
| IMBE | 228 (435) | 224 (492) | - | 58 (143) |
| Codec 2 | 246 (451) | 238 (448) | 102 (217) | - |

On the radio (2026-12-26, receive only, 50 frames a pair, nothing else
running; the same bits and sound as on the PC). A frame is 20 ms:

| From \ To | AMBE+2 | D-STAR | IMBE | Codec 2 |
| --- | --- | --- | --- | --- |
| AMBE+2 | - | 5.5 (14.4) ms | 4.1 (13.3) | 3.1 (12.3) |
| D-STAR | 5.5 (15.5) | - | 4.1 (13.1) | 3.1 (11.7) |
| IMBE | 3.9 (12.9) | 4.1 (14.8) | - | 2.0 (10.7) |
| Codec 2 | 4.3 (13.0) | 4.7 (15.2) | 3.2 (12.4) | - |

Before the encoder was made faster AMBE+2 to D-STAR took 14.0 ms (most
35), just at the guard's limit. The guard still refuses a pair that does
not fit.

The setting: SETUP > RF > XCODE, OFF/ON, settings byte 870 (`hsx_xcode`,
ON only when exactly 0x5A, `HSX_XCODE_ON`; it was byte 864, ON as 1, on
this branch before its merge with libs-1222, and such a file reads OFF:
docs/SETTINGS_MAP.md). OFF by default (a new file, a reset, and every
older settings file, which is shorter and reads 0), because: a call lends up to 23 KB of heap; two vocoders
in a row lower the voice quality; and OFF keeps the hotspot exactly as it
was. Bruce decides whether the default changes after the radio checks.
With XCODE OFF, P25 is not offered as TX MODE (a saved P25 reads as DMR).

Transmit: network -> RF transcoded calls go on the air only through the
existing hotspot path (RF TX ON, the bench lock `GEN_TX_BENCH_HOTSPOT`,
tx_guard's TXG_SRC_HOTSPOT with Transmit ON, Max TX Power, SWR trip,
the unattended limits). Nothing new keys the radio.

Untested (all of it needs the radio or the air): the time per pair with
Wi-Fi and the screen busy, the heap on the radio during a call, a real
handheld of each mode through the hotspot to each network and back,
listening to the result, every network's acceptance of a transcoded
call (BrandMeister's cross-mode source rule above), P25 transmit through
the feed, and the bench check of RF transmit (still locked).

## FM IN (a plain FM handheld, `app/hs_fm.c`)

SETUP > LINKS > **FM IN**, OFF by default. An "analog bridge", its receive
half: a plain FM handheld's voice goes to the linked network as a digital
call. Nothing here transmits; the way back is FM OUT, below.

It is one more RF source for the relay, after the digital modes: `HSM_FM`
(numbered past `HSM_N`, so nothing that goes through the digital modes meets
it, and never a mode to send in), its "codec" `HSC_PCM`: 20 ms of 8 kHz
sound. The tap, the transcoder (its decoder left out), the ring, the floor,
the router and the network framers are those of any other call, with the
rules they have.

- **An FM call has no begin, end or name.** The tone squelch makes them: open
  for 60 ms (after the tone gate's own 150 ms) begins a call, with the 150 ms
  of sound before it; closed for 300 ms ends it. The network gets **the
  operator's own** call or DMR ID and SETUP's TG.
- **Heard only when all of it is so** (`hs_fm_why`, looked at every pass;
  SETUP > LINKS and the console's `hotspot` say which is missing): FM IN and
  LINK on, RF MODE FIXED, the radio in FM on SETUP's FREQ, simplex (no DUP,
  split or dTX), the tone squelch on **TSQL or DTCS**, AllStarLink and
  EchoLink off (those are never joined to another network), nothing
  transmitting. The moment one is not, the call ends. So a repeater, a weather
  station or whoever else opens the squelch does not go to the network; only
  a station on the hotspot's own frequency that sends its tone does.
- **RELAY and XCODE** must be ON, as for any converted call.
- A talk is 3 minutes at most; the next begins only after the squelch closed.
- The sound: the DSP's 16 kHz receive audio (as the web page hears it), a
  high-pass at 300 Hz (the CTCSS tone or DCS code goes no further), a low-pass
  at 3.4 kHz, every second sample. While the squelch is closed it is silence.
- Memory: 8.6 KB lent the first time it is ready, and the encoder's (as any
  transcoded call's) for a talk's time.

Tests: `test_hs_fm` (the conditions, begin and end, the filter, too long, no
sound, the task held up), `test_hs_xcode` (a voice with a 100 Hz tone under it
to DMR, YSF, M17 and D-STAR, read back from the packets and compared),
`test_hs_e2e`'s part `fm` (the whole hotspot task against the lab server; each
condition taken away in the middle of a talk). Radio check pending: the
encoder's time on the radio, the level, a handheld's tone.

## FM OUT (the network to a plain FM handheld, `app/hs_fm_out.c`)

TX MODE **FM** (SETUP; offered with XCODE ON): a network call's voice goes out
in plain FM. The analog bridge's other half.

- It goes through `hs_air.c` as any network call: RF TX ON, Transmit ON, SETUP's
  FREQ, half duplex, the floor, 2 minutes a call and 60 an hour, TX POWER.
  RF MODE FIXED, the radio in FM. On top: **simplex only** (a shift or split
  is refused), and **never with AllStarLink or EchoLink on**.
- **Never the microphone.** `radio.c` lets the hotspot key in FM only while the
  transmitter's sound line is the program's, and cuts it if that ends.
- 200 ms of silence first (a tone squelch opens), then the decoded voice: brought
  to an even level (up by 12 dB at most), low-passed at 3.65 kHz, to 48 kHz. The DSP
  adds the pre-emphasis, the deviation's limit and the radio's CTCSS or DCS.
- **Our call sign in Morse** (SET > My Station) after the first call, then with
  the first one that ends five minutes or more after the last. A talker who goes on is cut 12 s
  before the time is up, so that the call sign still fits. No call sign set: refused.
- Its own lock (`HS_FM_OUT_BENCHED`, 1 since the bench), `hotspot fmlock` on the
  console shuts it until the restart.

Bench, 2026-12-30 (446.000 MHz, 1 %, 50 dB attenuator, tinySA; a lab server on a
PC sending a made-up voice): locked, refused; then 402 of 402 frames sent, none
late, the call sign after them, 6 to 11 kHz wide 20 dB down, the carrier off by itself;
eleven short calls in a row, all but the first (with the call sign) 1.9 s. Two faults were found there and
fixed: the sound line not running yet just after the key-up, and #194. Not yet
heard on a handheld.

Tests: `test_hs_fm_out`, `test_hs_e2e`'s part `fm_out`, `test_play_ahead`.

## Encrypted DMR calls

An encrypted DMR call is never keyed on RF, never sent to a network and never
converted, and a network's is never played on the speaker. The radio's own
receiver is another matter, below. The call display and the call
list say ENC, as for P25; for the handheld's call the DV GW page says "not
sent: encrypted" (`HSW_PRIV`, "encrypted: not passed on" on the console).

**How it is known** (ETSI TS 102 361-1 V2.5.1 and 361-2 V2.4.1):

- the Privacy bit of the service options (0x40, 361-2 7.2.1) in the call's
  LC: its voice LC header, the embedded LC of each superframe (whole with
  burst E), its terminator;
- a PI header burst (data type 0). That it is there is enough, whatever bit
  errors left of what it holds; one whose type can not be read is known by
  its contents. (The exception is below: a burst that is really another.)

One of them is enough, and it holds to the call's end, whatever comes after.
"Clear" is only taken from a voice LC header or a whole embedded LC, never
from a terminator (its voice is over), a talker alias or a position.

**The hotspot holds a call until it says it is clear**, both ways:

| call | cost to a clear call |
|---|---|
| from its header | none: 0 frames, 0 ms. The network's call begins with its first voice burst and not with the header, since a PI header can still follow it; the jitter buffer waits longer than that anyway |
| network, joined late or its header lost | silent for 180 to 480 ms (3 to 8 bursts), then played from the last 360 ms held: 0 to 9 frames (180 ms) are lost, and the call runs up to 360 ms later than it would |
| handheld, joined late or its header lost | nothing goes out for 240 ms (4 bursts) from the first burst A; those 12 frames are kept and caught up, none is lost |
| handheld, on the radio's own speaker | none, ever |
| no usable LC | shown, no sound, holds up nobody (network: shown after 12 bursts, 720 ms, or at its end). It is heard as soon as an LC says it is clear |

Clear has to be said again when the voice may be another call's, whose start
or end was lost: another stream, caller or destination, or a header; for a
server that gives no stream number (0), 200 ms with no packet and a burst that
is not the next of its superframe; on RF, a burst A that is not where the
superframe goes on. In a numbered stream a lost packet costs that packet
alone, and after a stall what comes waits for at most three bursts (until
burst C), then all of it is played.

**A clear call is watched on.** Another call can follow on the very same
bursts, both the end of the one and the header of the other lost. So each
32-bit fragment of the embedded LC (bursts B to E) is compared with the known
clear LC as it comes (`dmr_emb_cmp_*`, `modes/dmr_l2.c`):

- on RF, 8 bits different after one fragment, 10 after two, 12 after three,
  14 after four, or an EMB that says it is another part of the superframe:
  another call. Both bits of burst C that the privacy bit sets: the same
  talker, encrypted;
- from a network only the privacy bit's own, since the packets carry the IDs,
  and servers put a talker alias or nothing of use there.

From that burst on the voice waits for the LC, up to 720 ms of it. If it is
clear, all of it goes out, late; the LC still counts as the known one with 20
of the 128 bits wrong and at most 1 of the 4 that the privacy bit changes in
row 1 (or 8 and 2), but not once the voice looked like the same talker's
encrypted. What an encrypted call can still get out this way: bursts A and B,
at worst 5 bursts on RF, 0.3 s; measured below.

**A talker alias on RF** makes a call wait the first time each of its blocks is
seen, and not after. If a handheld sends several of them in a row with no LC
between, the first time costs it what is over the 720 ms held. The same talker
encrypted, right after his clear call on the very next burst, and beginning
with those same blocks, sends the very same bits as the clear call would: until
his LC comes nothing on the air tells them apart. Then 24 frames (0.5 s) of it
get out instead of 6, with one block between two LCs. Only holding back every
alias superframe of every clear call, 360 ms each time, would prevent it. It
can not go on for longer than the clear call ever went without its LC: one
block more in a row than that, and it is held.

**Something in the LC's place that is no LC.** A clear call from a handheld
that sends the same thing there in every superframe is known by that: its voice
must follow its voice LC header burst for burst, and the second superframe must
repeat the first (at most 4 of the 128 bits different). Nothing is lost, but the
voice waits once, 540 ms. If it is something else each time, or a burst was not
read before the voice, the network gets 39 frames (0.8 s) of the call and then
nothing until an LC says clear. This is so on purpose: an encrypted call that
only its lost PI header marks looks the same. All of this is from made-up
bursts; it needs a check on the bench: **one clear call of more than 10 s from
the DMR handheld has to reach the network whole.**

Where this rule is wrong, all measured with made-up bursts:

- *A clear call that is cut.* What the handheld always sends in the LC's place
  is a readable LC of another kind (an unknown FLCO, e.g. 0x3A) that has the
  call's own IDs in it and a 1 where a voice LC has its Privacy bit. That looks
  like the same talker's encrypted LC: 12 of 288 frames reach the network. With
  a 0 there, or with other contents, all 288 do.
- *An encrypted call that looks clear.* Its voice LC header does not set the
  Privacy bit, its PI header comes before that one and is lost, and the same
  unusable thing is in the LC's place in every superframe: all of it reaches
  the network. If the lost PI header came after the voice LC header, at most 42
  frames do. (With a readable LC that does not set the bit either, a lost PI
  header lets all of it through in any order: "What cannot be known", below.)
- *An encrypted call straight after a clear one*, no burst between, when both
  send the very same thing that is no LC, and it has no header that was
  received: nothing tells them apart, all of it reaches the network.

**A PI header burst that is none.** With many bit errors a call's voice LC
header or terminator can read as a PI header (1 in 4300 at 6 %). If what it
holds passes as one of those two, the hotspot only waits until the call's LC
says what it is. Every other PI header burst means encrypted, to the call's
end; so 1 in 7000 headers of a clear call at 6 % bit errors (none in 400,000 at
2 %) mutes it. Calls marked by a PI header alone, 2000 at each error rate:

| wrong bits in the PI header burst | 0 to 3 % | 4 % | 5 % |
|---|---|---|---|
| calls that get out | 0 | 8 | 19 |

**The end of a call from the handheld.** What is still held then goes out one
frame every 10 ms, so converting it does not keep the receiver waiting. The call
ends when the last one is out, up to 360 ms later. If another call starts before
that, 12 of the frames left go out at once and the rest, 24 at most, is dropped.
That takes a call whose last LCs were not read, and the next one at once after it.

A call whose first clear frame comes late, or that stops being clear for a
while, is relayed and converted from its next clear frame on. After 1.5 s
without one the network gets the call's end, the transcoder's memory and the
channel are free, and what follows goes out as another call.

**The radio's own speaker** (just listening to DMR, or hearing the handheld's
call) plays every call as it did before, a weak one and one joined late too,
until the call is *known* to be encrypted; then it is muted at once, to the
call's end, and shown ENC. So a call whose header was received plays nothing,
and one joined late plays 12 frames (240 ms, from the first burst A to the LC
in burst E) and 18 more (360 ms) for each superframe whose LC cannot be read.
A weak one can so be heard, as noise, for seconds, or to its end. The
hotspot's side takes nothing from that decision: in `modes/dmr.c` the
speaker's frames are marked `dv_speaker_only`, and the hotspot gets its own
through `dv_call_relay`, only from a call that said it is clear, whatever page
is open and whether the speaker is on or not.

A weak handheld: an embedded LC with too many bit errors for its code still
counts as clear when it is plainly the LC that said so before (20 of 128 bits
wrong at most, 1 of the 16 that hold the privacy bit). Measured on the PC with
noise added, a 29 s call of 1458 frames (20 ms each). "Before" is without any
of this, the speaker's and the hotspot's then being the same; the second
figure in a cell is for the same call joined 250 ms late, without its header:

| signal | clear, before | clear, speaker | clear, to the hotspot | encrypted, speaker | encrypted, to the hotspot |
|---|---|---|---|---|---|
| no noise | 1458 / 1440 | 1458 / 1440 | 1458 / 1440 | 0 / 12 | 0 / 0 |
| bit error rate 3.4 % | 1458 / 1440 | 1458 / 1440 | 1458 / 1392 | 0 / 66 | 0 / 0 |
| 1 dB weaker | 1455 / 1437 | 1455 / 1437 | 1443 / 546 | 0 / 156 | 0 / 0 |
| 2 dB weaker | 1338 / 1320 | 1338 / 1320 | 1182 / 0 | 1278 / 1260 | 0 / 0 |
| 3 dB weaker | 1164 / 1164 | 1164 / 1164 | 0 / 0 | 1161 / 1161 | 0 / 0 |

An encrypted call received straight after a clear one, no frame between, the
header lost, 4000 pairs of callers and places: 1.6 frames of it on average to
the hotspot, 15 at most (8.8 and 24 without the watching). After two
unreadable frames or more: none.

A call so weak that its header was lost and no LC is read is heard in pieces
on the speaker and does not go to the network.

**Calls back to back from a network.** A call that was joined late plays up
to 360 ms behind. If another call begins at once after its end, the last of
its frames still in the jitter buffer are dropped (6 of 51 in the test, 120
ms). They stay lost on purpose: the buffer holds one call's frames, and the
next call's must not mix with them or go out under its name.

**Found out during a call**: what is in the jitter buffer and on its way to
RF is thrown away and the key-down is ended the way every hotspot call's is
(`hs_air_cut`, then `hs_air_poll` lets go); the handheld's call to a network
gets its terminator. Nothing new keys the radio.

An encrypted call on one timeslot does not keep the radio from playing a
clear one on the other. **DMR data** (CSBK, data headers, data blocks, idle)
is as before: it is no call, and is neither played nor passed on.

**What cannot be known.** The standard leaves privacy itself undefined, so
it is up to each maker how a radio marks it:

- A radio that sets no Privacy bit and sends no PI header, as the simple
  "basic privacy" of some makers may do, looks exactly like a clear call.
  It is **not** detected: it is passed on, and sounds like noise.
- A radio that says it only with a PI header is caught when that burst is
  received, damaged or not. Lost, or joined later, the call looks clear.
- The PI bit of the EMB is not looked at: the standard once called it
  Privacy Indicator and now gives it another meaning (361-1 9.3.2).
- A radio or network that sets the Privacy bit on clear calls is blocked;
  a server that sends voice with no LC at all is shown, not heard. Neither
  was tried: no real radio, repeater or network was at hand.

## Settings (MENU > DV > DV GW > SETUP; settings bytes 464..615, 412..563 on branch hotspot; docs/SETTINGS_MAP.md)

NET (DExtra, DMR, YSF, M17), SERVER, PORT, PASSWORD (stars; never shown,
never logged: log.h's LOG_SECRET_HOTSPOT), OPTIONS (DMR talk groups as
the network takes them, e.g. BrandMeister's `TS2=91;`), SLOT, CC, ESSID,
FREQ (told to the DMR network), MODULE (M17), POSITION (NONE, the
default, or GPS: the radio's GPS position, when it has a fix, in the DMR
login's RPTC at 0.0001 degree; never logged; byte 613, hsx_pos, on only
when exactly 1). My Call and the DMR ID are
SET > My Station's. A settings file from before these bytes loads with
them all 0: NET DExtra (DV GW as it was), RELAY off, RF transmit off.
SETUP's second page (RF, the key left of return) has the RF modes,
RELAY, RF TX, TX MODE, TOT, HANG and XCODE (above, "Transcoding"). RELAY ON sends the calls the radio
hears on FREQ to the network (`app/hs_relay.c`); RF TX ON puts network
calls on the air (`app/hs_air.c`, TXG_SRC_HOTSPOT through tx_guard), but
only with the bench lock open (below; `hotspot unlock` on the USB console
until restart). docs/HOTSPOT_FULL.md has the whole of it and the bench
check still to do.

Byte clash to settle at merge: branch tx-dv uses 412..451, the cloud
settings-voice pass 450..599, settings-digital 600 on.

## Reflector host list (REFLECT.CSV, `app/refl_list.c`)

The old `XRFnnn.xreflector.net` names no longer resolve (checked
2026-12-23), and no single domain covers the reflectors now, so the
hotspot can take each reflector's host from your own list on the card:
`\SHACKBOX\CONFIG\REFLECT.CSV` (8.3: the card code has no long names, so
a file saved as `REFLECTORS.CSV` is not found). One put in `\IC-705` is
moved to `CONFIG` at start, as SCANNER.CSV is. It is read once, the first
time MENU > DV > DV GW opens (at most 8 KB, into the heap); a changed list is
taken at the next start.

One reflector a line, `NAME,HOST[,PORT][,NETWORK]`:

- NAME: up to 16 letters, digits, `-` or `_`; matched in any case.
- HOST: a host name or IPv4 address (letters, digits, `.`, `-`; up to 39).
- PORT: 1..65535, or empty for the network's own (DExtra 30001, YSF
  42000, M17 17000, DMR 62031).
- NETWORK: `DEXTRA`, `DMR`, `YSF`, `M17`, `P25` or `NXDN` (any case), or
  empty for any.
  `NAME,HOST,NETWORK` (a network's word in the third place) works too.
- Lines starting with `#`, empty lines and a `NAME,...` header row are
  skipped. Any other line that does not read is skipped and counted. The
  first line that fits wins.

Example, the three entries linked on a radio on 2026-12-23:

```
# NAME,HOST,PORT,NETWORK
XRF757,xrf757.openquad.net,,DEXTRA
M17-M17,m17.openquad.net,17000,M17
REFLECTOR,ysf.openquad.net,,YSF
```

Which host is used:

- DExtra: a HOST with a dot (a name or IPv4) as typed always wins; a bare
  name typed in HOST (`XRF757`) is looked up in the list first (#93), kept
  as typed if not there. With HOST empty, REFL (`XRF757`) is
  looked up in the list; not there, the old `xrf757.xreflector.net` is
  tried as before (it will not be found).
- DMR, YSF, M17 have no reflector-name field: type the reflector's name as
  SERVER (`M17-M17`, `REFLECTOR`). A SERVER with no `.` is looked up in the
  list for that network; one with a `.` (a host) or an IPv4 address is used
  as typed. PORT, if set in SETUP, wins over the list's.
- No link is tried to a list name before the list has been read.

The log says where the host came from when the link opens (`host
xrf757.openquad.net port 30001: from the list (REFLECT.CSV 3 reflectors,
0 bad lines skipped)`); the console's `hotspot` has the same in its
`host:` line, and the list's read is logged once (`REFLECT.CSV: read, 3
reflectors, 0 bad lines skipped`).

Not done: fetching or updating the list over Wi-Fi (the directory,
SETUP > LIST below, is the browsable list made on a PC); a list edited on
the radio; showing the source on the screen
or the web page (console and log only). No host list from any other
project is shipped: the list is yours.

## The directory: SETUP > LIST (DVDIR.BIN, `app/dvdir_pick.c`, `app/dvdir_card.c`)

MENU > DV > DV GW > SETUP has a LIST key (on the NET page). It opens a list of
reflectors and masters for the NET SETUP shows, from the directory file
`\SHACKBOX\CONFIG\DVDIR.BIN` (8.3; format: docs/DVDIR_FORMAT.md in the
repository root), made on a PC:

```
# DVRef's lists (needs your callsign and a contact for DVRef's anonymous API;
# each list once every 6 hours, cached in ~/.shackbox/dvdir_cache)
python3 tools/dvdir_fetch.py --fetch --enable dvref-ysf --enable dvref-dmr \
    --enable dvref-m17 --callsign <YOUR CALL> --contact <email or https URL> \
    -o DVDIR.BIN
# or offline, from lists you saved (DVRef JSON, or host files)
python3 tools/dvdir_fetch.py --from dvref-ysf=ysf.json --from xrf=DExtra_Hosts.txt -o DVDIR.BIN
```

Copy DVDIR.BIN to the card's `\SHACKBOX\CONFIG`, or put it over USB
(`python3 tools/ic705_update.py DVDIR.BIN`): it lands in `\IC-705` and
the next start moves it to `CONFIG`. Your callsign and
contact go only to DVRef in the request headers; they are not stored.

- What is shown: DMR: DMR masters, and XLX greyed (the DMR link logs in to
  a Homebrew master only); YSF: YSF rooms (with their numbers); M17: M17
  reflectors; P25 and NXDN: theirs; DExtra: XRF reflectors. An entry ShackBox cannot link
  (supported 0, e.g. D-STAR REF/DCS) is greyed and not picked.
- Moving: the MAIN dial moves the highlighted entry; PG UP / PG DN by six;
  a touch on a row picks it; PICK picks the highlighted one.
- SEARCH opens the keyboard: part of a name (any case), or digits for part
  of a number (a YSF room's 5 digits). The library's filter keeps the
  first 256 matches; the title says when the list is cut there.
- A pick fills the settings exactly as typing them would: DMR, YSF, M17, P25, NXDN:
  SERVER (the host) and PORT (empty: the protocol's own); DExtra: REFL and
  HOST. Then the page goes back to SETUP. A host longer than SETUP's 39
  characters, or with other characters, is refused with the reason. Never
  a password: the directory has none, and the DMR password stays typed
  (SETUP's PASSWORD or HOTSPOT.TXT). M17's MODULE is set when the directory
  gives one, and NXDN's TG to the reflector's number.
- The main page's REFL key opens the same list on YSF, M17, P25 and NXDN
  (`app/hs_set.c` hs_key_does says what REFL, MOD and HOST do on each
  network; issue #105); EXIT goes back to where it was opened.
- The footer: "Directory: DVRef (CC BY 4.0), N entries, built 3 h ago"
  (the credit when the file's header says DVRef's data; "built <date>
  UTC" without GPS time), or why there is none: "no DVDIR.BIN: build it
  with tools/dvdir_fetch.py", too big, not enough memory, a card error,
  or "DVDIR.BIN refused: <why>" (not a DVDIR.BIN, a newer format, cut
  short, damaged: the CRC and each entry are checked by the library).
- Memory: the file is read by the remote task (the card's owner) into the
  heap when LIST opens and given back when it closes (at most 512 KB,
  about 3,900 entries; DVRef's five lists together were about 3,300
  entries, ~430 KB, on 2026-12-23: enable only the networks you use). The
  page itself holds 512 bytes of heap (the 256 matches) while open.
- Credit: DVRef's data is CC BY 4.0 (https://dvref.com/aup/); the credit
  is the footer line above, and docs/PROVENANCE.md.

Simulator: `sim/scripts/dvlist.txt` (a made-up DVDIR.BIN in
`sim/card/SHACKBOX/CONFIG`, read by the stand-in `src/sim/fake_dvdir.c`).
Not on a radio yet.

Next (not built): the radio fetching DVRef's lists itself over Wi-Fi
(needs the radio's TLS, being tried; then the same 6-hour cache rule on
the card, the callsign from SET > My Station and a contact setting), and
LIST for P25/NXDN once those networks are on the hotspot.

## LIVE (`app/hs_live.c`, `app/hs_live_ui.c`, #289)

DV GW > LIVE: the calls on a map, and one key RADIO / TERMINAL / HOTSPOT. The
key has no state of its own. It reads and sets the switches there were:

| | LINK | TERM | RELAY, RF TX |
| --- | --- | --- | --- |
| RADIO | off | off | off |
| TERMINAL | on | on | off, and read back, before TERM and LINK go on |
| HOTSPOT | on | off | on, by START alone, in RAM |

- START's RELAY and RF TX are a flag in RAM, a bit each (`hotspot_live_start()`
  in `app/hotspot.c`), which `configure()` adds to the saved ones while LINK is on.
  LINK off, RADIO, TERMINAL, TERM on and switching off clear it, so after a
  power-on a LINK turned on by another page (NET VOICE) only listens. LIVE writes
  the saved RELAY and RF TX as OFF only. While the flag is on, a room touched in
  NET VOICE goes on the air without a question; that page says so.
- SETUP shows a row ON when its bit or its saved byte (exactly 1) is, draws it
  again when a bit ends elsewhere, and a touch on a row shown ON clears both of
  that row alone.
- START is the one touch that confirms. `hsl_need()` looks at everything first
  (Scout, AllStarLink or EchoLink, the call, `hs_route_net()` with its lock,
  Transmit ON, FREQ, the band plan and licence class, our ID for TX MODE, and
  whether the radio can go there), when the question opens and again at the
  touch; a value shown that is not so any more (`hsl_asked()`) asks again. It decides nothing for the
  transmitter: `hs_air.c`, `radio.c` and `tx_guard.c` check each call as before.
- RF MODE FIXED never tuned the radio to FREQ. START does, as RPT DIR tunes to a
  repeater (`mem_extra_busy`, `cp_tune_leave`, `radio_request`,
  `mem_extra_apply`), simplex. What was there is kept in RAM and put back by
  RADIO or TERMINAL while the page is open, once nothing transmits, and only if
  the radio is still on the hotspot's frequency; what was changed by hand
  meanwhile is left (`mem_extra_vfo_keep()`). With RF MODE AUTO and the radio on
  FREQ already at START, no frequency is asked for, only the shift, tone and
  route come back: AUTO goes home by itself, and would take the request for the
  operator's own tuning.
- LINK and TERM are off at every start, so the page opens as RADIO.
- "gaps" is `hsj_gaps()`: the silences the jitter buffer filled between two
  frames it played. The reflector protocols carry no bit error rate that we
  read.
- The page's memory comes from the heap while it is open. The map's drawing is
  shared with CLOCK (`app/world_draw.c`).
- `tools/test_tx_paths.py` holds the page to this; `tests/test_hs_live.c` and
  `tools/test_sim_hotspot_live.py` check the rest.

Not done: a key for a simplex frequency, the caller's own local time, the same
page on the web, and the handheld's own calls in the list (only the network's
are kept today).

## Network Terminal (TERM)

MENU > DV > DV GW > TERM: talk to the linked network on the radio's own
microphone, never on the air (stock Icom's D-STAR Terminal Mode, for
DExtra, DMR, YSF and M17): docs/NET_TERMINAL.md. Its talk group is SETUP's
TG (byte 472, hsx_tg; "9990P" is a private call, `HSX_TG_PRIVATE`); the DMR password can come from the card's
`\SHACKBOX\CONFIG\HOTSPOT.TXT` (`DMR_PASSWORD=`, or `DMR_PASSWORD@host=` a server's own) in place of SETUP's;
each goes only to the server it is for (docs/HOTSPOT_AUTO.md).

## Automatic RF mode, several networks at once

SETUP's third page, LINKS: RF MODE (FIXED, or AUTO: the hotspot finds the
handheld's mode) and NETWORKS (1 to 3 at once; the second and third are
HOTSPOT.TXT's `NET2=` and `NET3=` lines). Off by default: docs/HOTSPOT_AUTO.md.
Its IDs key is the call signs by DMR ID on the card (`src/app/hs_ids_ui.c`): how
many, their date, and MAKE: docs/LOOKUPS.md, *IDS.BIN*.

## Transmit

**Power: its own, 1 % until you change it** (Bruce, 2026-12-26). A network call
is keyed at SETUP > LINKS > TX POWER (settings byte 903; 1, 2, 5, 10, 25, 50
or 100 %; 1 % is about 0.1 W), even with Max TX Power at 100 %, and never above
Max TX Power (tx_guard_ceiling_now). Your own PTT, once the hotspot has
unkeyed, has your own power.

`src/app/hotspot_tx.h`: `GEN_TX_BENCH_HOTSPOT 1`, the owner's decision of
2026-12-25: the hotspot's own lock is open at power-on. A network call
still goes on the air only with SET > Function > Transmit ON, RF TX ON, and the hotspot
started by hand since the power-on (LINK is never saved, and tx_guard
refuses it until a touch: docs/TX_WATCHDOG.md, 2b). The console's `hotspot lock` shuts the lock until
the next start (a call on the air ends, hs_route_net gives HSW_TX_LOCKED),
`hotspot unlock` (USB only) opens it. app/hs_air.c asks
`radio_tx_ask_at(s, TXG_SRC_HOTSPOT, hz, mode)` with the frequency and mode
it checked: radio.c drops the request if the radio is anywhere else at the
moment of keying (drivers/tx_ask.h). The hotspot never replaces another's
waiting request, asks its stop at every poll until the transmitter is off,
and never stops another's transmission. tx_guard decides at key-up: automatic, 2 min a call, 10 calls in a
row with nobody heard on RF, 60 an hour (docs/TX_WATCHDOG.md). Bruce
(2026-12-18): after the bench check it may key unattended with those
limits; with the lock open and RF TX on, tx_guard's operator-idle stop
does not hold the hotspot's source (`tx_guard_hotspot_unattended`).

## The map (CLOCK page) and where stations are

Each station the hotspot hears from the DMR, YSF or M17 network is put
on the CLOCK page's map (world_feed.c hs_poll, hs_pos.h), with its talk
group or room and RF or NET (world_st's note), fading with age as every
dot does. Its place, best first: what the station sent (DMR's GPS Info
LC, ETSI TS 102 361-2 7.2.16: decoder built and tested, not yet fed from
the network stream; D-STAR D-PRS as before), then the operator's own
`\SHACKBOX\CONFIG\STATIONS.CSV` (`CALL,GRID` or `CALL,LAT,LON`), then
`LOOKUP.CSV` (the online cache), then the call's prefix (approximate,
drawn so). The CLOCK page's hotspot panel shows who is on now.

Online lookups (hs_lookup.h: QRZ, HamQTH, RadioID.net, aprs.fi): requests
and answers built and tested against canned replies only. Every one
carries a password, session key or API key, so each needs HTTPS, and
this radio has no TLS: all are refused (`HSLG_NO_TLS`) and UNTESTED
against the real services. No credentials setting was added for them
(nothing could use it). Terms noted: aprs.fi (own key, HTTPS, a
User-Agent, on demand only, cache encouraged, credit aprs.fi); HamQTH
(own login, session an hour, HTTPS recommended); QRZ (own login, XML
subscription for lat/lon; its spec page refused automated reading);
RadioID.net (its API page refused automated reading: the request is as
widely used, to check).

## Each network's cross-mode rules (from their published pages, to check)

- BrandMeister: Homebrew and MMDVM connections are for repeaters and
  hotspots with an RF module of their own (its wiki, quoted by search
  results; the wiki itself refuses automated reading). The IC-705 is one.
  Cross-mode traffic must carry a registered DMR ID as its source: the
  hotspot sends the operator's own DMR ID (SET > My Station) for every RF
  call it passes on, whatever mode the handheld used.
- TGIF, FreeDMR: the same Homebrew login; their rules were not read
  (questions for Bruce).
- YSF reflectors and M17 reflectors: no authentication; each reflector's
  owner sets its rules.

## Bench checks Bruce must do (receive first)

Receive only; nothing here keys the radio.

1. Old settings: boot with the card's SETTINGS.BIN from before. MENU >
   DV GW: LINK off; SETUP shows NET DExtra, PASSWORD (none). DExtra
   linking to an XRF reflector works as before.
2. YSF: SETUP NET YSF, SERVER a YSF reflector's host, PORT empty (42000).
   LINK: "linked" within a few seconds; a call on the room plays from the
   speaker; HEARD shows the call and room, NET. (The YSFD layout past
   its tag is our reading: if no voice comes, say so.)
3. M17: NET M17, SERVER an M17 reflector, MODULE its module. LINK; a call
   plays (Codec 2); HEARD shows it.
4. DMR (BrandMeister or another Homebrew master): your DMR ID in SET > My
   Station; NET DMR, SERVER the master, PASSWORD your hotspot password,
   OPTIONS e.g. `TS2=91;` (BrandMeister's static talk group syntax: check
   it live), SLOT 2. LINK: "linked"; a call on the talk group plays; HEARD
   shows the ID's call from IDS.BIN and "TG 91 NET".
5. `log` on the console after a DMR login: the password must not appear
   (stars). `hotspot` shows the link.
6. CLOCK page: the hotspot panel shows who is talking; the station's dot
   appears on the map (approximate, by prefix, unless STATIONS.CSV has
   it). Put a made-up line in STATIONS.CSV for a call you hear and see
   the dot move there after a restart.
7. RF transmit stays off: no key-up at any time.
