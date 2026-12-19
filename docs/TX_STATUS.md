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
| **FREQ** (the digital modes' modulator) | the ARM's *frequency*, 24 kHz, Q15 of 4000 Hz: one constant-envelope tone that moves. In USB/LSB it lands at dial + f (what USB with that audio tone makes); in FM it is the deviation | `radio_tx_digital` + the SHARC's 74 word; the voc task runs a `struct dv_mode`'s tx side | used only by gen_tx (FT8, FT4, JT65, WSPR, RTTY, FSK Hell, SSTV, Olivia, the APRS beacon); PC-tested only |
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
| FT4 | FT8 page, its FT4 mode (the key under RETURN) | receive; library transmitter `sbx_ft4_tx_*` (FREQ: 4-GFSK, 105 symbols of 48 ms, 5.04 s, tones 20.833 Hz apart); FT8's sequencer (the same 77-bit texts) | **built here (branch tx3b)**: CQ and REPLY in FT4 as in FT8, on 7.5 s cycles (our turn every other one, keyed 0.4 s in, skipped if later than 1 s); decoded at 5.8 s while a contact is on; a line heard in FT8 is not answered in FT4 (nor the reverse), switching the mode stops the contact. Its own lock `GEN_TX_BENCH_FT4` 0 (console `gen_tx unlock ft4`), its own limits TXG_SRC_FT4 (8 s, 5 tries, 60/h, 7 s gap; asks 7 s). Bench check left | FREQ (USB) via gen_tx | low |
| WSPR | DIGITAL > WSPR | receive; library transmitter `sbx_wspr_*` (FREQ); TXG_SRC_WSPR's rules (120 s, 5 tries, 6/h, 230 s gap) | **built here**: the page's TX key (one transmission at the next even minute per press; again: stop), call/grid from settings (GPS grid first), dBm from Max TX Power, UTC from the FT8 clock, 116 s key-down (radio.c's 30 s cap lifted for WSPR only, `tx_guard_ask_max`). Bench check left. Locked by `GEN_TX_BENCH_WSPR` 0 | FREQ (USB) via gen_tx | low |
| MarsChat beacon | WSPR page, MARS view (receive) | receive; library beacon frames as WSPR symbols (`sbx_marschat_beacon_start/next` into `sbx_wspr_set_symbols`, c3d72402; header in src/include) | **not wired (branch tx3b), documented**: the MARS view has no text entry or send key; a beacon is several frames, one per 2-minute WSPR slot, so it needs a press that starts a run (each frame a WSPR transmission: TXG_SRC_WSPR's 230 s gap means every other slot, the run several minutes long, which is unattended-looking and wants its own source and tries), a CW callsign ID after the frames (97.119: the frames do not carry the call in the clear), and a bench check of a frame decoded by a second MarsChat receiver. Then WSPR's path (FREQ via gen_tx) | FREQ (USB) | low-med |
| PSK31 / PSK63 | DIGITAL > PSK | receive; library transmitter `sbx_psk_tx_*` (audio, any rate) | **built here**: the page's TX key opens a line (48 at most); OK sends it in the page's mode at its carrier; TXG_SRC_PSK (31 s, 5, 30/h). On gen_tx's AUDIO carrier, so refused until `TX_AUDIO_ARM_ENABLED` is 1, then locked by `GEN_TX_BENCH_PSK` 0 | AUDIO (USB, LSB) via gen_tx | med (IMD: needs B6 two-tone) |
| RTTY | DIGITAL > RTTY | FSK on FREQ, TX line, TXG_SRC_RTTY | **moved onto gen_tx here** (its own keying gone: an ask radio.c had not taken was left standing and could key the microphone later; stock's DSP was not refused). One line per OK, armed by the touch. Bench check left (docs/HF_TX_RTTY.md). Lock: `GEN_TX_BENCH_RTTY` 0 | FREQ (USB, LSB) via gen_tx | low |
| CW memories | DIGITAL > KEYER | keyed per element | bench check only (docs/HF_TX.md) | CW | low |
| Feld Hell | DIGITAL > HELL | receive; library `sbx_hell_tx_*` (audio, on-off keyed) | page key; AUDIO carrier | AUDIO | med |
| FSK Hell (the library's "FM Hell") | DIGITAL > HELL, TX key | library `sbx_fmhell_tx_*` (FREQ); TXG_SRC_HELL (31 s, 5, 30/h, 3 s) | **built here**: the HELL page's TX key opens a line (48 at most, ~19 s); OK sends it as IZ8BLY FSK-Hell on the page's pair (FSK: ink on the tone, blank 245 Hz above; FSK-R: blank 245 Hz below), USB or LSB, HF; Feld refused (AUDIO). Bench check left. Lock: `GEN_TX_BENCH_FSKHELL` 0 | FREQ (USB, LSB) via gen_tx | low |
| SSTV send (Robot 36/72, Martin M1/M2, Scottie S1/S2, PD90) | DIGITAL > SSTV, SEND | receive; library encoder with frequency output (`sbx_sstv_tx_read_freq`, shackbox-modes c3d72402) | **built here (branch tx3b)**: SEND sends the page's picture (received, or a saved one from the card's SSTV folder shown by VIEW): the first press picks the mode (MULTI), the second sends one picture in USB at dial + 1100..2300 Hz; a press while sending, or closing the page, stops it. The picture is lent by the receiver (not written, cleared or freed while sent). Modes up to 2 minutes only (Martin M1 115 s the longest; PD120 and longer are over automatic transmit's 2-minute cap). Own lock `GEN_TX_BENCH_SSTV` 0 (`gen_tx unlock sstv`), own limits TXG_SRC_SSTV (120 s, 5 tries, 8/h, 240 s gap; asks 118 s, radio.c's cap lifted for it as for WSPR). Bench check left (the PA's duty cycle at 1 %: B10) | FREQ (USB) via gen_tx | med |
| WEFAX transmit | none | library `sbx_wefax_tx_*` | **not planned (Bruce, 2026-12-18): WEFAX stays receive only** | — | — |
| Olivia | DIGITAL > OLIVIA (branch tx3c-olivia only) | receive `sbx_olivia_rx_*` (the receivers' work area as SBX_RXMODE_OLIVIA, 12 kHz, in the ft8 task); send `sbx_olivia_tx_*` with its frequency output `sbx_olivia_tx_freq` (24 kHz, the band's top at most 3900 Hz): our own constant-envelope waveform (one tone at a time, gliding between them), read by our receiver only, NOT checked against any other Olivia program; library 8bb0840a (the receiver in the work area, the transmitter its own 396-byte static) | **built on branch tx3c-olivia, held for RAM**: the page (MODE 8/250, 8/500, 16/500, 32/1000, 4/250, 16/1000; CENTRE, MULTI 10 Hz a step; CLEAR; a typed TX line of 48; STOP), USB only, HF only, the band inside 300..2700 Hz or refused with a note; STOP, closing the page and Transmit OFF end a line at once. Its own lock `GEN_TX_BENCH_OLIVIA` 0, its own limits TXG_SRC_OLIVIA (41 s, 5 tries, 30/h, 3 s gap; asks 40 s, over radio.c's 30 s by tx_guard_ask_max). On top of JT65 it leaves 20,360 bytes free (measured, ARM link), under the 32,768 floor: Olivia costs 17.1 kB (the library's receiver and transmitter code about 10 kB, the page, its text and strings the rest). Without JT65 it would leave about 42 kB (estimated from the two measurements). Waits for Bruce's choice (Olivia or JT65 first) or room made elsewhere; then the bench check | FREQ (USB) via gen_tx | low |
| JT65 | FT8 page, its JT65 mode (the key under RETURN: FT8, FT4, JT65) | receive (`sbx_jt65_*`, the receivers' work area as SBX_RXMODE_JT65, 52 s of each minute at 12 kHz, 200..2700 Hz); library transmitter `sbx_jt65_tx_*` (FREQ: JT65A, 126 symbols of 4096/11025 s, 46.8 s from 1 s into the minute, sync at the offset, data 2..65 steps of 2.69 Hz above); FT8's sequencer, its texts made JT65's (reports clamped to -01..-30, RR73 sent as RRR) and checked with `sbx_jt65_check` | **built here (branch tx3c)**: CQ and REPLY in JT65 as in FT8, on UTC minutes (our turn every other one, keyed 0.9 s in, skipped if later than 2 s); a line heard in FT8 or FT4 is not answered in JT65 (nor the reverse); a text JT65 cannot carry (a non-standard call such as N0CALL) ends the contact unkeyed. Its own lock `GEN_TX_BENCH_JT65` 0 (console `gen_tx unlock jt65`), its own limits TXG_SRC_JT65 (51 s, 5 tries, 30/h, 115 s gap; asks 50 s, over radio.c's 30 s by tx_guard_ask_max). TUNE's JT65 dials are from memory (docs/PROVENANCE.md). Free RAM with it: 37,464 bytes (59,240 before JT65, lib 8bb0840a). Bench check left | FREQ (USB) via gen_tx | low |
| JT9 | none (no receive either) | library receiver and transmitter (`sbx_jt9_*`); header in src/include (branch tx3c) | **held for RAM (branch tx3c)**: JT65's receive and send took 21.8 kB (59,240 to 37,464 free); JT9's receiver is about 13 kB more of code, which would leave about 24 kB, under the 32,768 floor. Waits for room (a smaller receiver, or room made elsewhere); then the FT8 page's fourth mode, as JT65 | FREQ | low |
| APRS beacon (one per press) | DIGITAL > APRS, BEACON key | library AFSK modulator (`sbx_aprs_*`: Bell 202 as FM deviation, AX.25 UI frame); TXG_SRC_BEACON (5 s, 10, 30/h, 60 s gap) | **built here**: BEACON sends one position beacon (call from `ft8 call`, SSID -7 unless given, path WIDE1-1,WIDE2-1, GPS position, symbol `/[`, comment ShackBox), FM only, 3 kHz deviation, 4 s at most (~1 s); never again by itself. test_tx_paths' receive-only check of the page changed on purpose (BEACON only). Bench check left. Lock: `GEN_TX_BENCH_APRS` 0 | FREQ (FM) via gen_tx | med |
| APRS timed beacon | DIGITAL > APRS, TIMER key (STOP while it runs) | the one-press beacon's frame and modulator; app/aprs_timer.c (the clock); TXG_SRC_TBEACON (5 s, 10 without a touch, 12/h, 290 s gap) | **built here** (tx-bbs): N minutes typed (5..60) start it with a touch; the beacon at once, then every N minutes; stopped for good by TIMER, the page closed, Transmit OFF, the dial or mode moved, another mode armed, a beacon refused or cut (its limits, or the automatic-transmit watchdog: no touch for Auto TX minutes, 10 by default, 60 at most), or no beacon possible for 30 s. Bench check left. Lock: `GEN_TX_BENCH_TBEACON` 0 | FREQ (FM) via gen_tx | med-high (automatic) |
| APRS SmartBeaconing | none | library smartbeacon | speed/turn-driven beacons; its own source and bench check | FREQ (FM) via gen_tx | med-high (automatic) |
| APRS digipeater | none | library `digi` (off, band-locked) | everything in the firmware; unattended (97.221) | FREQ (FM) | high |
| Packet terminal / BBS | DIGITAL > BBS: AUTO switch, TERM view (CONN, SEND, BYE) | **built here** (tx-bbs): the library's AX.25 link (`sbx_ax25_*`, already linked with the APRS modem) run in the aprs task (app/pkt_link.c), frames out on gen_tx's FREQ carrier in FM (the beacon's AFSK, 3 kHz), in from the BBS's monitor; channel access (app/pkt_csma.c: squelch/frame DCD, p 64/256, 100 ms slots, TXDELAY 300 ms); AUTO answers by itself only 6 m and up inside tx_guard's 97.221 segments (tx_guard_auto_digital), OFF at every start, its own limits (app/pkt_auto.c: 4 connections/h, 60 s rest, 10 min a connection, 2 min idle, 60 s keyed/h, 128-byte frames, window 2); the commands L/R/S/K/B/H on the card's mailbox (app/bbs_cmd.c); the operator's own (attended) connection anywhere the band plan allows. TXG_SRC_BBS (10 s, 5, 30/h, 3 s) and the watchdog hold both. Bench check left (docs/BBS.md). Lock: `GEN_TX_BENCH_BBS` 0 | FREQ (FM) via gen_tx | high |
| DTMF send | DIGITAL > DTMF ("SEND: TX locked") | detector | two tones at once: AUDIO in FM (a tone generator), or the SHARC's own | AUDIO (FM) | low-med |
| Voice memory SEND | DIGITAL > VMEM | record, play to the speaker | AUDIO carrier (speech, through COMP-free data level) | AUDIO | med |
| ARDOP | none | library modem and ARQ (`sbx_ardop_*`, audio) | page, PTT turn-around timing, AUDIO; 4/8PSK, 16QAM need linearity | AUDIO | high |
| VARA | none (receive-only monitor) | receive monitor only | not planned (closed protocol) | — | — |
| DV modes (DMR, P25, YSF, NXDN, M17, D-STAR) TX settings | SET > DV Modes ("TX locked (bench check first)") | upstream's DV transmit by PTT | ShackBox's own TX settings (talkgroup, contact, ID) unlocked after a bench check | DV | med |
| D-STAR DV picture | DIGITAL > PICTURE | receive only | slow-data picture transmit (format: picfile.h, partly unknown) | DV | med |
| D-STAR reply, DV set, DV memory | DV pages ("TX locked (bench check first)") | the choices are kept | automatic reply transmit (stock answers a call); DV memory sends | DV | med-high (automatic) |
| Hotspot | DIGITAL > HOTSPOT | reflector to the speaker, receive only | relaying reflector traffic on the air: unattended (97.201/97.205 rules) | DV | high |
| Satellite | DIGITAL > SAT | receive, Doppler-tuned downlink | uplink with Doppler; half duplex only on this radio | MIC/FREQ | med |
| Antenna sweep | SWR page, START | tx_guard's band plan, the SWR bridge readings radio.c keeps, the CW keyer | **built here** (app/sweep_tx.c; docs/ANTENNA_SWEEP.md): 25 short CW carrier steps across the amateur band the dial is in, read from the radio's own bridge, at up to 5 % (the sweep alone: `tx_guard_sweep_ceiling`, Bruce 2026-12-18); a step over 5:1 unkeyed at once, marked and passed; the callsign in CW after the last step; the plot, the lowest SWR, the 2:1 bandwidth. Its own sources TXG_SRC_SWEEP / TXG_SRC_SWEEP_ID (1 s a step, 20 s a sweep, 6 an hour, 60 s apart). Not the library's `antenna` crate (it stops at a trip; change suggested). Bench check left. Lock: `GEN_TX_BENCH_SWEEP` 0 | CW carrier (radio.c), CW keyer for the ID | med |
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
   in this order, each with its own reason (gen_tx.h; the pages' words
   in app/gen_tx_text.h, English and Japanese): Transmit OFF
   (`TXG_TX_OFF`); the mode locked (`TXG_LOCKED`, its bench switch
   only); not armed (`GEN_TX_NOT_ARMED`); the radio not ready, booting,
   the DSP being loaded or held, stock's DSP program from flash
   (`GEN_TX_NOT_READY`); anything else transmitting or asked
   (`GEN_TX_BUSY`); the radio mode not one the signal may use; outside
   the band plan (tx_guard_freq); AUDIO with the ARM's sound compiled
   off (`GEN_TX_NO_SOUND`). Then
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
#define GEN_TX_BENCH_FT8     0   /* 1 once FT8's bench check passed */
#define GEN_TX_BENCH_WSPR    0
#define GEN_TX_BENCH_PSK     0
#define GEN_TX_BENCH_RTTY    0
#define GEN_TX_BENCH_FSKHELL 0
#define GEN_TX_BENCH_APRS    0
#define GEN_TX_BENCH_SWEEP   0   /* the antenna sweep (app/sweep_tx.c): gen_tx's lock and arming only */
#define GEN_TX_BENCH_FT4     0
#define GEN_TX_BENCH_SSTV    0
#define GEN_TX_BENCH_JT65    0
#define GEN_TX_BENCH_OLIVIA  0
```

The console names for `gen_tx unlock` are `ft8`, `wspr`, `psk`, `rtty`,
`fskhell`, `aprs`, `sweep`, `bbs`, `tbeacon`, `ft4`, `sstv`, `jt65` and
`olivia`. (`ft8 unlock` unlocks FT8 only.) The antenna sweep's bench
checks are in docs/ANTENNA_SWEEP.md (a dummy load, a known mismatch, then
an antenna in a ham band); it is the one path allowed above Max TX Power
(5 % at most), so its first check is the wattmeter.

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
      start is refused with its own reason, not "locked" (WSPR: "WSPR
      TX: the radio is not ready ..."; FT8: "transmit refused: the radio
      is not ready ..."); nothing keys.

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

FT4 (`GEN_TX_BENCH_FT4`), 20 m (14.080 MHz USB), the FT8 page in FT4
(the key under RETURN shows FT4), the UTC from the GPS:

- [ ] FT8 unlocked but FT4 not (`ft8 unlock` only): CQ in FT4 says "FT4
      TX locked: bench check first"; nothing keys. Then `gen_tx unlock
      ft4`.
- [ ] CQ: keyed about 0.4 s into a 7.5 s cycle (log "TX FT4 CQ ... ms
      into the slot", "TX on: ..., 7 s"), off by itself about 5.2 s later
      (log "TX off after ~5100 ms"), no "TX cut"; the next CQ two cycles
      (15 s) later; after 5 unanswered CQs "CQ 5 times, no answer" and
      nothing more.
- [ ] The SDR: four tones 20.833 Hz apart (about 83 Hz wide, the
      lowest at dial + offset, default 1500 Hz); no carrier at the dial;
      nothing else above the noise more than 50 dB down. Every
      transmission ends before the cycle's 7.5 s.
- [ ] A second receiver running an FT4 decoder decodes "CQ CALL GRID",
      with DT within +-0.5 s.
- [ ] Answering: a second station (or a second radio on the dummy load's
      sampler) calls CQ in FT4; REPLY on its line: our answer goes in the
      opposite cycle, and the contact runs to RR73/73 in the turns that
      follow (the decode at 5.8 s leaves time for the next turn: note it
      if a turn is skipped "too late for the slot").
- [ ] A line heard in FT8 (switch back after decoding one), REPLY in
      FT4: refused "FT4: that line was heard in FT8"; the mode key during
      a contact stops it (transmitter off at once).
- [ ] In LSB: CQ is accepted, the key-up refused ("transmit refused: USB
      only") and the contact stops.

JT65 (`GEN_TX_BENCH_JT65`), 20 m (14.076 MHz USB), the FT8 page in JT65
(the key under RETURN shows JT65), the UTC from the GPS, a call that is
a standard one (JT65 cannot carry N0CALL-style calls):

- [ ] FT8 unlocked but JT65 not (`ft8 unlock` only): CQ in JT65 says
      "JT65 TX locked: bench check first"; nothing keys. Then `gen_tx
      unlock jt65`.
- [ ] Receive first: with a JT65 station on the air (or a second radio
      sending JT65A on the dummy load's sampler), its lines appear about
      52-55 s into the minute; note the decode time from the log ("JT65
      ... decoded"): over 59 s, the next turn is skipped "too late".
- [ ] CQ: keyed about 0.9 s into a UTC minute (log "TX JT65 CQ ... ms
      into the slot", "TX on: ..., 50 s"), off by itself about 46.8 s
      later (log "TX off after ~46800 ms"), no "TX cut"; the next CQ two
      minutes later; after 5 unanswered CQs "CQ 5 times, no answer".
- [ ] The SDR: one constant-amplitude tone; the sync tone at dial +
      offset (default 1500 Hz), the data tones up to about 177 Hz above
      it; no carrier at the dial; nothing else above the noise more than
      50 dB down. Every transmission ends before the minute's 50 s.
- [ ] The power and the PA over 47 s at 1 %: steady, not warm (the duty
      cycle: half of each two minutes).
- [ ] A second receiver running a JT65 decoder decodes "CQ CALL GRID",
      with DT within +-1 s.
- [ ] Answering: a second station calls CQ in JT65; REPLY on its line:
      our answer goes in the opposite minute, with a report of -01..-30
      (JT65's), and the contact runs to RRR/73.
- [ ] A line heard in FT8, REPLY in JT65: refused "JT65: that line was
      heard in FT8"; the mode key during a contact stops it at once.
- [ ] In LSB: CQ is accepted, the key-up refused ("transmit refused: USB
      only") and the contact stops. SET > Function > TOT at 1 minute does
      not cut a JT65 transmission (46.8 s).

Olivia (`GEN_TX_BENCH_OLIVIA`, branch tx3c-olivia), 20 m (14.106 MHz
USB), DIGITAL > OLIVIA, MODE 8/250, CENTRE 1500. Our transmitter sends
our own constant-envelope waveform, read by our receiver only: whether
other Olivia programs read it is what this check finds out.

- [ ] Still locked: TX, a line, OK: "Olivia TX: locked (bench check
      first)"; nothing keys. Then `gen_tx unlock olivia`.
- [ ] In LSB: "Olivia TX: USB only"; MODE 32/1000 with CENTRE turned to
      2300 Hz: "Olivia TX: the band must be inside 300..2700 Hz"; nothing
      keys in either.
- [ ] "CQ CQ DE CALL CALL" (18 characters), OK: keyed at once (log "TX
      on: ..., 40 s"), the status "Sending (STOP ends it)", off by itself
      about 14 s later, no "TX cut".
- [ ] The SDR: one constant-amplitude tone hopping across 1375..1625 Hz
      (8 tones 31.25 Hz apart, 31.25 a second, gliding between them); no
      carrier at the dial; nothing else above the noise more than 50 dB
      down.
- [ ] A second radio's OLIVIA page (the same mode and centre) on the
      dummy load's sampler shows the line, LOCKED, Q well over 33.
- [ ] Another Olivia program (on the SDR's audio, 8/250 at 1500 Hz):
      note whether it decodes the line at all, and how well. Our
      waveform is not the usual Olivia audio: a failure here is a
      finding, not a fault of the bench.
- [ ] 48 characters (the longest line) in 8/250: off after about 33 s,
      inside the 40 s asked; STOP during it, closing the page during it,
      and Transmit OFF during it each end it at once ("TX off" within a
      poll).
- [ ] MODE 32/1000 and 4/250 the same short line: the band on the SDR
      is the page's (1000 Hz and 250 Hz wide about the centre).

SSTV send (`GEN_TX_BENCH_SSTV`), 20 m (14.230 MHz USB), the SSTV page,
a picture on it (VIEW a saved one, or received):

- [ ] Still locked: the key shows "TX locked (bench first)" and a press
      says "SSTV TX: locked (bench check first)"; nothing keys. Then
      `gen_tx unlock sstv`.
- [ ] No picture (CLEAR, then SEND): "SSTV TX: no picture to send ...";
      nothing keys. In LSB or FM: SEND twice gives "SSTV TX: USB only".
- [ ] SEND: the status line "SEND: Robot 36, 37 s ..."; MULTI turns the
      mode (Robot 36, Martin M2, Scottie S2, Robot 72, PD90, Scottie S1,
      Martin M1); EXIT drops it, nothing keys.
- [ ] Robot 36, SEND twice: keyed at once (log "TX on: ..., 118 s"), off
      by itself after about 37 s (log "SSTV: sent"), no "TX cut"; "SSTV TX:
      sent", nothing more by itself.
- [ ] The SDR: one constant-amplitude tone moving between dial + 1100 and
      dial + 2300 Hz (the VIS at the start: 1900, 1200, 1100/1300 Hz),
      about 2.5 kHz wide in all; no carrier at the dial; nothing else above
      the noise more than 50 dB down.
- [ ] A second receiver with an SSTV decoder (the SDR's audio, or a
      second radio's SSTV page) shows the picture the right way round, its
      colours right, the mode read from the VIS. Then Martin M1 (115 s,
      the longest), Scottie S1 and PD90 the same.
- [ ] Martin M1 at 1 %: the power steady over the 115 s, the PA not warm
      (src/dsp/TX_AUDIO.md's B10, the duty cycle); a second SEND within
      240 s of the end refused (tx_guard's gap, "SSTV TX: refused").
- [ ] While sending: a picture coming in is not drawn over the one sent
      (the line counter says lost), VIEW says "Sending the picture: VIEW
      after it"; SEND stops it at once ("SSTV TX: stopped"); closing the
      page stops it at once; Transmit OFF stops it at once.
- [ ] SET > Function > TOT at 1 minute: Martin M1 is cut at 60 s ("TX
      cut"), the picture given back.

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

RTTY (`GEN_TX_BENCH_RTTY`): docs/HF_TX_RTTY.md's bench checklist
(`gen_tx unlock rtty` first), plus:

- [ ] Still locked (no `unlock`): the line's OK says "RTTY TX: locked
      (bench check first)"; nothing keys.
- [ ] Stock's DSP program running (the RTTY page open after a boot from
      flash, before the SD card's DSP is loaded): OK refused ("TX: the
      radio is not ready ...", gen_tx's GEN_TX_NOT_READY); nothing keys,
      and nothing keys later either.
- [ ] Two lines: each needs its own OK; the second is not sent by itself.

FSK Hell (`GEN_TX_BENCH_FSKHELL`), 20 m (14.063 MHz USB):

- [ ] `gen_tx unlock fskhell`; the HELL page, mode FSK, tone 980 Hz; TX,
      type TEST DE N0CALL, OK: keyed (log "TX on: ..."), off by itself
      after about 6 s (2.5 characters a second), no "TX cut".
- [ ] The SDR: two lines only, dial + 980 Hz (ink) and dial + 1225 Hz
      (blank), constant amplitude, nothing between them but the glides;
      no carrier at the dial; nothing else above the noise more than
      50 dB down.
- [ ] A second receiver running a Hell decoder (FSK-Hell, 245 Hz shift),
      or a second radio's HELL page in FSK: the text reads, not
      mirrored.
- [ ] FSK-R: the blank 245 Hz below the ink (dial + 1225 ink, 980 blank)
      and decoded as FSK-R. LSB at 7.040 MHz: both lines below the dial;
      decoded.
- [ ] Mode Feld: OK refused "HELL TX: FSK or FSK-R only"; nothing keys.
- [ ] The longest line (48 characters) ends by itself in about 19 s.
- [ ] Closing the page while it sends: the transmitter off at once.

APRS beacon (`GEN_TX_BENCH_APRS`), 2 m (144.390 MHz FM in the US; the
local APRS frequency elsewhere), 50-ohm dummy load:

- [ ] Transmit OFF: BEACON shows "APRS TX: transmit is off"; nothing
      keys. Transmit ON, still locked: "APRS TX: locked (bench check
      first)".
- [ ] `gen_tx unlock aprs`, no call set: "APRS TX: no call (console: ft8
      call)"; no GPS fix (GPS off or indoors): "APRS TX: no GPS position";
      in USB: "APRS TX: FM only"; nothing keys in any of them.
- [ ] Call and GPS fix, BEACON: keyed once (log "TX on: ..., 4 s"), off
      by itself in about 0.6 s, no "TX cut"; the status line "APRS TX:
      sent" and nothing more by itself (watch 5 minutes).
- [ ] The SDR (FM demodulated, or a deviation meter): the two AFSK tones
      1200 and 2200 Hz, peak deviation about 3 kHz (2.5 to 3.5), the
      flags first (about 200 ms); occupied bandwidth inside 16 kHz.
- [ ] A second receiver with an APRS decoder (a TNC or a sound-card
      decoder on a scanner's audio) decodes
      `CALL-7>APZ705,WIDE1-1,WIDE2-1:=` with the radio's position and
      "ShackBox".
- [ ] BEACON again within 60 s of the end: refused (tx_guard's gap, the
      log says why), "APRS TX: refused (the log says why)"; nothing keys.
- [ ] Transmit OFF during the beacon: off at once.

APRS timed beacon (`GEN_TX_BENCH_TBEACON`), the same set-up (dummy load,
1 % power, the SDR, the second receiver with an APRS decoder), after the
one-press beacon's check:

- [ ] Still locked: TIMER, minutes, ENT: "APRS TX: timer locked (bench
      check first)"; nothing keys. `gen_tx unlock tbeacon`.
- [ ] SET > Function > Auto TX 60 (the watchdog's longest; the default 10
      stops the timer after about 10 minutes without a touch, by design).
- [ ] TIMER, 5, ENT: a beacon at once; the key shows STOP (amber); the
      status line "APRS timer: every 5 min, next 4:5x, 1 sent". The next
      beacons 5 minutes apart (watch 3), each decoded, deviation 2.5-3.5
      kHz as above.
- [ ] TIMER, 2, ENT: held to 5 minutes. TIMER, 99: 60.
- [ ] Each stops it for good (TIMER shows TIMER again, nothing keys for
      the next 10 minutes): STOP; closing the page; Transmit OFF; one
      step of the dial; the mode to USB; BEACON pressed (another arming);
      no touch for Auto TX minutes (the log says "no operator", the
      status line "stopped: a transmit limit").
- [ ] Transmit OFF during a beacon: off at once, the timer stopped.
- [ ] Restart: the timer is not running (it is never saved).

For every FREQ mode above, watch the SDR for the end: the last samples
out, the modulator idles at 0 Hz (the carrier at the dial in USB/LSB,
unmodulated carrier in FM) until gen_tx lets go of the transmitter (at
most a poll or two, ~10-20 ms). Note it if it is longer or visible as a
click.

## What the library (shackbox-modes) needs

- **FT4**: done (`sbx_ft4_tx_*`, shackbox-modes c3d72402); wired on
  branch tx3b.
- **SSTV**: done (`sbx_sstv_tx_read_freq`, c3d72402); wired on branch
  tx3b. **WEFAX**: receive only (Bruce, 2026-12-18); no transmit.
  **Olivia**: done (8bb0840a: the receiver in the receivers' work area,
  the transmitter a static of its own). The firmware side is built on
  branch tx3c-olivia and held for RAM (its row): its code is the cost now.
- **MarsChat**: done (beacon frames as WSPR symbols, c3d72402); the
  firmware side is left (see its row).
- **JT65/JT9**: done (frequency samples, c3d72402). JT65 wired on branch
  tx3c (receive and send, 21.8 kB of RAM); JT9 held for RAM (its receiver
  about 13 kB of code more): a smaller JT9 receiver would let it in.
- **Packet/BBS**: built (tx-bbs); the bench check against a second TNC
  (docs/BBS.md) is left.
- **Antenna sweep**: the `antenna` crate's sweep stops at its trip;
  Bruce's rule is "over 5:1: unkey, mark the step, go on". A
  mark-and-continue mode, or a summary of readings given to it, would let
  the firmware use the crate instead of its own plan and summary
  (docs/ANTENNA_SWEEP.md, "Open").

## Later phases (separate tasks)

Feld Hell (AUDIO), APRS SmartBeaconing, DTMF, voice memory SEND, ARDOP,
JT9 and Olivia (RAM first, see their rows), the DV-mode items, the
satellite uplink. WEFAX transmit is not planned. (The antenna sweep, the
timed APRS beacon and packet/BBS transmit are built: branches `tx-sweep`
and `tx-bbs`, docs/ANTENNA_SWEEP.md, docs/BBS.md.)

Where the library runs (branch `tx3b`): shackbox-modes is built
hard-float, so its code may use the VFP and NEON registers anywhere, and
the gui task has no VFP context. Every library call of a mode on gen_tx
is now in a task that has one: FREQ modes load and start their
transmitter in the mode's start (the voc task); AUDIO modes in the
mode's start, which gen_tx now runs from its poll (main.c's radio loop,
the dsp task, which now says `portTASK_USES_FLOATING_POINT()`), not from
`gen_tx_start` in the gui task; FT8 checks a scheduled message in the
ft8 task (`sbx_ft8_encode`) and WSPR checks its call and grid in C
(`wspr_tx_message_ok`, compared with the library's answer by
test_wspr_tx). `tools/test_tx_fp.py` checks the sources for it.
