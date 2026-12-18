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
