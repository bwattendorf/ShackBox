# Transmit status: every mode and page, what can carry it

Status 2026-12-18 (branch `tx-all`, from `int16` 04823fd). Read from the
source; **nothing here has been on the air**. Every transmission, whatever
carries it, goes through the same stack (docs/TX_WATCHDOG.md):
SET > Function > Transmit (OFF by default), Max TX Power (100 % by
default), tx_guard's band plan and region hold, the SWR trip (task and
interrupt), the time-out timer, each source's key-down and hourly
limits, and the heartbeat.

## The band plans (2026-12-20, branch `tx-region-plans`)

tx_guard holds every emission inside one plan (drivers/tx_guard.h has the
sources, docs/PROVENANCE.md how they were read). Each (but Japan's, whose
stock plan is not known) is the stock
IC-705's own plan for that region AND the law; host-tested edge by edge
(+-1 Hz) in tests/test_tx_guard.c. MHz, edges inclusive; 30 m to 10 m are
10.100-10.150, 14.000-14.350, 18.068-18.168, 21.000-21.450,
24.890-24.990, 28.000-29.700 in every plan.

| Plan | 160 m | 80 m | 40 m | 6 m | 2 m | 70 cm | Law |
|---|---|---|---|---|---|---|---|
| US (`us`) | 1.800-2.000 | 3.500-4.000 | 7.000-7.300 | 50-54 | 144-148 | 430-450 | 47 CFR 97.301/97.303 (eCFR 2026-12-01) |
| UK (`uk`) | 1.810-2.000 | 3.500-3.800 | 7.000-7.200 | 50-52 (and 4 m 70.0-70.5, locked) | 144-146 | 430-431, 432-440 | Ofcom OFW611 Table C (2024-02-21), stock plan 2 |
| EU, CEPT common (`eu`) | 1.810-1.850 | 3.500-3.800 | 7.000-7.200 | 50-52 | 144-146 | 430-440 | ERC Report 25 ECA table (Nov 2020), stock plans 0, 2 |
| Narrowest (`narrow`) | 1.810-1.825 | 3.500-3.540 | 7.000-7.100 | 50-52 | 144-146 | 430-431, 432-440 | US AND UK AND EU AND stock plan 4 |
| Japan (`jp`) | 1.800-1.875, 1.9075-1.9125 | six pieces 3.500-3.805 | 7.000-7.200 | 50-54 | 144-146 | 430-440 | MIC 告示第80号 (as amended 2025-07-17) |

60 m is only in Canada's plan (RBR-4; its other bands have the US plan's
edges) and locked there ("60 m: not bench-checked yet") until the bench check
of docs/TX_60M.md; every other plan refuses it. 4 m (70.000-70.500) is only in the UK
plan and locked there ("4 m: not bench-checked yet") until the bench
check of docs/TX_4M.md; until then the one way to key it, on any plan but
a J radio's, is the USB console's `tx bench4m on` (Transmit OFF to start
it, at most 1 %, the operator's own keying, never saved). An E radio starts on the plan its
destination code gives (app/radio_region.h): the US radio's code the US
plan, any other code the narrowest (European and UK codes are not known
yet). A J radio is held to Japan's. The operator may narrow from anywhere
(SET > Function > TX Band Plan, `tx region`); widening, or a sideways
change, only from the USB console with Transmit OFF; the choice is saved
(settings byte 313). Automatic control (97.221, the BBS's AUTO) is US law:
only in the US plan.

## The transmit paths int16 has

| Path | What it carries | How it is keyed | State |
|---|---|---|---|
| **MIC** | microphone (or BT headset) speech, SSB/AM/FM; SSB through the limiter, TBW, COMP and the ALC (docs/HF_TX_SSB.md) | PTT (PTT Lock off at every start since int16.1; Transmit OFF the master switch) | upstream + ShackBox, PC-tested; bench list in HF_TX_SSB.md |
| **FREQ** (the digital modes' modulator) | the ARM's *frequency*, 24 kHz, Q15 of 4000 Hz: one constant-envelope tone that moves. In USB/LSB it lands at dial + f (what USB with that audio tone makes); in FM it is the deviation | `radio_tx_digital` + the SHARC's 74 word; the voc task runs a `struct dv_mode`'s tx side | used only by gen_tx (FT8, FT4, JT65, WSPR, RTTY, FSK Hell, SSTV, Olivia, the APRS beacon); PC-tested only |
| **AUDIO** (source 4, the ARM's sound) | 48 kHz audio from the ARM in place of the microphone, any mode (SSB, AM, FM: the SHARC's 7B source) at a fixed data level, SSB through the limiter | 7B word = 4, sound on DCR_PLAY (`radio_tx_audio_source`, `radio_tx_audio_feed`) | on since 2026-12-25 (`TX_AUDIO_ARM_ENABLED` 1, Bruce); what is open of src/dsp/TX_AUDIO.md's B0-B11 still to do |
| **CW** | keyed CW, per element | `cw_key_send` (KEYER memories) | PC-tested; HF_TX.md |
| **DV** | DMR, D-STAR, YSF, P25, NXDN, M17 voice frames | PTT, the voc task's DV modes | upstream's, bench-tested by upstream at low power |
| **gen_tx** (new, this branch) | the one shared path for program-made signals: a mode gives FREQ samples or 12 kHz AUDIO; gen_tx keys, times and ends it | `gen_tx_arm` (an operator's touch) then `gen_tx_start` | this branch; see "The shared path" below |

FREQ cannot carry anything whose amplitude moves (PSK, on-off keyed
Hell, multi-tone, two-tone DTMF, OFDM/QAM); those need AUDIO. Anything
that is one tone at a time (FSK, MFSK, GFSK, SSTV, FM fax, FM Hell,
AFSK on FM as deviation) fits FREQ, and FREQ is the better carrier for
them: constant envelope, no limiter or ALC in the way, no linearity to
check.

## The FPGA of online updates 8 and 9 (fixed5), measured by datosg

2026-12-31, another IC-705, through 50 dB (1 %) and 70 dB (more power) of
attenuators into an Aaronia spectrum analyzer. "<" is an upper limit. These are
datosg's corrected harmonics; the first ones sent that day were too good.

| FM carrier, MHz | 1 %: 2nd / 3rd | 50 %: 2nd / 3rd | 100 %: 2nd / 3rd |
|---|---|---|---|
| 14.250 | -77 / < -90 dBc | -76 / < -82 dBc | -77 / -82 dBc |
| 29.600 | -71 / < -80 | not measured | not measured |
| 50.200 | < -78 / -74 | not measured | not measured |
| 145.500 | -64 / < -80 | -64 / -78 | -64 / -75 |
| 433.500 | -64 / -74 | -66 / -74 | -67 / -75 |

Power on the radio's own meter at 1 / 10 / 25 / 50 / 75 / 100 % (75 and 100 % on
13.5 V, the others on the battery); the level at the analyzer followed within
about 2.5 dB. SWR 1.0 to 1.1, no protection tripped:

| MHz | W |
|---|---|
| 14.250 | 0.29 / 1.19 / 2.66 / 5.11 / 7.69 / 9.24 |
| 145.500 | 0.25 / 1.09 / 2.51 / 4.97 / 7.42 / 8.40 |
| 433.500 | 0.27 / 1.04 / 2.49 / 4.91 / 7.38 / 9.59 |

On frequency on all five bands (about +0.35 ppm against the analyzer).

| SSB, 1500 Hz tone | Power | Opposite sideband | Carrier |
|---|---|---|---|
| 7.050 LSB | 1 % | -84 dBc | -62 dBc |
| 14.250 USB | 1 % | -76 | -63 |
| 14.250 USB | 50 % | -82 | -80 |
| 144.300 USB | 1 % | -82 | -67 |
| 144.300 USB | 50 % | -78 | -84 |
| 432.200 USB | 1 % | -85 | -68 |

Two lines about 28 kHz either side of the carrier, 53 to 63 dB down at every
power, are there with Icom's own firmware too (-54 / -51 dBc at 145.000).

**Not measured:** transmissions longer than 2 to 3 seconds, SSB above 50 %, 10 m
and 6 m above 1 %, two tones, the digital modes on this FPGA.

## Every mode and page whose transmit is missing or locked

Risk: **low** one tone at a time on an existing path, short; **med** a new
path or long key-down; **high** automatic or unattended operation, or a
path whose spectrum depends on unchecked linearity.

| Mode | Page | What exists | What's missing | Path | Risk |
|---|---|---|---|---|---|
| FT8 | DIGITAL > FT8 | sequencer (ft8q), modulator, slot timing (ft8_tx.c), TXG_SRC_FT8's limits | **moved onto gen_tx here** (keys only by `gen_tx_start`; CQ/answer arm it; new refusals: radio not ready, LSB/FM, anything else on the air; with no UTC time (no GPS fix) CQ and REPLY are refused at once with "FT8: no UTC time: the GPS on", on the TX line too, in FT8, FT4 and JT65, #109 A5). Bench check left. Lock: `GEN_TX_BENCH_FT8` 0; `ft8 unlock` (USB console) for the bench | FREQ (USB) via gen_tx | low |
| FT4 | FT8 page, its FT4 mode (the key under RETURN) | receive; library transmitter `sbx_ft4_tx_*` (FREQ: 4-GFSK, 105 symbols of 48 ms, 5.04 s, tones 20.833 Hz apart); FT8's sequencer (the same 77-bit texts) | **built here (branch tx3b)**: CQ and REPLY in FT4 as in FT8, on 7.5 s cycles (our turn every other one, keyed 0.4 s in, skipped if later than 1 s); decoded at 5.8 s while a contact is on; a line heard in FT8 is not answered in FT4 (nor the reverse), switching the mode stops the contact. Its own lock `GEN_TX_BENCH_FT4` 0 (console `gen_tx unlock ft4`), its own limits TXG_SRC_FT4 (8 s, 5 tries, 60/h, 7 s gap; asks 7 s). Bench check left | FREQ (USB) via gen_tx | low |
| WSPR | DIGITAL > WSPR | receive; library transmitter `sbx_wspr_*` (FREQ); TXG_SRC_WSPR's rules (120 s, no try limit, 6/h, 230 s gap) | **built here**: the page's TX key (one transmission at the next even minute per press; again: stop), call/grid from settings (GPS grid first), dBm from Max TX Power, UTC from the FT8 clock, 116 s key-down (radio.c's 30 s cap lifted for WSPR only, `tx_guard_ask_max`). Bench check left. Locked by `GEN_TX_BENCH_WSPR` 0 | FREQ (USB) via gen_tx | low |
| MarsChat beacon | WSPR page, MARS view (receive) | receive; library beacon frames as WSPR symbols (`sbx_marschat_beacon_start/next` into `sbx_wspr_set_symbols`, c3d72402; header in src/include) | **not wired (branch tx3b), documented**: the MARS view has no text entry or send key; a beacon is several frames, one per 2-minute WSPR slot, so it needs a press that starts a run (each frame a WSPR transmission: TXG_SRC_WSPR's 230 s gap means every other slot, the run several minutes long, which is unattended-looking and wants its own source and tries), a CW callsign ID after the frames (97.119: the frames do not carry the call in the clear), and a bench check of a frame decoded by a second MarsChat receiver. Then WSPR's path (FREQ via gen_tx) | FREQ (USB) | low-med |
| PSK31 / PSK63 | DIGITAL > PSK | receive; library transmitter `sbx_psk_tx_*` (audio, any rate) | **built here**: the page's TX key opens a line (48 at most); OK sends it in the page's mode at its carrier; TXG_SRC_PSK (31 s, 5, 30/h). On gen_tx's AUDIO carrier, so refused until `TX_AUDIO_ARM_ENABLED` is 1, then locked by `GEN_TX_BENCH_PSK` 0 | AUDIO (USB, LSB) via gen_tx | med (IMD: needs B6 two-tone) |
| RTTY | DIGITAL > RTTY | FSK on FREQ, TX line, TXG_SRC_RTTY | **moved onto gen_tx here** (its own keying gone: an ask radio.c had not taken was left standing and could key the microphone later; stock's DSP was not refused). One line per OK, armed by the touch. Bench check left (docs/HF_TX_RTTY.md). Lock: `GEN_TX_BENCH_RTTY` 0 | FREQ (USB, LSB) via gen_tx | low |
| CW memories | CW > CW MEM | keyed per element | bench check only (docs/HF_TX.md) | CW | low |
| Feld Hell | DIGITAL > HELL | receive; library `sbx_hell_tx_*` (audio, on-off keyed) | page key; AUDIO carrier | AUDIO | med |
| FSK Hell (the library's "FM Hell") | DIGITAL > HELL, TX key | library `sbx_fmhell_tx_*` (FREQ); TXG_SRC_HELL (31 s, 5, 30/h, 3 s) | **built here**: the HELL page's TX key opens a line (48 at most, ~19 s); OK sends it as IZ8BLY FSK-Hell on the page's pair (FSK: ink on the tone, blank 245 Hz above; FSK-R: blank 245 Hz below), USB or LSB, HF; Feld refused (AUDIO). Bench check left. Lock: `GEN_TX_BENCH_FSKHELL` 0 | FREQ (USB, LSB) via gen_tx | low |
| SSTV send (Robot 36/72, Martin M1/M2, Scottie S1/S2, PD90) | DIGITAL > SSTV, SEND | receive; library encoder with frequency output (`sbx_sstv_tx_read_freq`, shackbox-modes c3d72402) | **built here (branch tx3b)**: SEND sends the page's picture (received, or a saved one from the card's SSTV folder shown by VIEW): the first press picks the mode (MULTI), the second sends one picture in USB at dial + 1100..2300 Hz; a press while sending, or closing the page, stops it. The picture is lent by the receiver (not written, cleared or freed while sent). Modes up to 2 minutes only (Martin M1 115 s the longest; PD120 and longer are over automatic transmit's 2-minute cap). Own lock `GEN_TX_BENCH_SSTV` 0 (`gen_tx unlock sstv`), own limits TXG_SRC_SSTV (120 s, 5 tries, 8/h, 240 s gap; asks 118 s, radio.c's cap lifted for it as for WSPR). Bench check left (the PA's duty cycle at 1 %: B10) | FREQ (USB) via gen_tx | med |
| WEFAX transmit | none | library `sbx_wefax_tx_*` | **not planned (Bruce, 2026-12-18): WEFAX stays receive only** | — | — |
| Olivia | DIGITAL > OLIVIA (branch tx3c-olivia only) | receive `sbx_olivia_rx_*` (the receivers' work area as SBX_RXMODE_OLIVIA, 12 kHz, in the ft8 task); send `sbx_olivia_tx_*` with its frequency output `sbx_olivia_tx_freq` (24 kHz, the band's top at most 3900 Hz): our own constant-envelope waveform (one tone at a time, gliding between them), read by our receiver only, NOT checked against any other Olivia program; library 8bb0840a (the receiver in the work area, the transmitter its own 396-byte static) | **built on branch tx3c-olivia, held for RAM**: the page (MODE 8/250, 8/500, 16/500, 32/1000, 4/250, 16/1000; CENTRE, MULTI 10 Hz a step; CLEAR; a typed TX line of 48; STOP), USB only, HF only, the band inside 300..2700 Hz or refused with a note; STOP, closing the page and Transmit OFF end a line at once. Its own lock `GEN_TX_BENCH_OLIVIA` 0, its own limits TXG_SRC_OLIVIA (41 s, 5 tries, 30/h, 3 s gap; asks 40 s, over radio.c's 30 s by tx_guard_ask_max). On top of JT65 it leaves 20,360 bytes free (measured, ARM link), under the 32,768 floor: Olivia costs 17.1 kB (the library's receiver and transmitter code about 10 kB, the page, its text and strings the rest). Without JT65 it would leave about 42 kB (estimated from the two measurements). Waits for Bruce's choice (Olivia or JT65 first) or room made elsewhere; then the bench check | FREQ (USB) via gen_tx | low |
| JS8 | DIGITAL > JS8 starts the card app JS8.BIN (apps/js8) | receive `sbx_js8_*` (ported from JS8Core, MIT) in the app's free RAM; send: frames `sbx_js8_frames`, tones `sbx_js8_tones`, as the FREQ carrier (app/js8_tx.c) | **built here, NOT bench-tested**: TX opens a line (40 at most), sent a frame a slot from the slot's start on GPS UTC, USB only, HF only, the signal inside 300..2700 Hz; STOP, EXIT and Transmit OFF end it. Its own lock `GEN_TX_BENCH_JS8` 0, its own limits TXG_SRC_JS8 (27 s, 5 tries, 60/h, 3 s gap; asks 27 s). Host test tests/test_js8_tx.c: our receiver reads each frame back from the carrier values. The keying delay into the slot is not measured | FREQ (USB) via gen_tx | low |
| JT65 | FT8 page, its JT65 mode (the key under RETURN: FT8, FT4, JT65) | receive (`sbx_jt65_*`, the receivers' work area as SBX_RXMODE_JT65, 52 s of each minute at 12 kHz, 200..2700 Hz); library transmitter `sbx_jt65_tx_*` (FREQ: JT65A, 126 symbols of 4096/11025 s, 46.8 s from 1 s into the minute, sync at the offset, data 2..65 steps of 2.69 Hz above); FT8's sequencer, its texts made JT65's (reports clamped to -01..-30, RR73 sent as RRR) and checked with `sbx_jt65_check` | **built here (branch tx3c)**: CQ and REPLY in JT65 as in FT8, on UTC minutes (our turn every other one, keyed 0.9 s in, skipped if later than 2 s); a line heard in FT8 or FT4 is not answered in JT65 (nor the reverse); a text JT65 cannot carry (a non-standard call such as N0CALL) ends the contact unkeyed. Its own lock `GEN_TX_BENCH_JT65` 0 (console `gen_tx unlock jt65`), its own limits TXG_SRC_JT65 (51 s, 5 tries, 30/h, 115 s gap; asks 50 s, over radio.c's 30 s by tx_guard_ask_max). TUNE's JT65 dials are from memory (docs/PROVENANCE.md). Free RAM with it: 37,464 bytes (59,240 before JT65, lib 8bb0840a). Bench check left | FREQ (USB) via gen_tx | low |
| JT9 | DIGITAL > JT9 starts the card app JT9.BIN (apps/weak) | receive `sbx_jt9_*` in the app's own RAM; library transmitter `sbx_jt9_tx_*` (FREQ: 85 symbols of 0.576 s, 48.96 s, the sync tone at the offset, data 1..8 steps of 1.736 Hz above); the 72-bit texts checked by `sbx_jt65_check`: read back as shown, or not sent | **built here, LOCKED, NOT bench-tested** (apps/weak/jt9_tx.c, jt9_msg.c): TX sends the one message on the TX line (CQ, answer, report, R and report, RRR, 73, or 13 characters typed), one transmission a press, in the next minute the other station does not send in, never two minutes running, keyed 0.9 s into it (skipped if later than 1.4 s); USB only, the signal inside 1000..2700 Hz, the UTC the GPS's or a fresh PC's. STOP, the microphone's PTT, EXIT, Transmit OFF, the lock, and while it waits the dial, the mode or the time lost, end it. Refused on 630 m (docs/TX_630M.md has a proposal). Its lock `GEN_TX_BENCH_JT9` is 0 **in the release too**, the only one; its own limits TXG_SRC_JT9 (53 s, 5 tries, 30/h, 115 s gap; asks 52 s, over radio.c's 30 s by tx_guard_ask_max). Host test tests/test_jt9_tx.c: our receiver reads each message back. The keying delay is not measured | FREQ (USB) via gen_tx | low |
| APRS beacon (one per press) | PACKET > APRS, BEACON key | library AFSK modulator (`sbx_aprs_*`: Bell 202 as FM deviation, AX.25 UI frame); TXG_SRC_BEACON (5 s, 10, 30/h, 60 s gap) | **built here**: BEACON sends one position beacon (call from `ft8 call`, SSID -7 unless given, path WIDE1-1,WIDE2-1, GPS position, symbol `/[`, comment ShackBox), FM only, 3 kHz deviation, 4 s at most (~1 s); never again by itself. test_tx_paths' receive-only check of the page changed on purpose (BEACON only). Bench check left. Lock: `GEN_TX_BENCH_APRS` 0 | FREQ (FM) via gen_tx | med |
| APRS timed beacon | PACKET > APRS, TIMER key (STOP while it runs) | the one-press beacon's frame and modulator; app/aprs_timer.c (the clock); TXG_SRC_TBEACON (5 s, no try limit, 12/h, 290 s gap) | **built here** (tx-bbs): N minutes typed (5..60) start it with a touch; the beacon at once, then every N minutes; stopped for good by TIMER, the page closed, Transmit OFF, the dial or mode moved, another mode armed, a beacon refused or cut (its limits, or the automatic-transmit watchdog: no touch for Auto TX minutes, 10 by default, 60 at most), or no beacon possible for 30 s. Bench check left. Lock: `GEN_TX_BENCH_TBEACON` 0 | FREQ (FM) via gen_tx | med-high (automatic) |
| APRS SmartBeaconing | none | library smartbeacon | speed/turn-driven beacons; its own source and bench check | FREQ (FM) via gen_tx | med-high (automatic) |
| APRS digipeater | none | library `digi` (off, band-locked) | everything in the firmware; unattended (97.221) | FREQ (FM) | high |
| Packet terminal / BBS | PACKET > BBS: AUTO switch, TERM view (CONN, SEND, BYE) | **built here** (tx-bbs): the library's AX.25 link (`sbx_ax25_*`, already linked with the APRS modem) run in the aprs task (app/pkt_link.c), frames out on gen_tx's FREQ carrier in FM (the beacon's AFSK, 3 kHz), in from the BBS's monitor; channel access (app/pkt_csma.c: squelch/frame DCD, p 64/256, 100 ms slots, TXDELAY 300 ms); AUTO answers by itself only 6 m and up inside tx_guard's 97.221 segments (tx_guard_auto_digital), OFF at every start, its own limits (app/pkt_auto.c: 4 connections/h, 60 s rest, 10 min a connection, 2 min idle, 60 s keyed/h, 128-byte frames, window 2); the commands L/R/S/K/B/H on the card's mailbox (app/bbs_cmd.c); the operator's own (attended) connection anywhere the band plan allows. TXG_SRC_BBS (10 s, 5, 30/h or 120/h under AUTO, 3 s) and the watchdog hold both. Bench check left (docs/BBS.md). Lock: `GEN_TX_BENCH_BBS` 0 | FREQ (FM) via gen_tx | high |
| DTMF send | TOOLS > DTMF ("SEND: TX locked") | detector | two tones at once: AUDIO in FM (a tone generator), or the SHARC's own | AUDIO (FM) | low-med |
| Voice memory SEND | RADIO > VOICE MEM | record, play to the speaker | AUDIO carrier (speech, through COMP-free data level) | AUDIO | med |
| ARDOP | PACKET > ARDOP, and WINLINK's ARDOP route | library modem and ARQ (`sbx_ardop_*`, audio) | built (phase 3 below); `GEN_TX_BENCH_ARDOP` 1 since 2026-12-25; bench checks open; 4/8PSK, 16QAM need linearity | AUDIO | high |
| VARA | none (receive-only monitor) | receive monitor only | not planned (closed protocol) | — | — |
| DV modes (DMR, P25, YSF, NXDN, M17) TX settings | SET > DV Modes (TX keys, lock line) | **built here (tx-dv)**: DMR talkgroup, private-call contact, colour code; YSF DG-ID and destination; P25 NAC and talkgroup; NXDN RAN and group; M17 CAN and destination; saved (settings 424..463; 412..451 on the branch), checked against each spec's ranges (modes/dv_tx.h). Each mode sends them once its bench lock is off, otherwise the fixed values (TG 91 CC 1; YSF to ALL; NAC 293 TG 1; RAN 1 group 1; CAN 0 to ALL). Bench check left. Locks: `DV_TX_BENCH_{DMR,YSF,P25,NXDN,M17}` 0; `dvtx unlock MODE` (USB console) | bench checks below | DV (PTT) | med |
| D-STAR DV picture | MENU > DV > PICTURE | receives them (app/dvpic.c: the parts put together, kept as DVPnnnnn.JPG; the raw data kept too) | **built here** (app/dv_send.c `dv_send_pic_start`): any baseline JPEG on the card made 160, 320 or 640 wide at 25, 50 or 75 %, sent with fast data as an ID-52 does with TX ALL (app/dvpic.h, app/picfile.h); 115 s a transmission, a longer one's rest by another touch; the PTT held meanwhile: voice with it, the picture as simple data (its blocks cut as in the ID-52's recordings), up to 180 s; TXG_SRC_DVPIC (120 s, 5, 60/h, no gap: a touch each). On the PC our own receiver reads it back whole (test_dstar_pic) and the packets are the ID-52's byte for byte (test_dvpic). **2026-12-31, 145 MHz, 1 % into the attenuator and tinySA, a bench build:** a whole picture 29.5 s, 7.0 kHz wide at -26 dB, SWR 1.0, off by itself; STOP at once; Transmit OFF within 0.2 s; refused with Transmit OFF. Not checked yet: with voice (the PTT held), and read by a second D-STAR receiver. Lock: `DV_SEND_BENCH_PIC` 0; `dvtx unlock pic` | its bench check (dummy load, lowest power, a stock radio receiving) | DV | med |
| D-STAR automatic reply | MENU > DV > DV A-RPLY (REPLY TX key, badge) | **built here (tx-dv)** (app/dv_send.c): "ON" only (our call to the caller, ~1 s of silence), armed for this session by its key, never with Transmit OFF; TXG_SRC_DVREPLY (4 s, 10/h, 30 s gap). Bench check left. Lock: `DV_SEND_BENCH_REPLY` 0; `dvtx unlock reply`. VOICE and POSITION are not built | bench checks below | DV | high (automatic, attended only) |
| D-STAR position (D-PRS) | SET > DV My Station > Send Position | **built here (2026-12-29, #170)** (app/dprs_tx.c, modes/dprs.c dprs_make, modes/dstar_core.c dstar_tx_slow_text): our GPS place in the slow data of a D-STAR transmission the operator makes; it keys nothing. OFF by default, no fix no position, never in a hotspot key-up. PC-tested: sent by our transmitter, read by our receiver. Lock: `DPRS_TX_BENCHED` 0; `dprs unlock` (USB) | 1 % into the dummy load, a second D-STAR receiver shows call and place, the TX message still shown, voice clean. **2026-12-31, 1 % into the attenuator and tinySA:** the signal alone passed: 14.5 s, 7.0 kHz wide at -26 dB, SWR 1.0; what is in it was not read | DV | low |
| D-STAR DV memory send | RADIO > VOICE MEM, SEND in D-STAR | **core built here (tx-dv)** (app/dv_send.c): start by a touch, up to 20 s, the clip in place of the microphone into the AMBE encoder, let go when out; TXG_SRC_DVMEM (22 s, 3, 20/h, 5 s). **Wired 2026-12-30**: VOICE MEM's SEND (app/vmem_send.c) hands the clip to `dv_send_mem_start`/`dv_send_mem_put` at 8 kHz. Switch: `DV_SEND_BENCH_MEM` 1; `dvtx unlock mem` | its bench check (docs/BENCH_TX_DAY.md) | DV | med |
| Hotspot | DV > DV GW | reflector to the speaker, receive only | **stays receive-only (tx-dv)**: relaying reflector traffic on the air is remote or automatic control; the design note below says what it would need | DV | high |
| Satellite | FIELD > SAT | receive, Doppler-tuned downlink | uplink with Doppler; half duplex only on this radio | MIC/FREQ | med |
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
   slots tx_guard's FT8 watchdog holds). Arming one mode disarms every
   other (the BBS's AUTO, the timed APRS beacon), so a page first asks
   `gen_tx_check(m, hz, mode)` (#109 A4): the same refusals as arming
   and the start below, in their order, with nothing armed, disarmed or
   asked; only if it says OK does the page arm. So a PSK line refused for
   the sound compiled off, a WSPR press with no call or no GPS time, or
   an FT8 CQ in LSB leaves the BBS or the beacon armed. PSK, WSPR,
   FT8/FT4/JT65, Feld Hell, FSK Hell, Olivia, RTTY, SSTV and DTMF do
   this.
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
#define GEN_TX_BENCH_JS8     0
#define GEN_TX_BENCH_JT9     0   /* still 0 in the release: no bench check yet */
```

The console names for `gen_tx unlock` are `ft8`, `wspr`, `psk`, `rtty`,
`fskhell`, `aprs`, `sweep`, `bbs`, `tbeacon`, `ft4`, `sstv`, `jt65`,
`olivia`, `js8` (JS8.BIN's own console) and `jt9` (JT9.BIN's own). (`ft8 unlock` unlocks FT8 only.) The antenna sweep's bench
checks are in docs/ANTENNA_SWEEP.md (a dummy load, a known mismatch, then
an antenna in a ham band); it is the one path allowed above Max TX Power
(5 % at most), so its first check is the wattmeter.

## Bench checks before any of these switches is set to 1

The web page's PTT (`GEN_TX_BENCH_WEBPTT`, `gen_tx unlock webptt`) has
its own list in docs/WEB_PTT.md ("Bench check before GEN_TX_BENCH_WEBPTT
goes to 1"): locked first, then the refusals, the 1 s unkey on a lost
page or network, the radio's own PTT and keys cancelling it, the 30 s
limit, the WEB PTT bubble, power at 1 %, and deviation and spectrum
against the radio's own PTT.

FreeDV transmit (VA3BPF's #71, `GEN_TX_BENCH_FDV`, `gen_tx unlock
freedv`, USB console only, not saved): while locked tx_guard refuses
every keying in FreeDV (TXG_LOCKED), the PTTs included, and radio.c cuts
a transmission in FreeDV once it is locked again. Bench check before it
goes to 1: refused while locked and while Transmit is OFF; then 700D,
700E and 1600 each at 1 % into the dummy load, a second FreeDV decoder
(the SDR through the attenuator, or a PC running FreeDV) decoding the
call and speech, the spectrum no wider than USB's 3 kHz, the 1 % cap
held; release PTT ends it within a frame.

All with Bruce at the radio: 50-ohm dummy load rated for full power, an
inline wattmeter, an SDR on a sampler through about 50 dB of attenuation,
the USB console open (`log`), SET > Function > Transmit ON, **Max TX Power
1 %**. Never an antenna. Each line is one check; note what was read.

General, for the gen_tx path (once, before any mode):

- [ ] WSPR's repeat (#234, `WSPR_TX_EVERY_BENCHED`, locked at 0), a bench
      build, a dummy load, 1 %, someone at the radio: 10 min for an hour (7
      starts, each on its minute); TX stops it while waiting and while
      sending; Transmit OFF, the page closed and the dial each end it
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
      (15 s) later; CQ goes on until STOP (since 2026-12-27; it was 5 CQs) and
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

JT9 (`GEN_TX_BENCH_JT9`, JT9.BIN), 20 m (BAND: 14.078 MHz USB), dummy load,
RF POWER 1 %, the UTC from the GPS, a standard call, JT9.BIN's USB console.
NONE OF IT DONE:

- [ ] Still locked: TX says "JT9 TX: locked (bench check first): receive
      only"; nothing keys. Then `gen_tx unlock jt9`.
- [ ] Receive first: a second station (or a second radio sending JT9 on the
      dummy load's sampler) is listed; note when: the decode starts at
      second 53, and an answer needs it done by second 60.9.
- [ ] CQ: keyed about 0.9 s into a UTC minute, off by itself about 49 s
      later, no "TX cut", "JT9: sent", and NOT again in the minutes after it.
      Note the time from the key-up's start to RF (the keying delay).
- [ ] The SDR: one constant-amplitude tone; the sync tone at dial + offset
      (default 1500 Hz), the data tones up to 13.9 Hz above it; no carrier at
      the dial; nothing else above the noise more than 50 dB down.
- [ ] The power and the PA over 49 s at 1 %: steady, not warm.
- [ ] A second receiver running another JT9 decoder reads "CQ CALL GRID",
      with DT within +-1 s. Our receiver alone has read it so far.
- [ ] Each of these ends it at once, RF off: STOP, the microphone's PTT,
      EXIT on the screen, the EXIT key, Transmit OFF. None sends the
      microphone.
- [ ] The dial moved while TX waits: "stopped: the dial or the mode changed".
- [ ] A station tapped, TX: the answer goes in the minutes it does not send
      in, and the contact runs to RRR/73 with a press each.
- [ ] LSB: "JT9 TX: USB only". 474.2 kHz: "not on 630 m: receive only there".
- [ ] SET > Function > TOT at 1 minute does not cut it (49 s).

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
- [ ] With no touch a 5-minute timer goes on at 12 an hour until STOP or
      Transmit OFF (test_aprs_tx timed_guard).
- [ ] TIMER, 5, ENT: a beacon at once; the key shows STOP (amber); the
      status line "APRS timer: every 5 min, next 4:5x, 1 sent". The next
      beacons 5 minutes apart (watch 3), each decoded, deviation 2.5-3.5
      kHz as above.
- [ ] TIMER, 2, ENT: held to 5 minutes. TIMER, 99: 60.
- [ ] Each stops it for good (TIMER shows TIMER again, nothing keys for
      the next 10 minutes): STOP; closing the page; Transmit OFF; one
      step of the dial; the mode to USB; BEACON pressed (another arming).
- [ ] Transmit OFF during a beacon: off at once, the timer stopped.
- [ ] Restart: the timer is not running (it is never saved).

For every FREQ mode above, watch the SDR for the end: the last samples
out, the modulator idles at 0 Hz (the carrier at the dial in USB/LSB,
unmodulated carrier in FM) until gen_tx lets go of the transmitter (at
most a poll or two, ~10-20 ms). Note it if it is longer or visible as a
click.
## DV modes: settings, auto reply, memory send (branch tx-dv)

NOT BENCH-TESTED: nothing in this section has been on the air. Every
part is locked by a one-line switch at 0 until its check below passes.

| Lock (one line, 0) | File | Console unlock (USB only, not saved) | tx_guard source |
|---|---|---|---|
| `DV_TX_BENCH_DMR`, `_YSF`, `_P25`, `_NXDN`, `_M17` | src/modes/dv_tx.h | `dvtx unlock dmr` (ysf, p25, nxdn, m17) | the PTT's (MIC) |
| `DV_SEND_BENCH_REPLY` | src/app/dv_send.h | `dvtx unlock reply` | TXG_SRC_DVREPLY: 4 s, 10 an hour, 30 s apart |
| `DV_SEND_BENCH_MEM` | src/app/dv_send.h | `dvtx unlock mem` | TXG_SRC_DVMEM: 22 s, 20 an hour, 5 s apart |
| `DMR_RPT_TX_BENCHED` | src/modes/dmr_rptx.h | `dmrrpt unlock` | the PTT's (MIC, BT): DMR on a repeater channel, our time slot alone (DMR_REPEATER.md) |
| `DR_DUP_TX_BENCHED` | src/app/dr.h | `dvtx unlock rpt` | the PTT's (MIC, BT): D-STAR through a repeater with an input offset (DR.md) |
| `DPRS_TX_BENCHED` | src/app/dprs_tx.h | `dprs unlock` | none of its own: our position in the slow data of an over |
| `ISB_TX_BENCHED` | src/drivers/ssb_rx.h | `isb unlock` | none of its own: the voice sources in LSB and USB with ISB chosen (DSB_ISB.md) |
| `KIT_UPLINK_BENCHED` | src/apps/kit/kit_uplink.h | `uplink unlock` (in SAT, 1 %) | none of its own: the PTT's, to a satellite's uplink (SAT_UPLINK.md) |

`dvtx` on the console lists each lock and, for each mode, what a PTT
sends now. `dvtx lock X` locks again from anywhere.

**D-STAR routing** (UR, RPT1, RPT2) was already settable before this
branch: MENU > DV > CS and MENU > DV > DR keep it (settings dv_ur, dv_r1, dv_r2;
app/dr.h), dstar_tx_start puts it in the header (dr_fields), and
menu_ui_tx_missing refuses a repeater route not chosen on DR, one whose
input is not where this key-up would transmit, and, while
`DR_DUP_TX_BENCHED` is 0, one with an input offset (dr_tx_block); tools/test_tx_paths.py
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
bytes 424..463 of struct settings (412..451 on the branch); a file from before reads them as 0,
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
itself when
Transmit goes OFF, the radio leaves DV, or the lock is set; (4) "AUTO
REPLY ON" shows at the top of every screen while it is ON; (5) it is an
automatic tx_guard source, held to 10 an hour, 30 s apart, 4 s each (since
2026-12-29 no touch is asked for while it is ON: the operator turns it OFF
when leaving the radio); (6) it answers only a call addressed to our call heard direct
(not through a repeater), not ourselves, not one older than 5 s, not the
same caller twice in 5 minutes, and waits until the frequency is quiet
(`call_rx_active`). The reply identifies: our call is MY in its header
(97.119). Only "ON" is built; VOICE and POSITION send nothing.

**The DV memory send**: the core (app/dv_send.c, tests/test_dv_send.c):
a key's touch starts it, up to 20 s, the clip goes into the D-STAR
encoder instead of the microphone (only while TXG_SRC_DVMEM is the keyed
source; a PTT is never touched), silence if the player falls behind, let
go when all of it is out, stopped by Transmit OFF or the radio leaving
DV. Wired 2026-12-30: VOICE
MEM's SEND key in D-STAR (app/vmem_send.c).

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
- [ ] Transmit OFF while ON: OFF at once; switching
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

DV > DV GW plays reflector traffic to the speaker and transmits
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
  tx3c (receive and send, 21.8 kB of RAM); JT9 is a card app, JT9.BIN
  (its row), so it takes none of APP.BIN's.
- **Packet/BBS**: built (tx-bbs); the bench check against a second TNC
  (docs/BBS.md) is left.
- **Antenna sweep**: the `antenna` crate's sweep stops at its trip;
  Bruce's rule is "over 5:1: unkey, mark the step, go on". A
  mark-and-continue mode, or a summary of readings given to it, would let
  the firmware use the crate instead of its own plan and summary
  (docs/ANTENNA_SWEEP.md, "Open").

## Later phases (separate tasks)

Feld Hell (AUDIO), APRS SmartBeaconing, DTMF, voice memory SEND, ARDOP,
Olivia (RAM first, see its row), the DV-mode items, the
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
SSTV and WEFAX (library frequency output first), Feld Hell, FM Hell,
APRS beacon and packet AFSK (FM deviation on the bench), DTMF, voice
memory SEND, ARDOP, JT65/JT9, Olivia, the DV-mode items, the satellite
uplink, the antenna sweep. FT4 needs its library modulator first.

## Transmit phase 3 (branch tx3): Feld Hell, DTMF, voice memory SEND, ARDOP, satellite

This section supersedes the Feld Hell, DTMF send, Voice memory SEND,
ARDOP and Satellite rows of the table above (kept as they were so the
branches merge; fold this in when they do). **The Lock column is how they
were built.** Since 2026-12-25 every `GEN_TX_BENCH_*` in app/gen_tx.h is 1
and `TX_AUDIO_ARM_ENABLED` is 1 (Bruce, for the release candidates): these
modes key with Transmit ON, and the USB console's `gen_tx lock NAME` shuts
one until a restart. The bench checks below are still to be done where a
box is open. (Corrected 2027-01-02, #300: this page still said locked. The
satellite uplink has its own lock, docs/SAT_UPLINK.md.)

| Mode | Page | Built (PC-tested only) | Path | Source and limits | Lock | Left |
|---|---|---|---|---|---|---|
| Feld Hell | DIGITAL > HELL, FELD mode: TX | `app/feld_tx.c`: a typed line (48) from the library's transmitter (`sbx_hell_tx_*`, 24 kHz averaged to 12 kHz), USB/LSB, the page's tone; tests/test_feld_tx.c | AUDIO via gen_tx | TXG_SRC_FELD: 31 s, 5, 30/h, 3 s; asks 30 s | `GEN_TX_BENCH_FELD` 0, and TX_AUDIO's B0-B11 | bench check |
| DTMF send | TOOLS > DTMF: SEND | `app/dtmf_tx.c`: Q.23 tone pairs made as FM deviation (3 kHz peak, 2 dB twist, 5 ms edges, 300 ms lead), FM only, the page's speed; optional CTCSS (0.5 kHz) in the code, not yet on the page; tests/test_dtmf_tx.c | FREQ (FM) via gen_tx: no AUDIO gate | TXG_SRC_DTMF: 27 s, 5, 30/h, 3 s; asks 26 s | `GEN_TX_BENCH_DTMF` 0 | bench check; a CTCSS choice on the page |
| Voice memory SEND | RADIO > VOICE MEM: MIC records, SEND sends | `app/vmem_send.c` and vmem.c's VM_SEND: the clip read and checked, raised to a fixed peak, 8 kHz to 12 kHz, USB/LSB/AM/FM; **only clips recorded from the microphone** (MIC: the DSP's probe of the transmit source, `radio_src_stream`, 48 kHz to 8 kHz; header byte 7 `M`, CRC made again); clips of the receive audio refused at the key and again when read (47 CFR 97.113); tests/test_vmem_send.c, test_vmem.c | AUDIO via gen_tx | TXG_SRC_VMEM: 23 s, 5, 60/h, 3 s; asks 22 s | `GEN_TX_BENCH_VMEM` 0, and TX_AUDIO's B0-B11 | bench checks (below): the microphone's ADC live while receiving, then SEND |
| ARDOP | PACKET > ARDOP: CALL, BW, CONNECT/DISC, STOP | `app/ardop.c` (the session in a task of its own: receive feed at 12 kHz, events, the operator's CONNECT only, never answering: listen off), `app/ardop_tx.c` (frames through a 0.5 s ring onto gen_tx), `app/ardop_id.c` (the CW ID, 97.119), `app/ardop_ui.c`, in the card apps ARDOP.BIN and WINLINK.BIN (apps/pages.mk); tests/test_ardop.c, test_ardop_tx.c, test_ardop_id.c | AUDIO via gen_tx (USB/LSB) | TXG_SRC_ARDOP: 9 s, 10, 60/h, 1 s; **240/h in the operator's session**; asks 8 s | `GEN_TX_BENCH_ARDOP` **1** since 2026-12-25 (Bruce); TX_AUDIO's B6 (linearity, for 4/8PSK and 16QAM) is open | bench checks (below), then docs/ARDOP_FIRST_CONTACT.md; a host interface for Winlink programs |
| PC sound (VARA and the like) | PACKET > PC TX: TX | `app/usb_tx.c`: the PC's sound through the radio's USB sound card (SHARC source 3) on gen_tx's new PC carrier (nothing fed by the ARM); one touch, one transmission, USB/LSB; ends when the PC goes quiet, at full scale, or with no level to watch (the DSP's probe); `app/usb_tx_ui.c`; tests/test_usb_tx.c | PC via gen_tx (source 3, chosen behind the same compile switch as AUDIO) | TXG_SRC_USBAUDIO: 31 s, 5, 60/h, 1 s; asks 30 s | `GEN_TX_BENCH_USBAUDIO` 0, and refused while `TX_AUDIO_ARM_ENABLED` is 0 | bench checks (below); **CAT PTT** (Bruce, 2026-12-18): with CAT ON on the page, CI-V's 1C 00 01/00 starts and ends PC TX through the same gen_tx_start (`usb_tx_cat_ptt`, civ.c; tests/test_usb_tx.c, test_civ.c); refused otherwise; PTT off and the USB link going unkey at once. CAT ON starts tx_guard's PC TX session (Bruce's second exception): 240 key-ups an hour, no touch a frame; outside it 5 tries and 60/h |
| Satellite FM uplink | FIELD > SAT | nothing: **design only**, docs/SAT_UPLINK.md (no split TX, no CTCSS encoder, tx_guard checks the receive frequency) | MIC (planned) | TXG_SRC_SAT_UP (planned) | `SAT_UPLINK_BENCH` (planned) | all of docs/SAT_UPLINK.md |

### ARDOP: how the session is built

- **Its home.** `app/ardop.c` runs the library's session in a task of its
  own ("ardop", the VFP, 12 KB of stack from the heap while the page is
  open): the only caller of `sbx_ardop_*`. The radio task puts the 16 kHz
  receive feed in a ring (`ardop_rx_sample`, kit_rx_audio); the task
  takes it to 12 kHz (sstv_pic.c's resampler) for the demodulator, not
  while our own frame is on the air. Frames go through ardop_tx.c's 0.5 s
  ring to gen_tx's AUDIO carrier, which the radio task pulls.
- **RAM.** The library's session (its static `S`, 38,752 bytes) and the
  two rings are the app's own (ARDOP.BIN, WINLINK.BIN): nothing of it is in
  ShackBox since beta.4.
- **Going back.** EXIT closes the page, so a session gets its DISC and its CW
  ID (97.119), `ARDOP_CLOSE_MS` (20 s) at most, before ShackBox starts: the
  apps' `card_busy` and `busy_ms` (apps/kit/app_kit.h). The console's `boot`
  and `restart` stop it at once, no ID.
- **Winlink over ARDOP** (docs/WINLINK.md): MENU > PACKET > WINLINK's
  CONNECT with the ARDOP route calls the same `ardop_connect()` (the
  operator's touch; every lock and limit here; through `wl_modem`,
  apps/winlink/wl_link.h) and reads and writes the
  session's data through `ardop_data_*`; it ends the session with
  `ardop_disconnect()` when the mail is over. Nothing else keys. The CMS route is Wi-Fi only (no
  RF), and WL GATEWAYS' TUNE sets the receiver only.
- **Only the operator's own sessions.** CONNECT (a touch, Transmit ON,
  the bench lock off) calls; the library's LISTEN is off, so nothing
  answers a call by itself (no automatic control, 97.221). CONNECT starts
  tx_guard's session limit (240 frames an hour, `tx_guard_ardop_session`),
  nothing else does; its end, STOP, Transmit OFF or 10 minutes without a
  frame end it. Eight frames before the hour's limit the session is ended in
  order (DISC, then the ID) while there is still room for both; a CONNECT with
  no room left is refused.
- **The link's own ends.** Our END to the far station's DISC goes out before
  the closing ID; a far station that ends the link while we call or connect
  is obeyed. 1050 ms are kept between two key-ups (tx_guard's 1 s for
  ARDOP counts from the last key-up's start).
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

ARDOP (`GEN_TX_BENCH_ARDOP`, 1 since 2026-12-25; the same bench, step by step
and in plain words, is docs/ARDOP_FIRST_CONTACT.md), only after TX_AUDIO.md's B0-B11 (B6 two-tone
for 4/8PSK and 16QAM) and `TX_AUDIO_ARM_ENABLED` 1; a second station
running ardopcf (or the same build on a second radio) into a second dummy
load, the two coupled through about 60 dB:

- [ ] Receive only first (Transmit OFF): ARDOP page open, the far station calls
      ours: frames heard counts up, nothing keys (never answers).
- [ ] `ft8 call N0CALL`; Transmit ON; CALL `K1ABC`, BW 500,
      CONNECT at 14.105 MHz USB: the first frame starts with the CW ID
      (N0CALL at 20 wpm on 1500 Hz, about 4.4 s), then the ConReq; the far
      station answers, the page shows connected, 240/h on.
- [ ] Each frame on the SDR: within the bandwidth asked (500 Hz around
      1500 Hz), sidebands 40 dB down beyond ±500 Hz of the edges; no
      carrier; the power on the wattmeter noted.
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

Listening before the radio's own calls (#308; `src/drivers/chan_listen.h` says
how it judges, `src/app/chan_clear.h` what it is fed; ARDOP, XARA, the
hotspot's network calls, D-STAR's auto reply). Every number is worked out and
tested on the PC only: 6 dB over the tracked noise for 150 ms, or S5 from 50 MHz
up and S9+10 dB below, or FM's noise squelch, or a decoded call, or (ARDOP,
XARA) something 7.8 dB out of the sound's own noise. Clear for 2.5 s before the
first call, 1 s before a repeat, 30 s of waiting at most; hotspot 0.3 s and 2 s;
auto reply 0.5 s and 10 s. Receive first, Transmit OFF: with the ARDOP page open the
console's `ardop` says "the frequency: clear", "in use" or "not known yet" at any time,
without a call:

- [ ] The antenna on, a quiet 20 m or 40 m data frequency, then a noisy one, then
      VHF: "clear" within 4 seconds, and it stays so on noise alone. Write down
      the band, the S-meter and the filter where it does not.
- [ ] The same after PREAMP, ATT, AGC and the filter were changed: "not known yet"
      for about 3 seconds, then "clear".
- [ ] Onto stations: SSB, CW, a data mode, a carrier, a weak one of each: "in use".
      Write down which ones it misses.
- [ ] Dummy load, 1 %, from here on: a second radio at its lowest power into its own dummy load
      talks in SSB on the frequency, then CW, then a steady carrier that began
      before the page was opened. CONNECT each time: "frequency in use", nothing
      sent, "Not called" after 30 s. He stops: the call about 3 s later.
- [ ] Busy Lockout ON in FM, TSQL 100.0 set, a second radio sending 123.0: no
      sound, and the PTT refused. He stops: the PTT works.
- [ ] ANYWAY while he talks: the call goes at once. STOP while it waits: nothing.
- [ ] ARDOP connected to ardopcf: the turn-around as quick as before (nothing waits
      in a session); ten unanswered calls take about as long as before.
- [ ] Hotspot RF TX ON, 1 %: a plain FM carrier on the channel, then a network
      call: not keyed, "the channel is not clear". Without it, with the squelch at
      0 and at 50 %, in FM and in a digital mode: keyed within 1 s, also right after a call of the handheld's and right after our own.
- [ ] Auto reply: a D-STAR call to us, and an FM carrier at once after it: no
      reply. Without the carrier: the reply 1.5 s after the call.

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
      5 and on past 60, none refused).
- [ ] The session ends: CAT OFF, STOP, closing the page, Transmit OFF and
      the USB cable out each end it (the PC's next PTT answered NG,
      nothing keys); CAT ON again with a touch starts a new one.
- [ ] 30 s at most: a longer PC sound is cut by radio.c at 30 s.
- [ ] STOP half way, and closing the page half way: the transmitter off
      at once.

MOD Input USB (`drivers/mod_in.h`, `MOD_USB_BENCHED`, issue #205), 50 dB
attenuator, 1 %; the PC plays into "USB Audio CODEC":

- [ ] Receiving, nothing keyed: `dsp w 7B000003` and the source probe show the
      PC's 1 kHz tone, `7B000000` the microphone.
- [ ] `mod unlock`, MOD Input USB, USB mode: the PTT sends the PC's tone at the
      right place, the other sideband and harmonics as the microphone's.
- [ ] The PC silent: a carrier-free transmission that stays on while the PTT is
      held, off when let go; no room noise from the radio's microphone, also at
      the let-go.
- [ ] Two tones, MIC GAIN 50 % and 100 %, the PC at full scale: width and power
      no more than the microphone's at the same setting; the same in AM and FM.
- [ ] The Time-Out Timer at 1 min ends it; the USB cable pulled while keyed:
      silence, still off at the let-go.
- [ ] The PC's PTT (CI-V 1C 00 01 / 00): on, off; the cable pulled while keyed: off
      at once; the program closed while keyed: off at the Time-Out Timer; MOD
      Input MIC, Transmit OFF and D-STAR: answered NG, nothing keyed.
- [ ] MIC again, VOX and D-STAR: the radio's microphone.
- [ ] Then `MOD_USB_BENCHED 1`, test_mod_in, test_tx_paths, MANUAL.

ARDOP: "Bench checks, phase 3" above, and docs/ARDOP_FIRST_CONTACT.md.

Satellite uplink: docs/SAT_UPLINK.md's checks (built 2026-12-30, locked).
