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
| DV modes (DMR, P25, YSF, NXDN, M17) TX settings | SET > DV Modes (TX keys, lock line) | **built here (tx-dv)**: DMR talkgroup, private-call contact, colour code; YSF DG-ID and destination; P25 NAC and talkgroup; NXDN RAN and group; M17 CAN and destination; saved (settings 412..451), checked against each spec's ranges (modes/dv_tx.h). Each mode sends them once its bench lock is off, otherwise the fixed values (TG 91 CC 1; YSF to ALL; NAC 293 TG 1; RAN 1 group 1; CAN 0 to ALL). Bench check left. Locks: `DV_TX_BENCH_{DMR,YSF,P25,NXDN,M17}` 0; `dvtx unlock MODE` (USB console) | bench checks below | DV (PTT) | med |
| D-STAR DV picture | DIGITAL > PICTURE | receive only (RAW capture, JARL fast-data counted) | **not built, by decision (tx-dv)**: the transport is JARL STD 6.0 7.1-7.4, but how Icom's Picture puts a JPEG into it (a header, name, size, part numbers, a check) is public nowhere we found, so nothing a stock radio would show can be sent; and that the voice frames' 72 bits scramble from bit 0 is our reading of 7.4, unchecked. Needs first: a RAW capture of a stock transfer decoded on the bench, the container written down in picfile.h, then an encoder with a round-trip test against pic_data_frame | DV | med |
| D-STAR automatic reply | MENU > DV A-RPLY (REPLY TX key, badge) | **built here (tx-dv)** (app/dv_send.c): "ON" only (our call to the caller, ~1 s of silence), armed for this session by a touch, OFF after 3 min without one, never with Transmit OFF; TXG_SRC_DVREPLY (4 s, 3 tries, 10/h, 30 s gap). Bench check left. Lock: `DV_SEND_BENCH_REPLY` 0; `dvtx unlock reply`. VOICE and POSITION are not built | bench checks below | DV | high (automatic, attended only) |
| D-STAR DV memory send | DIGITAL > VMEM (not wired) | **core built here (tx-dv)** (app/dv_send.c): start by a touch, up to 20 s, the clip in place of the microphone into the AMBE encoder, let go when out; TXG_SRC_DVMEM (22 s, 3, 20/h, 5 s). **Not wired**: the voice memories' player (app/vmem.c) is tx3's work; it has to hand its clip to `dv_send_mem_start`/`dv_send_mem_put` at 8 kHz. Lock: `DV_SEND_BENCH_MEM` 0; `dvtx unlock mem` | the VMEM page's DV key and the player's feed (tx3), then its bench check | DV | med |
| Hotspot | DIGITAL > HOTSPOT | reflector to the speaker, receive only | **stays receive-only (tx-dv)**: relaying reflector traffic on the air is remote or automatic control; the design note below says what it would need | DV | high |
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

## DV modes: settings, auto reply, memory send (branch tx-dv)

NOT BENCH-TESTED: nothing in this section has been on the air. Every
part is locked by a one-line switch at 0 until its check below passes.

| Lock (one line, 0) | File | Console unlock (USB only, not saved) | tx_guard source |
|---|---|---|---|
| `DV_TX_BENCH_DMR`, `_YSF`, `_P25`, `_NXDN`, `_M17` | src/modes/dv_tx.h | `dvtx unlock dmr` (ysf, p25, nxdn, m17) | the PTT's (MIC) |
| `DV_SEND_BENCH_REPLY` | src/app/dv_send.h | `dvtx unlock reply` | TXG_SRC_DVREPLY: 4 s, 3 tries without a touch, 10 an hour, 30 s apart |
| `DV_SEND_BENCH_MEM` | src/app/dv_send.h | `dvtx unlock mem` | TXG_SRC_DVMEM: 22 s, 3, 20 an hour, 5 s apart |

`dvtx` on the console lists each lock and, for each mode, what a PTT
sends now. `dvtx lock X` locks again from anywhere.

**D-STAR routing** (UR, RPT1, RPT2) was already settable before this
branch: MENU > CS and MENU > DR keep it (settings dv_ur, dv_r1, dv_r2;
app/dr.h), dstar_tx_start puts it in the header (dr_fields), and
menu_ui_tx_missing refuses a repeater route not chosen on DR or with an
input offset (dr_tx_block). Nothing new here; tools/test_tx_paths.py
checks it. The auto reply only replaces UR (the caller) in its own
transmission.

**The DV TX settings** (SET > DV Modes, the TX keys): the ranges are the
public specs' (docs/PROVENANCE.md): DMR IDs 1..16776415 (ETSI TS 102 361-2,
the IDs above are the "all" and special ones), colour code 0..15 (TS
102 361-1); YSF DG-ID 0..99 (Yaesu's DG-ID function), the destination's
10 characters (the CSD1 field); P25 NAC 0x000..0xFFF less 0xF7E and 0xF7F
(TIA-102.BAAA: receive-any and repeat-any, not for a transmitter), talkgroup
1..0xFFFF (0 is "no one"); NXDN RAN 0..63, group 1..65519 (NXDN TS 1-A,
the top ones reserved); M17 CAN 0..15, the destination 9 characters of
the base-40 alphabet (the M17 spec, the '#' specials not offered). Saved
bytes 412..451 of struct settings; a file from before reads them as 0,
which means the fixed values. Locked, every mode sends the fixed values
whatever is saved.

**The automatic reply: why it is allowed, and what holds it to that.**
47 CFR 97.109(b): with local control, the control operator is at the
control point. 97.109(d) automatic control is only for some stations
(repeaters, beacons, space, auxiliary, RTTY/data above 50 MHz in some
segments under 97.221); a D-STAR voice station answering a call is none
of those, so the reply may only be made while the operator is at the
radio and responsible for it (97.103, 97.105). So: (1) it is armed by a
touch on the panel (REPLY TX), never by the console, Wi-Fi or a saved
setting; (2) it is OFF at every start (not saved); (3) it turns OFF by
itself after 3 minutes without a touch (`DV_REPLY_IDLE_MS`), and when
Transmit goes OFF, the radio leaves DV, or the lock is set; (4) "AUTO
REPLY ON" shows at the top of every screen while it is ON; (5) it is an
automatic tx_guard source, so the watchdog's operator clock (TX_WATCHDOG.md)
holds it too, and its own limits (3 replies without a touch, 10 an hour,
30 s apart, 4 s each) bound it if the operator walks away inside the 3
minutes; (6) it answers only a call addressed to our call heard direct
(not through a repeater), not ourselves, not one older than 5 s, not the
same caller twice in 5 minutes, and waits until the frequency is quiet
(`call_rx_active`). The reply identifies: our call is MY in its header
(97.119). Only "ON" is built; VOICE and POSITION send nothing.

**The DV memory send**: the core (app/dv_send.c, tests/test_dv_send.c):
a key's touch starts it, up to 20 s, the clip goes into the D-STAR
encoder instead of the microphone (only while TXG_SRC_DVMEM is the keyed
source; a PTT is never touched), silence if the player falls behind, let
go when all of it is out, stopped by Transmit OFF or the radio leaving
DV. Not wired: the voice memories' player (app/vmem.c) belongs to the
voice-memory-send work (tx3). What it needs: on the VMEM page a "DV"
key calling `dv_send_mem_start(samples)` from the key's click, then the
clip resampled to 8 kHz through `dv_send_mem_put` (it takes what fits;
the ring is 2048 samples, 256 ms) from the radio task's play loop.

### Bench checks (tx-dv)

All with Bruce at the radio: dummy load rated for full power, an inline
wattmeter, the SDR on a sampler through about 50 dB of attenuation, a
second DV radio for each mode on the dummy load's leakage or a second
sampler port (it decodes; it never transmits), the USB console open
(`log`), Transmit ON, **Max TX Power 1 %**. Never an antenna. Note what
was read.

DV TX settings, per mode (`DV_TX_BENCH_<MODE>`), at 145.5 / 438.5 MHz
(simplex, within the band plan):

- [ ] Locked (no unlock), a value saved on SET > DV Modes: the lock line
      says "TX locked" and shows the fixed values; PTT: the second radio
      shows the fixed ones (DMR TG 91 CC 1; YSF to ALL, DG-ID 0; P25 NAC
      293 TG 1; NXDN RAN 1 group 1; M17 CAN 0 to ALL).
- [ ] `dvtx unlock MODE`: from Wi-Fi refused; from USB, the lock line
      turns amber with the saved values. PTT 3 s, on the second radio:
      DMR the TG and CC (and with a contact, a private call to it); YSF
      the destination and the DG-ID (a second radio on another DG-ID
      stays muted, on ours opens); P25 the NAC and TG (a radio on a
      different NAC stays muted); NXDN the RAN and group (another RAN
      muted); M17 the CAN and destination.
- [ ] The SDR (FM demodulated, deviation read): each mode's width and
      outer-symbol deviation the same locked and unlocked (only fields
      change, never the modulation), noted per mode; nothing new outside
      the channel.
- [ ] A refused entry (e.g. P25 NAC F7E, DMR TG 0, NXDN RAN 64): "not
      taken", the old value stays.
- [ ] `dvtx lock MODE`: the fixed values again on the next PTT.

D-STAR automatic reply (`DV_SEND_BENCH_REPLY`), 145.5 MHz simplex, DR
route simplex, SET > My Station N0CALL-type test call, Auto Reply ON on
the page:

- [ ] Transmit OFF, REPLY TX: "Not ON: transmit is off"; locked (no
      unlock): "TX locked"; `ui touch` on the key from the console with
      no hand on the panel for 3 s: "Not ON: no operator"; nothing keys.
- [ ] `dvtx unlock reply`, REPLY TX by hand: the key turns red, "AUTO
      REPLY ON" at the top of every screen (open other pages: still
      there).
- [ ] The second radio calls our call (UR = our call, RPT1 empty or
      DIRECT): about 1.5 s after its call ends we key for about 2 s; the
      second radio shows a call from us to it (its call in UR); the SDR
      GMSK 4.8 kbit/s, nothing new; the log "auto reply to ...".
- [ ] Called again by the same call within 5 min: no reply. A call to
      CQCQCQ, one through a repeater (RPT1 a repeater), a call heard
      while OFF: no reply.
- [ ] Three replies without touching the panel (three different test
      calls, more than 30 s apart): the fourth refused (the log "no
      reply ... touch the panel"); a touch: the next one answered.
- [ ] No touch for 3 minutes: the badge goes, the line says "OFF by
      itself: no operator"; Transmit OFF while ON: OFF at once; switching
      to FM: OFF.
- [ ] While the operator holds the PTT and a call to us ends: no reply
      on top of it; the PTT's transmission is the microphone's, its UR
      the route's.
- [ ] Power off and on: OFF, locked, whatever was set.

D-STAR DV memory send (`DV_SEND_BENCH_MEM`): only after the VMEM page's
DV key is wired (tx3). Then, 145.5 MHz simplex:

- [ ] Locked: refused; unlocked, a 5 s memory: keys about 6 s, the
      second radio plays the memory (not the room's sound: speak into the
      microphone while it sends, nothing of it heard), our header; ends
      by itself with the terminator.
- [ ] A 20 s memory: keys 21 s, no "TX cut"; Transmit OFF in the middle:
      off within 10 ms.

### Hotspot: a design note only (it stays receive-only)

DIGITAL > HOTSPOT plays reflector traffic to the speaker and transmits
nothing. Putting reflector traffic on the air would make the radio a
station relaying third parties without the operator keying each
transmission. What that would need before any code:

- **The control (97.109)**: either local control, the operator at the
  radio, which for a hotspot means attended operation like the auto
  reply's (armed by a touch, OFF after an idle time, a badge, never
  saved) and each relayed transmission limited by tx_guard; or remote
  control (97.109(c)): a control link the operator uses from elsewhere,
  which the radio would have to authenticate, and the operator would
  have to be able to turn the transmitter off through it (tx_guard's
  Transmit switch from the link), and 97.213(b) asks for transmissions
  limited to 3 minutes if the control link fails; or automatic control
  (97.109(d)), which a simplex voice gateway is generally not eligible
  for in the US unless it qualifies as a repeater (97.205) or auxiliary
  station (97.201), each with its own band segments (97.205(b): 29.5-29.7
  MHz and above 51 MHz, except 144.0-144.5, 145.5-145.8, 222.00-222.15,
  431-433 and 435-438 MHz; 97.201(b): above 222.15 MHz, except 431-433
  and 435-438 MHz) and identification. To be read again against the
  current 47 CFR Part 97 text before any of it is built.
- **Third-party traffic (97.115)**: relaying a reflector carries other
  stations' traffic, including possibly from countries without a
  third-party agreement; the gateway has to refuse callsigns it cannot
  check, and the control operator is responsible for every one.
- **Identification (97.119)**: our call at least every 10 minutes and at
  the end, in the D-STAR header's MY and, for a repeater, by voice or CW.
- **What the radio would need**: a tx_guard source for the gateway with
  a per-transmission cap and an hourly budget; the reflector's audio
  through the DV encoder like dv_send's memory (the frames re-headered
  with our call); a hang timer and collision handling (never key over a
  local signal: `call_rx_active`); a log of every relayed call; and a
  bench lock like the others. None of this is built.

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
