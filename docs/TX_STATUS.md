# Transmit status: every mode and page, what can carry it

Status 2026-12-18 (branch `tx-all`, from `int16` 04823fd). Read from the
source; **nothing here has been on the air**. Every transmission, whatever
carries it, goes through the same stack (docs/TX_WATCHDOG.md):
SET > Function > Transmit (OFF by default), Max TX Power (1 % by
default), tx_guard's band plan and region hold, the SWR trip (task and
interrupt), the time-out timer, each source's key-down, try and hourly
limits, the operator-idle stop, and the heartbeat.

## The transmit paths int16 has

| Path | What it carries | How it is keyed | State |
|---|---|---|---|
| **MIC** | microphone (or BT headset) speech, SSB/AM/FM; SSB through the limiter, TBW, COMP and the ALC (docs/HF_TX_SSB.md) | PTT (PTT Lock on at every start) | upstream + ShackBox, PC-tested; bench list in HF_TX_SSB.md |
| **FREQ** (the digital modes' modulator) | the ARM's *frequency*, 24 kHz, Q15 of 4000 Hz: one constant-envelope tone that moves. In USB/LSB it lands at dial + f (what USB with that audio tone makes); in FM it is the deviation | `radio_tx_digital` + the SHARC's 74 word; the voc task runs a `struct dv_mode`'s tx side | used by RTTY (its own keying) and by gen_tx (FT8, WSPR); PC-tested only |
| **AUDIO** (source 4, the ARM's sound) | 48 kHz audio from the ARM in place of the microphone, any mode (SSB, AM, FM: the SHARC's 7B source) at a fixed data level, SSB through the limiter | 7B word = 4, sound on DCR_PLAY (`radio_tx_audio_source`, `radio_tx_audio_feed`) | **compiled off** (`TX_AUDIO_ARM_ENABLED` 0) until src/dsp/TX_AUDIO.md's B0-B11 pass |
| **CW** | keyed CW, per element | `cw_key_send` (KEYER memories) | PC-tested; HF_TX.md |
| **DV** | DMR, D-STAR, YSF, P25, NXDN, M17 voice frames | PTT, the voc task's DV modes | upstream's, bench-tested by upstream at low power |
| **gen_tx** (new, this branch) | the one shared path for program-made signals: a mode gives FREQ samples or 12 kHz AUDIO; gen_tx keys, times and ends it | `gen_tx_arm` (an operator's touch) then `gen_tx_start` | this branch; see "The shared path" below |

FREQ cannot carry anything whose amplitude moves (PSK, on-off keyed
Hell, multi-tone, two-tone DTMF, OFDM/QAM); those need AUDIO. Anything
that is one tone at a time (FSK, MFSK, GFSK, SSTV, FM fax, FM Hell,
AFSK on FM as deviation) fits FREQ, and FREQ is the better carrier for
them: constant envelope, no limiter or ALC in the way, no linearity to
check.

## Every mode and page whose transmit is missing or locked

Risk: **low** one tone at a time on an existing path, short; **med** a new
path or long key-down; **high** automatic or unattended operation, or a
path whose spectrum depends on unchecked linearity.

| Mode | Page | What exists | What's missing | Path | Risk |
|---|---|---|---|---|---|
| FT8 | DIGITAL > FT8 | sequencer (ft8q), modulator, slot timing (ft8_tx.c), TXG_SRC_FT8's limits | **moved onto gen_tx here** (keys only by `gen_tx_start`; CQ/answer arm it; new refusals: radio not ready, LSB/FM, anything else on the air). Bench check left. Lock: `GEN_TX_BENCH_FT8` 0; `ft8 unlock` (USB console) for the bench | FREQ (USB) via gen_tx | low |
| FT4 | FT8 page (FT4 cycles) | receive only (`sbx_ft4_*`) | **library**: an FT4 modulator (77-bit message, CRC-14, LDPC(174,91) as FT8; 4-GFSK, 20.833 Bd, 103 symbols with ramp, own Costas and scrambling, per the QEX 2020 paper) giving FREQ samples; then the same wiring as FT8 with 7.5 s cycles | FREQ (USB) via gen_tx | low |
| WSPR | DIGITAL > WSPR | receive; library transmitter `sbx_wspr_*` (FREQ); TXG_SRC_WSPR's rules (120 s, 5 tries, 6/h, 230 s gap) | **built here**: the page's TX key (one transmission at the next even minute per press; again: stop), call/grid from settings (GPS grid first), dBm from Max TX Power, UTC from the FT8 clock, 116 s key-down (radio.c's 30 s cap lifted for WSPR only, `tx_guard_ask_max`). Bench check left. Locked by `GEN_TX_BENCH_WSPR` 0 | FREQ (USB) via gen_tx | low |
| MarsChat | WSPR page, MARS | receive | library: MarsChat frames as WSPR symbols; then WSPR's path | FREQ | low |
| PSK31 / PSK63 | DIGITAL > PSK | receive; library transmitter `sbx_psk_tx_*` (audio, any rate) | **built here**: the page's TX key opens a line (48 at most); OK sends it in the page's mode at its carrier; TXG_SRC_PSK (31 s, 5, 30/h). On gen_tx's AUDIO carrier, so refused until `TX_AUDIO_ARM_ENABLED` is 1, then locked by `GEN_TX_BENCH_PSK` 0 | AUDIO (USB, LSB) via gen_tx | med (IMD: needs B6 two-tone) |
| RTTY | DIGITAL > RTTY | FSK on FREQ, TX line, TXG_SRC_RTTY | bench check only (docs/HF_TX_RTTY.md); not locked beyond Transmit | FREQ (own) | low |
| CW memories | DIGITAL > KEYER | keyed per element | bench check only (docs/HF_TX.md) | CW | low |
| Feld Hell | DIGITAL > HELL | receive; library `sbx_hell_tx_*` (audio, on-off keyed) | page key; AUDIO carrier | AUDIO | med |
| FM Hell (FSK Hell) | none | library `dv_fmhell` (FREQ) | page and wiring; FREQ, so no AUDIO gate | FREQ | low |
| SSTV (Martin, Scottie, Robot, PD) | DIGITAL > SSTV ("TX locked (bench first)") | receive; library encoder (`sbx_sstv_tx_*`, audio) | **library**: the encoder's frequency instead of audio (SSTV is one tone at a time) so it can ride FREQ; a picture picker; key-down 36 s to over 4 min, so a TXG_SRC_SSTV rule and radio.c's ask cap; duty cycle (B10) | FREQ (or AUDIO) | med |
| WEFAX transmit | none | library `sbx_wefax_tx_*` | page; FREQ fits (FM fax is frequency) once the library gives frequency; long key-down | FREQ | med |
| Olivia | none | library `sbx_olivia_tx_*` (audio) | page; MFSK is one tone at a time: library frequency output for FREQ, else AUDIO | FREQ/AUDIO | low |
| JT65 / JT9 | none | library encoders (`sbx_jt65_tx_*`, `sbx_jt9_tx_*`: symbols) | page, a symbol-to-frequency modulator (FREQ), slot timing; 47.7 s / 49 s key-down | FREQ | low |
| APRS beacon, SmartBeaconing | DIGITAL > APRS (receive only, checked receive-only by test_tx_paths) | library modem `dv_aprs` (AFSK as FM deviation), smartbeacon; TXG_SRC_BEACON rules | page and wiring; deviation check on the bench (3 kHz); the page's receive-only checks changed on purpose | FREQ (FM) | med |
| APRS digipeater | none | library `digi` (off, band-locked) | everything in the firmware; unattended (97.221) | FREQ (FM) | high |
| Packet terminal / BBS | DIGITAL > BBS ("TX locked (bench check first)") | receive, store, mail; `BBS_TX_LOCKED` 1 with an `#error` | RAM for the library's BBS/AX.25 link; AFSK on FREQ (FM); automatic control rules | FREQ (FM) | high |
| DTMF send | DIGITAL > DTMF ("SEND: TX locked") | detector | two tones at once: AUDIO in FM (a tone generator), or the SHARC's own | AUDIO (FM) | low-med |
| Voice memory SEND | DIGITAL > VMEM | record, play to the speaker | AUDIO carrier (speech, through COMP-free data level) | AUDIO | med |
| ARDOP | none | library modem and ARQ (`sbx_ardop_*`, audio) | page, PTT turn-around timing, AUDIO; 4/8PSK, 16QAM need linearity | AUDIO | high |
| VARA | none (receive-only monitor) | receive monitor only | not planned (closed protocol) | — | — |
| DV modes (DMR, P25, YSF, NXDN, M17, D-STAR) TX settings | SET > DV Modes ("TX locked (bench check first)") | upstream's DV transmit by PTT | ShackBox's own TX settings (talkgroup, contact, ID) unlocked after a bench check | DV | med |
| D-STAR DV picture | DIGITAL > PICTURE | receive only | slow-data picture transmit (format: picfile.h, partly unknown) | DV | med |
| D-STAR reply, DV set, DV memory | DV pages ("TX locked (bench check first)") | the choices are kept | automatic reply transmit (stock answers a call); DV memory sends | DV | med-high (automatic) |
| Hotspot | DIGITAL > HOTSPOT | reflector to the speaker, receive only | relaying reflector traffic on the air: unattended (97.201/97.205 rules) | DV | high |
| Satellite | DIGITAL > SAT | receive, Doppler-tuned downlink | uplink with Doppler; half duplex only on this radio | MIC/FREQ | med |
| Antenna sweep | SWR page ("locked: bench check first") | library `antenna` | a low-power carrier per point, ranges, scope plot | CW/carrier | med |
| AUTO TUNE, XFC, VOX | radio screen | always refused (`tx_guard_feature`) | not built | — | — |
| Emergency, HOME, FOX, POTA, Scout, Contest, AIS, POCSAG, ACARS, dPMR, NAVTEX | various | receive only by design | nothing planned here | — | — |

## The shared path (gen_tx, app/gen_tx.h)

One way for any program-made signal to reach the transmitter:

1. **The operator's touch** (`gen_tx_arm(kind)`, the gui task, from a key
   on the mode's page): refused unless Transmit is ON, the mode is
   unlocked (its bench switch, or `gen_tx unlock` from the USB console
   for the bench), and the panel itself was touched in the last
   `GEN_TX_PRESS_MS` (tx_guard's operator clock; console-injected input
   is not a touch). Arming is per mode and ends with the mode's session:
   one press = one WSPR transmission, or one FT8 contact (whose further
   slots tx_guard's FT8 watchdog holds).
2. **The start** (`gen_tx_start(m, hz, mode)`): refused, nothing asked,
   in this order: Transmit OFF; the mode locked; not armed; the radio not
   ready (booting, the DSP being loaded or held, stock's DSP program from
   flash); the radio mode not one the signal may use; outside the band
   plan (tx_guard_freq); anything else transmitting or asked; AUDIO with
   the ARM's sound compiled off (`radio_tx_audio_source` refuses). Then
   it asks `radio_tx_ask(m->ask_s, m->src)` once, so radio.c's checks
   (tx_guard_may_key: the switch, the region hold, latches, the band
   plan again, the source's limits and the watchdog) decide.
3. **On the air** (`gen_tx_poll`, every 10 ms in main.c's radio loop, the only place a transmission moves on or ends; `gen_tx_stop` and disarming from other tasks are requests it takes): FREQ: the voc task runs
   the mode's samples (`gen_tx_voc_mode`) and the transmitter is let go
   once they are out; AUDIO: 12 kHz audio is interpolated to 48 kHz
   (48-tap windowed sinc, flat to 0.2 dB to 3 kHz, images over 70 dB down) and fed about 40 ms ahead,
   `lead_ms` of silence first (TX delay: the relays and the SHARC's
   fade-in), `tail_ms` after, then the ring drained, then let go.
4. **The end**: the signal out; `ask_s + 1` s at the latest; Transmit
   turned OFF; the operator's stop; the mode disarmed; or the transmitter
   cut by radio.c (SWR, TOT, the source's key-down). A key-up that never
   comes on within 0.5 s is a refusal (tx_guard's note says why); the
   mode is told (`gen_tx_result`) and does not retry by itself.

Each mode's lock is one line in app/gen_tx.h:

```c
#define GEN_TX_BENCH_FT8  0   /* 1 once FT8's bench check passed */
#define GEN_TX_BENCH_WSPR 0
#define GEN_TX_BENCH_PSK  0
```

## Bench checks before any of these switches is set to 1

All with Bruce at the radio: 50-ohm dummy load rated for full power, an
inline wattmeter, an SDR on a sampler through about 50 dB of attenuation,
the USB console open (`log`), SET > Function > Transmit ON, **Max TX Power
1 %**. Never an antenna. Each line is one check; note what was read.

General, for the gen_tx path (once, before any mode):

- [ ] Transmit OFF: `gen_tx unlock wspr` then the WSPR TX key: refused
      "transmit is off"; nothing keys.
- [ ] Transmit ON, the mode still locked (no `unlock`): the key is
      refused "TX locked (bench check first)"; nothing keys.
- [ ] Unlocked, but pressed from the console (`ui touch X Y` on the key,
      no hand on the panel for 3 s): refused (no operator touch), nothing
      keys. The same press on the panel: accepted.
- [ ] Wrong mode (FM or CW) and outside a band (e.g. 14.400 MHz): refused
      with the reason, nothing keys.
- [ ] During a transmission: Transmit OFF ends it within 10 ms (log "TX
      off after ..."); pressing the mode's TX key again (WSPR) or closing
      the page ends it; `gen_tx` on the console shows each mode's lock,
      arming and state.
- [ ] While the radio starts (power on, the DSP program loading) the
      start is refused (WSPR: "WSPR TX: not now ..."; FT8: "transmit
      refused ..."); nothing keys.

WSPR (`GEN_TX_BENCH_WSPR`), 20 m (14.0956 MHz USB) and 2 m (144.489 USB):

- [ ] `gen_tx unlock wspr`, call and grid set (`ft8 call`, `ft8 grid`),
      the UTC known (GPS), the TX key: the status line "WSPR TX: call grid
      20 dBm in N s"; keyed about 1 s into the even minute (log "TX on:
      ..., 116 s"), off after about 111 s (log "TX off after ~111000 ms"),
      no "TX cut"; then "WSPR TX: sent" and nothing more by itself.
- [ ] The SDR: four tones 1.46 Hz apart at dial + offset (default
      1500 Hz), total about 6 Hz wide; no carrier at the dial, no other
      lines above the noise more than 60 dB down from the signal.
- [ ] Power at 1 %: steady over the 111 s (no droop); PA not warm.
- [ ] Decoded by a second receiver running a WSPR decoder (the SDR's
      audio into any WSPR decoder): call, grid and the dBm shown (20 at
      1 %).
- [ ] Pressed again within 230 s of the end: radio.c refuses (tx_guard's
      gap: the log says why), the page says "WSPR TX: refused"; nothing
      keys.
- [ ] Pressed again while waiting or sending: "WSPR TX: stopped", the
      transmitter off at once.

FT8 (`GEN_TX_BENCH_FT8`), 20 m (14.074 MHz USB): TX_WATCHDOG.md
step 7 and 8 (`ft8 unlock` is now gen_tx's unlock), plus:

- [ ] The SDR: 8 tones 6.25 Hz apart, 50 Hz wide, at dial + offset; no
      carrier at the dial; keyed about 0.4 s into the slot, off before
      13.5 s.
- [ ] Decoded by a second receiver running an FT8 decoder.
- [ ] In LSB, or with the DSP program loading: CQ is accepted but the
      key-up is refused ("transmit refused: ...") and the contact stops.

PSK31 (`GEN_TX_BENCH_PSK`): only after src/dsp/TX_AUDIO.md's B0-B11 have
passed and `TX_AUDIO_ARM_ENABLED` is 1:

- [ ] `gen_tx unlock psk`; the PSK page, PSK31, carrier 1000 Hz; TX, type
      TEST, OK, at 14.070 MHz USB: the SDR shows the PSK31 signal
      at dial + 1000 Hz, about 60 Hz wide at -26 dB; the idle (reversals)
      two lines 31.25 Hz apart; the third-order products of the idle at
      least 26 dB down (the usual figure for a clean PSK31 signal);
      a second receiver decodes "TEST".
- [ ] No key clicks at the start or end (100 ms of silence first, the
      library's fade-in and fade-out, 50 ms of silence after).
- [ ] LSB at 7.040 MHz: the signal below the dial by the carrier; decoded.
- [ ] The line takes under 30 s: 48 x `%` (the longest Varicode) at PSK31
      ends by itself in about 21 s, no "TX cut".

## What the library (shackbox-modes) needs

- **FT4**: a modulator (FREQ samples, as FT8's), then FT4 is FT8's wiring
  with 7.5 s cycles.
- **SSTV, WEFAX, Olivia**: frequency output (FREQ samples) beside the
  audio, so they ride the FREQ carrier without TX_AUDIO's checks.
- **MarsChat**: its frames as WSPR symbols for `sbx_wspr_*`.
- **JT65/JT9**: a symbol-to-frequency modulator (or done in the firmware).

## Later phases (separate tasks)

SSTV and WEFAX (library frequency output first), Feld Hell, FM Hell,
APRS beacon and packet AFSK (FM deviation on the bench), DTMF, voice
memory SEND, ARDOP, JT65/JT9, Olivia, the DV-mode items, the satellite
uplink, the antenna sweep. FT4 needs its library modulator first.

## Transmit phase 3 (branch tx3): Feld Hell, DTMF, voice memory SEND, ARDOP, satellite

This section supersedes the Feld Hell, DTMF send, Voice memory SEND,
ARDOP and Satellite rows of the table above (kept as they were so the
branches merge; fold this in when they do). Every one is locked
(`GEN_TX_BENCH_*` 0, a one-line unlock after its bench check) and none
has been on a radio.

| Mode | Page | Built (PC-tested only) | Path | Source and limits | Lock | Left |
|---|---|---|---|---|---|---|
| Feld Hell | DIGITAL > HELL, FELD mode: TX | `app/feld_tx.c`: a typed line (48) from the library's transmitter (`sbx_hell_tx_*`, 24 kHz averaged to 12 kHz), USB/LSB, the page's tone; tests/test_feld_tx.c | AUDIO via gen_tx | TXG_SRC_FELD: 31 s, 5, 30/h, 3 s; asks 30 s | `GEN_TX_BENCH_FELD` 0, and TX_AUDIO's B0-B11 | bench check |
| DTMF send | DIGITAL > DTMF: SEND | `app/dtmf_tx.c`: Q.23 tone pairs made as FM deviation (3 kHz peak, 2 dB twist, 5 ms edges, 300 ms lead), FM only, the page's speed; optional CTCSS (0.5 kHz) in the code, not yet on the page; tests/test_dtmf_tx.c | FREQ (FM) via gen_tx: no AUDIO gate | TXG_SRC_DTMF: 27 s, 5, 30/h, 3 s; asks 26 s | `GEN_TX_BENCH_DTMF` 0 | bench check; a CTCSS choice on the page |
| Voice memory SEND | DIGITAL > VOICE MEM: MIC records, SEND sends | `app/vmem_send.c` and vmem.c's VM_SEND: the clip read and checked, raised to a fixed peak, 8 kHz to 12 kHz, USB/LSB/AM/FM; **only clips recorded from the microphone** (MIC: the DSP's probe of the transmit source, `radio_src_stream`, 48 kHz to 8 kHz; header byte 7 `M`, CRC made again); clips of the receive audio refused at the key and again when read (47 CFR 97.113); tests/test_vmem_send.c, test_vmem.c | AUDIO via gen_tx | TXG_SRC_VMEM: 23 s, 5, 60/h, 3 s; asks 22 s | `GEN_TX_BENCH_VMEM` 0, and TX_AUDIO's B0-B11 | bench checks (below): the microphone's ADC live while receiving, then SEND |
| ARDOP | DIGITAL > ARDOP: CALL, BW, CONNECT/DISC, STOP | `app/ardop.c` (the session in a task of its own: receive feed at 12 kHz, events, the operator's CONNECT only, never answering: listen off), `app/ardop_tx.c` (frames through a 0.5 s ring onto gen_tx), `app/ardop_id.c` (the CW ID, 97.119), `app/ardop_ui.c`; the library's session in .highram (rtos/app.ld); tests/test_ardop.c, test_ardop_tx.c, test_ardop_id.c | AUDIO via gen_tx (USB/LSB) | TXG_SRC_ARDOP: 9 s, 10, 60/h, 1 s; **240/h in the operator's session**; asks 8 s | `GEN_TX_BENCH_ARDOP` 0, TX_AUDIO's B0-B11 (B6 for 4/8PSK, 16QAM) | bench checks (below); a host interface for Winlink programs; the data typed or sent (the page only counts what arrives) |
| PC sound (VARA and the like) | DIGITAL > PC TX: TX | `app/usb_tx.c`: the PC's sound through the radio's USB sound card (SHARC source 3) on gen_tx's new PC carrier (nothing fed by the ARM); one touch, one transmission, USB/LSB; ends when the PC goes quiet, at full scale, or with no level to watch (the DSP's probe); `app/usb_tx_ui.c`; tests/test_usb_tx.c | PC via gen_tx (source 3, chosen behind the same compile switch as AUDIO) | TXG_SRC_USBAUDIO: 31 s, 5, 60/h, 1 s; asks 30 s | `GEN_TX_BENCH_USBAUDIO` 0, and refused while `TX_AUDIO_ARM_ENABLED` is 0 | bench checks (below); **CAT PTT** (Bruce, 2026-12-18): with CAT ON on the page, CI-V's 1C 00 01/00 starts and ends PC TX through the same gen_tx_start (`usb_tx_cat_ptt`, civ.c; tests/test_usb_tx.c, test_civ.c); refused otherwise; PTT off and the USB link going unkey at once. CAT ON starts tx_guard's PC TX session (Bruce's second exception): 240 key-ups an hour, no touch a frame; outside it 5 tries and 60/h |
| Satellite FM uplink | DIGITAL > SAT | nothing: **design only**, docs/SAT_UPLINK.md (no split TX, no CTCSS encoder, tx_guard checks the receive frequency) | MIC (planned) | TXG_SRC_SAT_UP (planned) | `SAT_UPLINK_BENCH` (planned) | all of docs/SAT_UPLINK.md |

### ARDOP: how the session is built

- **Its home.** `app/ardop.c` runs the library's session in a task of its
  own ("ardop", the VFP, 12 KB of stack from the heap while the page is
  open): the only caller of `sbx_ardop_*`. The radio task puts the 16 kHz
  receive feed in a ring (`ardop_rx_sample`, RADIO_AUDIO_ARDOP); the task
  takes it to 12 kHz (sstv_pic.c's resampler) for the demodulator, not
  while our own frame is on the air. Frames go through ardop_tx.c's 0.5 s
  ring to gen_tx's AUDIO carrier, which the radio task pulls.
- **RAM.** The library's session (its static `S`, 38,752 bytes) and the
  two rings are in `.highram`, 0x209D1000-0x209E7FFF (rtos/app.ld HIGH,
  between the log and the stacks, not cleared at start: ardop_mem.c clears
  the library's part before its first call; the link fails if a new
  library's section name misses it). dig_rx's 16 KB ring moved there too,
  to keep the 6 MB's floor with the library's ARDOP code (about 41 KB).
- **Winlink over ARDOP** (docs/WINLINK.md): MENU > DIGITAL > WINLINK's
  CONNECT with the ARDOP route calls the same `ardop_connect()` (the
  operator's touch; every lock and limit here) and reads and writes the
  session's data through `ardop_data_*`; it ends the session with
  `ardop_disconnect()` when the mail is over. Nothing else keys; while
  `GEN_TX_BENCH_ARDOP` is 0 it is refused. The CMS route is Wi-Fi only (no
  RF), and WL GATEWAYS' TUNE sets the receiver only.
- **Only the operator's own sessions.** CONNECT (a touch, Transmit ON,
  the bench lock off) calls; the library's LISTEN is off, so nothing
  answers a call by itself (no automatic control, 97.221). CONNECT starts
  tx_guard's session limit (240 frames an hour, `tx_guard_ardop_session`),
  nothing else does; its end, STOP, Transmit OFF or 10 minutes without a
  frame end it.
- **The station ID (97.119).** The call (FT8's, console `ft8 call`) in CW
  at 20 wpm on 1500 Hz (`ardop_id.c`, ITU-R M.1677-1 timing) in front of
  the session's first frame, again within 8 minutes, and on the last
  frame tx_guard would allow; alone after the session's orderly end
  (DISC). If no frame left room for it by 9.5 minutes, the session is
  ended (DISC, then the ID). After STOP, Transmit OFF, a refusal or a cut
  none is sent: the page says to identify by hand.
- **Left:** a host interface (ardopcf-style TCP command and data ports
  over the WiFi link) so Winlink programs can drive it; the page only
  counts the data that arrives. PTT turn-around: the library's leader
  (240 ms) must cover the radio's T/R time plus gen_tx's 50 ms lead.

### Bench checks, phase 3

As above: Bruce at the radio, 50-ohm dummy load, inline wattmeter, an
SDR on a sampler through about 50 dB of attenuation, the USB console
(`log`), Transmit ON, **Max TX Power 1 %**, never an antenna. The general
gen_tx checks above first (with `feld`, `dtmf`, `vmem` for `wspr`).

Feld Hell (`GEN_TX_BENCH_FELD`): only after TX_AUDIO.md's B0-B11 and
`TX_AUDIO_ARM_ENABLED` 1:

- [ ] `gen_tx unlock feld`; HELL page, FELD mode, tone 980 Hz; TX, type
      `TEST DE N0CALL`, OK, at 14.063 MHz USB: on the SDR an on-off keyed
      signal a few hundred hertz wide at dial + 980 Hz; nothing at the dial;
      a second receiver's Feld Hell display shows the text upright.
- [ ] Keying: no clicks on the SDR's waterfall at each pixel (the
      library's 1.5 ms edges); sidebands beyond ±300 Hz of the tone at
      least 40 dB down.
- [ ] LSB at 7.077 MHz: the signal below the dial; still readable (mirror
      images are normal for Hell in LSB unless the receiver is set to it).
- [ ] The longest line (48 characters) ends by itself in about 20 s, no
      "TX cut"; TX again while sending stops it at once.
- [ ] Power at 1 % on the wattmeter; the peak no higher than a steady
      carrier's at 1 % (the level is a fixed data level).

DTMF send (`GEN_TX_BENCH_DTMF`), 2 m FM, 145.500 MHz simplex into the
dummy load (no repeater):

- [ ] `gen_tx unlock dtmf`; DTMF page, a channel holding `123A`, speed
      100 ms; SEND: keyed about 300 ms of carrier, then the four digits,
      off after about 100 ms (log "TX on ... TX off").
- [ ] The SDR in FM: a second receiver's (or the DTMF page's own, on a
      second radio) DTMF decoder shows `123A`; each pair's two tones
      present and no third (the SDR's audio spectrum), the column tone
      about 2 dB above the row tone after de-emphasis.
- [ ] Deviation: peak about 3 kHz on a deviation meter (or the SDR's FM
      demodulator calibrated against a known signal), never over 5 kHz;
      no splatter beyond ±8 kHz on the SDR at -40 dB.
- [ ] The slowest speed (500 ms) and 24 digits: ends by itself in about
      24.4 s, no "TX cut"; SEND (STOP) during it ends it at once.
- [ ] Not FM (USB): SEND refused "FM only", nothing keys.
- [ ] (When the page offers CTCSS) 100.0 Hz CTCSS: the tone at 0.5 kHz
      deviation all through, a CTCSS decoder opens on it; total peak
      under 3.6 kHz.

Voice memory SEND (`GEN_TX_BENCH_VMEM`): only after TX_AUDIO.md's B0-B11
and `TX_AUDIO_ARM_ENABLED` 1; a **test clip** (a signal generator's
1 kHz tone recorded from the receiver, or the operator's own voice heard
off a second radio on the bench), never another station's signal:

- [ ] `gen_tx unlock vmem`; VOICE MEM, pick the clip, SEND: "Sending N",
      keyed, the clip out, off by itself ("Sent"); log "TX on ... TX off
      after" the clip's length plus about 150 ms.
- [ ] USB at 14.200 MHz: the 1 kHz test tone at dial + 1 kHz on the SDR,
      steady level (the fixed peak); nothing above 3 kHz from the dial at
      -40 dB (the resampler's images and the SSB filter); no carrier.
- [ ] FM at 145.500 MHz: deviation about 2.5-3 kHz on the tone's peaks,
      never over 5 kHz; AM at 29.000 MHz: no overmodulation on the SDR
      (the envelope never reaches zero).
- [ ] A damaged clip (cut short on the PC) and a silent one: refused
      with the note, nothing keys.

Voice memory MIC recording (receive only, no bench lock; before SEND's
checks, at any power with the antenna as usual, nothing keys):

- [ ] VOICE MEM, a slot, MIC: "Recording the microphone to N"; speak into
      the HM-243 for 5 s, MIC (STOP): "Saved to N", the row marked MIC.
      PLAY: your own voice, right speed and level, no clicks. If it ends
      at once with "no microphone audio from the DSP", the probe word
      (`dsp 7C010001`, then `scope dv 64`, then `dsp 7C000000`) gives no
      words while receiving: report it; nothing is sent.
- [ ] While recording: the scope keeps running; the web page's audio and
      the decoders pause (the probe takes their slot) and come back after.
- [ ] A slot recorded with REC (received audio): SEND refused "received
      audio is not sent (97.113)", nothing keys; the files on the PC: byte
      7 of a MIC clip is 0x4D, of a REC clip 0x00.

ARDOP (`GEN_TX_BENCH_ARDOP`), only after TX_AUDIO.md's B0-B11 (B6 two-tone
for 4/8PSK and 16QAM) and `TX_AUDIO_ARM_ENABLED` 1; a second station
running ardopcf (or the same build on a second radio) into a second dummy
load, the two coupled through about 60 dB:

- [ ] Receive only first (locked): ARDOP page open, the far station calls
      ours: frames heard counts up, nothing keys (never answers).
- [ ] `ft8 call N0CALL`; `gen_tx unlock ardop`; CALL `K1ABC`, BW 500,
      CONNECT at 14.105 MHz USB: the first frame starts with the CW ID
      (N0CALL at 20 wpm on 1500 Hz, about 4.4 s), then the ConReq; the far
      station answers, the page shows connected, 240/h on.
- [ ] Each frame on the SDR: within the bandwidth asked (500 Hz around
      1500 Hz), sidebands 40 dB down beyond ±500 Hz of the edges; no
      carrier; power at 1 % on the wattmeter.
- [ ] Turn-around: the far station's frames decoded after each of ours
      (the leader covers the T/R time); log "TX on ... TX off" per frame,
      none over 8 s.
- [ ] DISC: the DISC frame, then the CW ID alone; idle, 240/h off.
- [ ] A session of 10 minutes: an ID within every 8 minutes (the SDR's
      recording, or the console's `ardop`).
- [ ] STOP mid-session: off at once, no ID, the page says "identify by
      hand"; Transmit OFF mid-session: the same.
- [ ] The page closed mid-session: DISC and the ID, then the task gone
      (`ardop`: page closed; `heap` as before).

PC TX (`GEN_TX_BENCH_USBAUDIO`), only after TX_AUDIO.md's B0-B11 and
`TX_AUDIO_ARM_ENABLED` 1; the PC on the radio's USB port, its sound
output the radio's USB codec (USB AUDIO CODEC) at a moderate level:

- [ ] `gen_tx unlock usbaudio`; PC TX page; the PC plays a 1 kHz tone;
      TX at 14.200 MHz USB: keyed, the tone at dial + 1 kHz on the SDR, the
      page's level a steady percentage; the PC stops: off within about
      0.6 s ("the PC stopped").
- [ ] The PC's level at full scale: ended within about 0.3 s ("turn its
      level down"); at a normal level the ALC as for the microphone, no
      splatter beyond 3 kHz from the dial at -40 dB.
- [ ] A two-tone (700 and 1900 Hz) from the PC: IMD3 at least 30 dB down.
- [ ] VARA HF (or WSJT-X) playing, CAT OFF: one touch, one transmission;
      its own PTT (CAT) keys nothing (CI-V's 1C 00 01 answered NG).
- [ ] CAT PTT keys only with PC TX selected: the PC TX page closed, or
      open with CAT OFF: the program's PTT answered NG, nothing keys; CAT ON
      with another page's mode armed since (FT8's TX): NG.
- [ ] CAT ON (hamlib PTT method CAT, or VARA's CAT): the program's PTT on
      keys within about 20 ms (the SDR, the TX lamp), its PTT off unkeys
      at once (log "PC sound: stopped"); each frame a key-up.
- [ ] CAT ON, keyed: the USB cable pulled: off at once ("the PC's USB link
      went"); the program closed: the same; the PC's sound stopping with
      the PTT left on: off within about 0.6 s ("the PC stopped").
- [ ] A VARA session on CAT PTT, CAT ON: frames keep keying with no
      touch a frame (the log: a "PC sound: asked" line a frame, well past
      5 and on past 60, none refused); a touch within every 10 minutes keeps it
      going, none for 10 minutes stops it (the operator-idle stop).
- [ ] The session ends: CAT OFF, STOP, closing the page, Transmit OFF and
      the USB cable out each end it (the PC's next PTT answered NG,
      nothing keys); CAT ON again with a touch starts a new one.
- [ ] 30 s at most: a longer PC sound is cut by radio.c at 30 s.
- [ ] STOP half way, and closing the page half way: the transmitter off
      at once.

ARDOP: no bench check until the session exists (above).

Satellite uplink: docs/SAT_UPLINK.md's checks, when it is built.
