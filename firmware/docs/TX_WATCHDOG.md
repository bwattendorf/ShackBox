# Transmit watchdog: automatic transmit and the SWR trip

The owner's requirement:

> Watchdog on any automatic transmit (FT8 auto-sequence, WSPR, beacons,
> BBS). Stop after a set number of tries with no reply and after a maximum
> key-down time, so the radio can never sit keyed up on its own. The
> operator stays the control operator.

> SWR trip in the transmit loop ... inside the transmit path itself, not
> in the UI, so high SWR cuts transmit within milliseconds whatever screen
> is up, even if a menu hangs. It stays off until the operator resets it.

This file is the audit (2026-12-16, branch `tx-watchdog`) and what the
firmware now does. The decisions are in `src/drivers/tx_guard.c` (pure
functions, host-tested in `src/tests/test_tx_guard.c`); `src/drivers/radio.c`
(`tx_poll`, `radio_tx_swr_fast`) and `src/rtos/watchdog.c` carry them out.
Nothing here unlocks anything: every automatic path is still TX-locked
until its bench check.

## 1. Every path that can key the transmitter

All keying goes through one place: `radio.c tx_poll()` in the radio task
(the `dsp` task, priority 1, polled every 10 ms). It keys only after
`tx_guard_may_key()` answers TXG_OK. Only `radio.c` drives TRAS (P5_0, T/R)
and SCTXS (P4_9); nothing else in the tree touches them.

Operator paths (someone at the radio):

| Path | File:function | Trigger | Key-down max | SWR latch | TOT | Heartbeat |
|---|---|---|---|---|---|---|
| Mic PTT | radio.c `ptt_poll`/`tx_poll` | PTT held | TOT (3 min default, 1-30) | yes | yes | yes |
| BT headset PTT | radio.c `ptt_poll` (`bt_ptt`) | headset PTT held | TOT | yes | yes | yes |
| DV terminator tail | app/voc_cmd.c `radio_tx_hold` | after PTT let go | +800 ms (`TX_TAIL_MAX_MS`) inside the TOT | yes | yes | yes |
| Console `tx on [S]` | remote/dsp_cmd.c `cmd_tx` → `radio_tx_ask(S, TXG_SRC_ASKED)` | typed command (USB, or the network console); refused until a touch on the radio since the start | 30 s (radio.c), 31 s (tx_guard) | yes | yes | yes |
| VOX (#118) | drivers/vox.c → radio.c `tx_poll` (`TXG_SRC_VOX`) | speech into the microphone over VOX GAIN, VOX ON (OFF at every start, never saved) | TOT; VOX OFF after any cut or refusal | yes | yes | yes |

VOX is the operator's own (a person talking), so the automatic watchdog
does not hold it, as it does not hold the mic PTT; PTT Lock does, and
tx_guard refuses it outside SSB/AM/FM and for any data mode
(`TXG_VOX_MODE`). Because no hand lets go of anything, a VOX transmission
cut by the TOT (or anything else) turns VOX OFF: the room's sound cannot
key the radio again until the operator turns VOX back on.

Automatic paths (keyed with no one at the PTT):

| Path | File:function | Trigger | Try limit (no reply) | Key-down max | Locked today | SWR / TOT / heartbeat |
|---|---|---|---|---|---|---|
| FT8 auto-sequence | app/ft8_tx.c `ft8_tx_poll` → gen_tx_start (app/gen_tx.c) → `radio_tx_ask(14, TXG_SRC_FT8)`; sequencer in the ft8 task | slot timer, after the operator's CQ or answer (which arms FT8 for the contact; its end disarms) | 5 sends without a reply (tx_guard), CQ 5 times (ft8_tx.c), the sequencer's own repeat limit (shackbox-modes, not re-checked here) | 14 s (ft8_tx.c, radio.c), 16 s (tx_guard) | yes: GEN_TX_BENCH_FT8 0; `ft8 unlock` (USB console, not saved) for the bench | yes / yes / yes |
| FT4 auto-sequence (branch tx3b) | app/ft8_tx.c `ft8_tx_poll` (the contact in FT4: the FT8 page's FT4 mode) → gen_tx_start (app/gen_tx.c, FREQ) → `radio_tx_ask(7, TXG_SRC_FT4)`; FT8's sequencer in the ft8 task; the FT4 transmitter (sbx_ft4_tx_*) run by the voc task | 7.5 s cycle timer, after the operator's CQ or answer (a touch on the panel arms it); our turn every other cycle | 5 without a reply or touch, 60 an hour, 7 s apart (tx_guard) | 7 s asked, 8 s (tx_guard); the symbols end after 5.04 s | yes: GEN_TX_BENCH_FT4 0; `gen_tx unlock ft4` (USB console, not saved) for the bench | yes / yes / yes |
| SSTV send (branch tx3b) | app/sstv_tx.c `sstv_tx_send` → gen_tx_start (app/gen_tx.c, FREQ) → `radio_tx_ask(118, TXG_SRC_SSTV)`; the encoder (sbx_sstv_tx_read_freq) run by the voc task on the page's lent picture | the SSTV page's SEND, pressed twice (the second a touch on the panel arms it): ONE picture, USB | 5 without an operator touch, 8 an hour, 240 s apart (tx_guard) | 118 s asked (radio.c lets SSTV ask up to its 120 s: tx_guard_ask_max), 120 s (tx_guard); Martin M1 115.2 s the longest offered | yes: GEN_TX_BENCH_SSTV 0; `gen_tx unlock sstv` (USB console, not saved) for the bench | yes / yes / yes |
| JT65 auto-sequence (branch tx3c) | app/ft8_tx.c `ft8_tx_poll` (the contact in JT65: the FT8 page's JT65 mode) → gen_tx_start (app/gen_tx.c, FREQ) → `radio_tx_ask(50, TXG_SRC_JT65)`; FT8's sequencer in the ft8 task, its texts made JT65's; the JT65A transmitter (sbx_jt65_tx_*) run by the voc task | the UTC minute, after the operator's CQ or answer (a touch on the panel arms it); our turn every other minute | 5 without a reply or touch, 30 an hour, 115 s apart (tx_guard) | 50 s asked (radio.c lets JT65 ask up to its 51 s: tx_guard_ask_max), 51 s (tx_guard); the symbols end after 46.8 s | yes: GEN_TX_BENCH_JT65 0; `gen_tx unlock jt65` (USB console, not saved) for the bench | yes / yes / yes |
| Olivia TX line (branch tx3c-olivia) | app/olivia_tx.c `olivia_tx_send` → gen_tx_start (app/gen_tx.c, FREQ) → `radio_tx_ask(40, TXG_SRC_OLIVIA)`; the transmitter (sbx_olivia_tx_*, its frequency output) run by the voc task | the operator's OK on the OLIVIA page's TX line (a touch on the panel arms it), USB, HF, the band inside 300..2700 Hz; one line per OK | 5 lines without an operator touch, 30 an hour, 3 s apart (tx_guard) | 40 s asked (radio.c lets Olivia ask up to its 41 s: tx_guard_ask_max), 41 s (tx_guard); 48 characters in 8/250 about 33 s; STOP, closing the page and Transmit OFF end it at once | yes: GEN_TX_BENCH_OLIVIA 0; `gen_tx unlock olivia` (USB console, not saved) for the bench | yes / yes / yes |
| JS8 message (JS8.BIN) | app/js8_tx.c `js8_tx_send` arms, `js8_tx_poll` at each slot's start → gen_tx_start (app/gen_tx.c, FREQ) → `radio_tx_ask(27, TXG_SRC_JS8)`; the frame's tones made by the voc task | the operator's OK on JS8.BIN's TX line (a touch on the panel arms it), USB, HF, the signal inside 300..2700 Hz, the GPS's UTC known; one message (4 frames at most) per OK | 5 key-ups without an operator touch, 60 an hour, 3 s apart (tx_guard) | 27 s asked, 27 s (tx_guard): Slow's frame 25.3 s from 0.5 s into its slot; STOP, EXIT and Transmit OFF end it at once | yes: GEN_TX_BENCH_JS8 0; `gen_tx unlock js8` (JS8.BIN's USB console, not saved) for the bench | yes / yes / yes |
| WSPR transmission | app/wspr_tx.c → gen_tx_start (app/gen_tx.c) → `radio_tx_ask(116, TXG_SRC_WSPR)`; the library transmitter run by the voc task (docs/TX_STATUS.md) | the WSPR page TX key: ONE transmission at the next even minute per press (a touch on the panel arms it) | 5 without an operator touch, 6 an hour, 230 s apart (tx_guard) | 116 s asked (radio.c lets WSPR ask up to its 120 s: tx_guard_ask_max), 120 s (tx_guard) | yes: GEN_TX_BENCH_WSPR 0; `gen_tx unlock wspr` (USB console, not saved) for the bench | yes / yes / yes |
| APRS beacon, SmartBeaconing | not in the firmware (aprs_rx.c receives only; the library's `sbx_aprs_send_*` is never called) | — | 10 beacons without an operator touch (rule ready) | 5 s (rule ready) | no code | would go through tx_poll |
| APRS digipeater | not in the firmware | — | per-hour budget 30 (rule ready) | 5 s (rule ready) | no code | would go through tx_poll |
| Packet link and BBS | app/pkt_link.c `pkt_link_poll` (the aprs task) → after the channel access (pkt_csma: never while the squelch is open or a frame was heard in 300 ms) gen_tx_start (FREQ, FM) → `radio_tx_ask(6, TXG_SRC_BBS)`; the library's AFSK modulator run by the voc task, the link's next frame handed over by the aprs task (pkt_link_fast) | AUTO (a touch on the BBS page; OFF at every start, and when Transmit goes OFF or the arming is lost): answers a connect by itself only 6 m and up inside tx_guard's 97.221 segments and pkt_auto's limits (4 connections/h, 60 s rest, 10 min a connection, 2 min idle, 60 s keyed/h); or the operator's CONN (attended) | 5 key-ups with no frame from the far station; NOT the no-touch watchdog while AUTO is ON, inside the 97.221 segments (its one exception, below) (tx_guard_auto_reply on each frame heard from it); the link gives up after 4 retries | 6 s (radio.c), 10 s (tx_guard); at most 4 frames a transmission; 3 s between key-ups, 30 an hour (120 under AUTO) | yes: GEN_TX_BENCH_BBS 0; `gen_tx unlock bbs` (USB console, not saved) for the bench | yes / yes / yes |
| CW memory / beacon | drivers/cw_key.c `cw_key_send` → `radio_tx_ask(30, TXG_SRC_CW)`; the keyer (sbx_cw_*) run by radio.c `tx_poll` while keyed (docs/HF_TX.md); its only caller the keyer memories' `kmem_send` (MENU > DIGITAL > KEYER, SEND; docs/KEYER.md) | KEYER's SEND (a touch) | 5 sends without an operator touch (tx_guard) | 60 s (tx_guard); a key down over 1.5 s cuts it (cw_key.c, and the SHARC on its own count) | Transmit OFF refuses first; no unlock of its own | yes / yes / yes |
| Web page PTT | app/web_ptt.c (wifi/web.c /ptt/*; docs/WEB_PTT.md) | the web page, behind SET > Function > Web PTT (OFF by default, and at every start until turned ON on the radio), the console password and the gate's signed login and heartbeat | 10 key-ups without an operator touch, 60 an hour; no touch on the radio for the watchdog's minutes: refused | 31 s (asks 30) | Web PTT OFF: the gate has no key | radio_tx_ask(30, TXG_SRC_WEB) → tx_poll |
| RTTY TX line | app/rtty_tx.c `rtty_tx_send` → gen_tx_start (app/gen_tx.c) → `radio_tx_ask(30, TXG_SRC_RTTY)`; the transmitter (sbx_rtty_tx_*) run by the voc task on gen_tx's FREQ carrier (docs/HF_TX_RTTY.md) | the operator's OK on the RTTY page's TX line (a touch on the panel arms it), HF, USB or LSB; one line per OK | 5 lines without an operator touch | 30 s (radio.c), 31 s (tx_guard); ends when the text is out | yes: GEN_TX_BENCH_RTTY 0; `gen_tx unlock rtty` (USB console, not saved) for the bench | yes / yes / yes |
| APRS beacon | app/aprs_tx.c `aprs_tx_beacon` → gen_tx_start (app/gen_tx.c, FREQ, FM) → `radio_tx_ask(4, TXG_SRC_BEACON)`; the AFSK modulator (sbx_aprs_*) run by the voc task | the operator's press of the APRS page's BEACON key (a touch on the panel arms it), FM only, a call and a GPS fix; one beacon per press, never again by itself | 10 beacons without an operator touch | 4 s (radio.c), 5 s (tx_guard); ends when the frame is out (~0.7 s); 60 s between beacons | yes: GEN_TX_BENCH_APRS 0; `gen_tx unlock aprs` (USB console, not saved) for the bench | yes / yes / yes |
| APRS timed beacon | app/aprs_tx.c `timer_poll` → `timer_send` → gen_tx_start (FREQ, FM) → `radio_tx_ask(4, TXG_SRC_TBEACON)`; the clock app/aprs_timer.c | the operator's TIMER key and N minutes typed (5..60; the ENT key's touch arms GEN_TX_TBEACON); then by itself every N minutes until TIMER, the page closed, Transmit OFF, the dial or mode moved, another mode armed, a refusal or cut, or 30 s with no beacon possible; never again by itself | 10 beacons without an operator touch (and the watchdog: Auto TX minutes, 10 by default) | 4 s (radio.c), 5 s (tx_guard); 290 s between beacons, 12 an hour | yes: GEN_TX_BENCH_TBEACON 0; `gen_tx unlock tbeacon` (USB console, not saved) for the bench | yes / yes / yes |
| FSK Hell TX line | app/hell_tx.c `hell_tx_send` → gen_tx_start (app/gen_tx.c, FREQ) → `radio_tx_ask(30, TXG_SRC_HELL)`; the modulator (sbx_fmhell_tx_*) run by the voc task | the operator's OK on the HELL page's TX line (a touch on the panel arms it), FSK or FSK-R, HF, USB or LSB; one line per OK | 5 lines without an operator touch | 30 s (radio.c), 31 s (tx_guard); ends when the text is out (~19 s for 48) | yes: GEN_TX_BENCH_FSKHELL 0; `gen_tx unlock fskhell` (USB console, not saved) for the bench | yes / yes / yes |
| PSK31/63 TX line | app/psk_tx.c `psk_tx_send` → gen_tx_start (app/gen_tx.c, AUDIO) → `radio_tx_ask(30, TXG_SRC_PSK)`; the modulator (sbx_psk_tx_*) fed as the ARM's transmit audio | the operator's OK on the PSK page's TX line, USB or LSB | 5 lines without an operator touch | 30 s (radio.c), 31 s (tx_guard); ends when the text is out | yes: GEN_TX_BENCH_PSK 0, and refused while TX_AUDIO_ARM_ENABLED is 0 | yes / yes / yes |
| Antenna sweep (steps) | app/sweep_tx.c `sweep_poll` (radio loop) → `radio_tx_ask(1, TXG_SRC_SWEEP)` per step; radio.c keys a CW carrier (refused outside CW); drive from `tx_guard_sweep_drive` (up to 5 %, the sweep only) | the operator's START on the SWR page (Transmit ON, a touch in the last 3 s arms GEN_TX_SWEEP, a callsign, the dial inside an amateur allocation); 25 steps, then the ID; never again by itself | one sweep counts one try; 6 sweeps an hour, 60 s from one's end to the next; 20 s on the air a sweep (`TX_GUARD_SWEEP_AIR_MS`); a step outside the band plan refused; refused outside an open sweep | 1 s a step (tx_guard), let go at 0.6 s or when steady (sweep_tx.c) | yes: GEN_TX_BENCH_SWEEP 0; `gen_tx unlock sweep` (USB console, not saved) for the bench | yes / its own 5 % (min with the build's ceiling) / yes |
| Antenna sweep (CW ID) | app/sweep_tx.c → `cw_key_send_id` (drivers/cw_key.c) → `radio_tx_ask(30, TXG_SRC_SWEEP_ID)`; the CW keyer's path | after a sweep's last step, on its lowest-SWR step, the callsign at 20 WPM | once a sweep, inside an open sweep only | 20 s (tx_guard) | as the steps | yes / the sweep's 5 % / yes |
| D-STAR auto reply | app/dv_send.c `reply_poll` → `radio_tx_ask(2, TXG_SRC_DVREPLY)`; the voc task's D-STAR encoder with silence in place of the microphone, UR the caller (`dv_send_ur`, modes/dstar.c `dstar_tx_ur`) | a D-STAR call to our call heard direct, ~1.5 s after it ends, only while REPLY TX is ON (MENU > DV A-RPLY: armed by a touch, this session only, OFF after 3 min without a touch, with Transmit OFF, out of DV); "AUTO REPLY ON" badge on every screen | 3 replies without an operator touch, 10 an hour, 30 s apart (tx_guard); the same caller once in 5 min (dv_send.c) | 2 s asked, 4 s (tx_guard) | yes: DV_SEND_BENCH_REPLY 0; `dvtx unlock reply` (USB console, not saved) | yes / yes / yes |
| D-STAR DV memory send | app/dv_send.c `dv_send_mem_start` → `radio_tx_ask(s + 1, TXG_SRC_DVMEM)`; the clip in place of the microphone into the D-STAR encoder | a key's touch (not wired yet: the VMEM page's player is tx3's) | 3 without an operator touch, 20 an hour, 5 s apart | 21 s asked at most (20 s clip), 22 s (tx_guard) | yes: DV_SEND_BENCH_MEM 0; `dvtx unlock mem`; and no caller yet | yes / yes / yes |
| ARDOP | not in the firmware | — | would use TXG_SRC_AUTO until it has a rule | 16 s (TXG_SRC_AUTO) | no code | — |
| Feld Hell TX line | app/feld_tx.c `feld_tx_send` → gen_tx_start (app/gen_tx.c, AUDIO) → `radio_tx_ask(30, TXG_SRC_FELD)`; the transmitter (sbx_hell_tx_*) fed as the ARM's transmit audio | the operator's OK on the HELL page's TX line (FELD mode), USB or LSB | 5 lines without an operator touch | 30 s (radio.c), 31 s (tx_guard); ends when the text is out | yes: GEN_TX_BENCH_FELD 0, and refused while TX_AUDIO_ARM_ENABLED is 0 | yes / yes / yes |
| DTMF send | app/dtmf_tx.c `dtmf_tx_send` → gen_tx_start (app/gen_tx.c, FREQ) → `radio_tx_ask(26, TXG_SRC_DTMF)`; the tones made in dtmf_tx.c as the FM deviation, run by the voc task | the operator's SEND on the DTMF page, FM only | 5 codes without an operator touch | 26 s (radio.c), 27 s (tx_guard); ends when the code is out | yes: GEN_TX_BENCH_DTMF 0 | yes / yes / yes |
| Voice memory SEND | app/vmem_send.c `vmem_send_key` (vmem.c reads and checks the clip) → `vmem_send_poll` → gen_tx_start (app/gen_tx.c, AUDIO) → `radio_tx_ask(22, TXG_SRC_VMEM)`; the clip (vmem_send_pcm) at 12 kHz as the ARM's transmit audio | the operator's SEND on the VOICE MEM page; USB, LSB, AM, FM | 5 clips without an operator touch | 22 s (radio.c), 23 s (tx_guard); ends when the clip is out | yes: GEN_TX_BENCH_VMEM 0, and refused while TX_AUDIO_ARM_ENABLED is 0 | yes / yes / yes |
| ARDOP | app/ardop.c (the session's own task) → app/ardop_tx.c `ardop_tx_poll` → gen_tx_start (AUDIO) → `radio_tx_ask(8, TXG_SRC_ARDOP)` for each frame the library's session has ready (`sbx_ardop_tx_poll`), its 12 kHz audio (the CW ID in front when due) as the ARM's transmit audio | armed by the operator's CONNECT on the ARDOP page (`ardop_connect`: Transmit ON, a touch, the bench lock), which starts the 240-an-hour session; then each frame automatic (ARQ), USB or LSB; never answers a call | 10 frames with no frame heard back | 8 s (radio.c), 9 s (tx_guard) a frame | yes: GEN_TX_BENCH_ARDOP 0, refused while TX_AUDIO_ARM_ENABLED is 0 | yes / yes / yes |
| PC sound (USB) | app/usb_tx.c `usb_tx_key`, or `usb_tx_cat_ptt` (CI-V 1C 00 01/00 from civ.c) → gen_tx_start (app/gen_tx.c, PC carrier: the SHARC's source 3, the PC's USB sound) → `radio_tx_ask(30, TXG_SRC_USBAUDIO)`; ends by usb_tx.c `live` (the PC quiet, at full scale, no probe, the USB link gone) or the PTT off | the operator's TX on the PC TX page: one touch, one transmission; or, with CAT ON (a touch, which starts the CAT session), the PC's CAT PTT a frame at a time; USB or LSB | 5 without an operator touch; none in the CAT session | 30 s (radio.c), 31 s (tx_guard) | yes: GEN_TX_BENCH_USBAUDIO 0, and refused while TX_AUDIO_ARM_ENABLED is 0 | yes / yes / yes |
| Hotspot network -> RF | app/hs_air.c `hs_air_begin` → hotspot.c `ask` → `radio_tx_ask_at(TOT or 115, TXG_SRC_HOTSPOT, the frequency and mode checked)`: `take_ask` drops it if the radio is elsewhere at the moment of keying (drivers/tx_ask.h); the network's frames in place of the DV encoder's (modes/dv_feed.h, only while TXG_SRC_HOTSPOT keyed); refused outside a DV mode (radio.c) | a network call, RF TX ON, the radio on FREQ in TX MODE, no RF call (half duplex) | 10 calls with no RF call heard, 60 an hour; the operator-idle stop excepted only with the lock open and RF TX on (`tx_guard_hotspot_unattended`) | 115 s asked at most, 120 s (tx_guard) | open: GEN_TX_BENCH_HOTSPOT 1 (2026-12-25); `hotspot lock` shuts it until restart, `hotspot unlock` (USB) opens it | yes / yes / yes |
| HOME | app/home.c | — | receive only: no keying call | — | — | — |
| AUTO TUNE, XFC, VOX | app/radio_ui.c `no_transmit` → `tx_guard_feature` | screen keys | always refused (TXG_LOCKED) | — | yes | — |

"Rule ready" means the limits are in `tx_guard_rules[]` and enforced in
`tx_guard_may_key` for that source, so the path is held the day it is
written and unlocked, provided it keys through `radio_tx_ask(seconds,
TXG_SRC_x)`. A caller that writes `radio_want_tx` directly, without
`radio_tx_ask`, is taken as TXG_SRC_AUTO, the strictest rule.

### Transmit OFF by default and remembered, and Max TX Power

Bruce, 2026-12-16: ShackBox ships with transmit OFF. Bruce, 2026-12-26
(replacing his 2026-12-22 "OFF at every power-on"): the radio remembers
**SET > Function > Transmit** (settings byte 344) as the operator left it.

- Only the value `TXG_SAVED_ON` (0xA7) reads as ON. Older builds wrote 1
  while the switch still came up OFF, so 1 is OFF, as is every other
  value; those builds read 0xA7 as OFF.
- The two settings files are written in turn, so the older one holds the
  state before the last change. Transmit is ON at a start only if both are
  there, good, and say ON (`settings_load`): a file deleted (`rm`), damaged
  or written over never brings ON back from the other one. A change of it
  is written to both (`settings_save`), the older file first, which is then
  the one that counts; a power cut between the two leaves OFF. Other
  changes still write one file.
- A new install, a settings reset, one settings file damaged or missing
  (even with a good backup copy), a settings copy loaded at SET > SD Card,
  no card, BOOT.BIN: OFF. So is a settings file sent by the console's `put`
  (USB, or the network with CONSOLE_PASSWORD): `settings_put` turns its
  byte OFF before it is written and keeps the rest.
- **Not covered:** the file does not say which radio wrote it (the firmware
  reads no serial number, on purpose). A card moved from another radio, or
  its SETTINGS.BIN and SETTINGS.BAK both copied with a card reader, bring
  their ON with them. The
  touch rule below still holds then: only the PTT and the key work before
  a hand touches this radio.
- A change of it is written at the remote task's next turn, not 5 s later
  like the other settings; a write the card refuses is tried 5 times.
- The console's `dsp fpga` and `dsp up` load stock's FPGA under the radio:
  refused while transmitting; the receiver stops, the trust in the design
  before ends ahead of the load, and nothing keys until `fpga stock` or a
  restart. A restart after an update that can not be done (BOOT.BIN not
  loaded) ends the update's hold on the transmitter.
- It is saved as ON only when a hand on the radio turned it on (a touch in
  the last 3 s). The console's `ui touch` turns it on for that start only.
- `tx_enable_remember` (app/tx_enable.c) sets it, called once, by APP.BIN's
  start, after the online update's start work (`upd_run_start`): an old
  version is not put back while Transmit is ON. A start that restarts the
  radio (an update undone or mended) leaves it OFF. A card app never reads the byte: it gets Transmit with the
  hand-over (`TX_CARRY_*`).

It is checked in the transmit code, not the menu:

- `tx_guard_may_key()` answers TXG_TX_OFF ("transmit is off (SET >
  Function)", the screen's note) for every source, the unknown ones too,
  before the region hold, the PTT lock, the latches and the band plan;
- `radio.c tx_poll()` asks it first, before its own refusals, so the
  screen says why; it cuts a transmission when the switch goes OFF, and
  `tx_on()` does not bias the PA if it went OFF meanwhile;
- the console's raw writes that could key round all of this (`mw`, `dsp
  w`, `dsp dac`, `dsp f40`/`f24`, `tx sub`, `tx subcmd`) need the USB
  console, Transmit ON, a touch since the start and no transmission on
  (`tx_guard_raw_ok`; the refusal says which, `tx_guard_raw_why`); `go` needs the USB console.
  BOOT.BIN has no menu, so they are refused there.

**SET > Function > Max TX Power** (byte 345, 1..100 %, 1 % when 0 or out
of range) is the ceiling `tx_guard_power()` and `tx_guard_drive_target()`
hold every drive to, by RF POWER, by hand (`tx drive`) or from any table
point, together with the build's `TX_GUARD_POWER_MAX_PCT` (10 %): the
lower wins. The MULTI popup's RF POWER stops at it and shows what will
transmit.

`tools/test_tx_paths.py` checks the sources: TRAS, SCTXS and the sub-CPU's
transmit only in `tx_on()`, called once, only after TXG_OK; the drive DAC
written only from the ceiling; no request but through `radio_tx_ask`; the
raw console words gated; the menu rows only setting values.
`tests/test_tx_enable.c` checks tx_guard's answers for every source, OFF
and ON, and the ceiling. Removing any one of these gates makes one of
them fail (27 mutations tried, all caught).

Before this branch: FT8 had its own 14 s key-down and its CQ limit (10),
but tx_guard knew FT8 only as "asked", the same as the console: no
per-source key-down, no try limit, no operator check in the guard; the SWR
trip ran only in the radio task. Now FT8 asks as TXG_SRC_FT8, calls CQ 5
times at most (the guard's tries), tells the guard when the other station
answers (`sbx_ft8q_hear` moved the contact on → `tx_guard_auto_reply`),
and ends the contact when a key-up of its is refused ("transmit refused:
contact stopped"), so a refusal is not retried every slot.

## 2. The SWR trip

Two checks, both latching the same TXG_HIGH_SWR:

1. **In the radio task** (`radio.c tx_poll` → `tx_guard_swr`), every pass
   of `tx_meters` (about every 10 ms while keyed): over 3:1 on 3 passes in a
   row folds the drive back to MIN; over 5:1 on 2 passes in a row cuts the
   transmitter and latches.
2. **In the watchdog interrupt** (new): OSTM1 now interrupts every
   `TX_GUARD_FAST_MS` = 2 ms (it was 100 ms) at GIC priority 8, which
   FreeRTOS never masks (critical sections mask only up to
   configMAX_API_CALL_INTERRUPT_PRIORITY). While keyed it reads FORL and
   REFL itself (`radio_tx_swr_fast`) and calls `tx_guard_swr_fast`: over
   5:1 on `TX_GUARD_FAST_SAMPLES` = 5 samples in a row (10 ms), with FORL
   over the floor (20), or on 10 samples in a row (20 ms) that are over
   5:1 or have REFL at the end of its scale, it latches TXG_HIGH_SWR and calls
   `radio_tx_force_off(1)`: TRAS and SCTXS off at once, and the PA bias and
   drive DACs too unless the radio task is in the middle of an RF-bus word,
   in which case the radio task's `tx_off()` finishes them on its next pass.

Why the second: the radio task runs at priority 1, under the gui task (2).
A screen or menu that never yields starves it, and then no SWR check ran at
all; the heartbeat (`tx_guard_watch`, 0.3-0.4 s) was the only thing that
stopped the transmitter. Raising the radio task over the gui task is not an
option as it stands: `tx_on()` busy-waits for the gui task to send the
sub-CPU its transmit word. The interrupt check does not depend on any task.

**Timing:** a load over 5:1 is cut 8-10 ms after it appears (five 2 ms samples in a row), whatever
the tasks are doing (not caught: a hang with interrupts off, which the
watchdog does not catch either). The interrupt costs two ADC conversions
(interrupts masked for each conversion, microseconds) every 2 ms while keyed,
nothing but a flag test while receiving.

**The latch** stays until the operator clears it, with the transmitter off
and the PTT let go:

- on the screen: **SET > Function > TX Protection** (shows the latch; a
  press clears it), or
- on the console: **`tx clear`**.

Letting go of the PTT does not clear it; a power cycle does (RAM only).
Until it is cleared every keying is refused, the PTT's included.

The antenna sweep (docs/ANTENNA_SWEEP.md) is the one exception to
"until it is cleared": a step over 5:1 trips and latches as any
transmission does, and with the transmitter off the sweep clears it
(`tx_guard_sweep_clear_swr`) only if the sweep's own keying set it, so
it can mark the step and go on (Bruce, 2026-12-18). Anyone else's trip,
and the watchdog's fault, stay latched.

Limits (from `tx_guard.h`): |G| comes from stock's formula on the radio's
own calibration points, so readings far above 2:1 are extrapolated; no SWR
calibration on a band means no trip, only fold-back to MIN. Check against
a wattmeter on the bench.

## 2a. Leaving the program (2026-12-26)

BOOT.BIN is read from the card and USB says its last words while the tasks
still run, and nothing watches the transmitter once the program has ended:
its lines and the PA's bias stay as they are until the next program sets its
pins. Before, a PTT pressed in that time, or a key-up in its first 39 ms, was
left on. Now `tx_leave()` (drivers/tx_leave.c) comes first: `tx_guard_leave(1)`
refuses every source's key-up, one on its way touches no line or sends
nothing (`tx_on`), one that is on is ended by the radio task as always; that
is waited for, 1 s at most (`TX_LEAVE_MS`), then `radio_tx_force_off(0)`.

| Way out | Through | The transmitter |
|---|---|---|
| `boot` | console.c `cmd_boot` -> `start_boot` -> restart.c `boot_again` | refused while transmitting (`remote_may_leave`); `tx_leave` before the load; `radio_tx_force_off(0)` again after interrupts are off, before the jump |
| `restart`, an online update's restart, a trial put back | remote_task.c `cmd_restart` -> `start_boot_run` -> `boot_again` | the same; the update's own hold (`tx_guard_card_work`) besides |
| A card app started (APPS, `app`) | `remote_task_run_app` -> `start_boot_app` -> `boot_again` | the same |
| A card app left (EXIT, `exit`) | app_kit.c -> `start_boot_home` -> `boot_again` | the same |
| Switching off: POWER, Auto Power OFF, the battery nearly empty, `off` | `app_switch_off` (app/main.c, app_kit.c) -> `power_off` | `tx_leave_for_good` before anything else; `radio_tx_force_off(0)` right after the scheduler stops, before the card is written; `power_off` once more |
| A crash, a full heap or stack, a failed assert, the remote task hung | `rtos_recover` -> watchdog.c `recover_main` -> `start_boot`, or BOOT.BIN in RAM | off before anything else, interrupts off for good, so no wait; again before the jump, whole, as the first may have come in the middle of a DAC's word |
| `dsp fpga`, `dsp up`, `fpga try` | dsp_cmd.c `fpga_begin` and its like | not a way out: the program and its watch go on. Refused while transmitting; the radio task held (`radio_hold`) first, and held it keys nothing |
| `go` | debug.c `cmd_go` (USB console) | not a way out: code called from the remote task, everything goes on. Refused while transmitting |
| The chip's own watchdog (`wdt on`; OFF by default) | a reset into the stock firmware, 131 ms after interrupts hang | **no program runs, so nothing here can act.** The pins go back to inputs; whether the lines and the bias are then off is not measured |
| `hang irq` (USB console only, a test of the chip's watchdog) | remote_task.c `cmd_hang` | refused while transmitting; `tx_leave_for_good`, then interrupts off and `radio_tx_force_off(0)` |

`leaving()` (remote_task.c) and the app kit's way back call `tx_leave()`
before the seconds the GNSS receiver, Bluetooth, Wi-Fi and the files take.
Switching off holds by `tx_leave_for_good()`: a restart that fails in the
remote task meanwhile takes back its own hold only.

If BOOT.BIN cannot be read, `tx_leave_over()` gives transmit back; a PTT
held all along keys only once let go and pressed again
(`tests/test_leave.c`; the wiring: `tools/test_tx_paths.py`).

## 2b. At a start: a hand first (Bruce, 2026-12-26)

Transmit can now be ON at power-on, so nothing may rest on it being OFF.
One rule in `tx_guard.c`: until a hand has touched the radio since this
start (`tx_guard_operator()`), only the microphone's PTT, the Bluetooth PTT
and the key may key. Every other source, unknown numbers included, gets
TXG_NO_OPERATOR ("no operator: touch a key"): all the automatic ones, the
hotspot and the BBS under AUTO too, the sweep, VOX, the console's `tx on`
and the raw register writes (`tx_guard_raw_ok`). The power-on press is not
such a touch: a restart, an update, a crash and a DC supply coming back
start the radio with no hand near it.

- **Held at the start**: a PTT, a Bluetooth PTT or a key line (`BK-IN`)
  that is down when it is first read is refused (TXG_HELD_START, "held
  since start: let go") until it was seen let go, and is no touch. A front
  key, a microphone key or the screen held since the start gives its event
  (`input_event.from_start`) but is no touch either.
- **A Bluetooth headset** (`bt_ptt`, drivers/ptt_line.h): its button must be
  seen let go since it connected, at every connect, for 2 s after it
  (`PTT_LINK_SETTLE_MS`) and 3 readings. The headset tells only presses and
  releases, not how the button stands, so one that has told nothing is
  taken as let go and its first press after the 2 s counts. A press in
  those 2 s, or one that is itself the first word of a connect, keys
  nothing and is no touch: let go and press again. **Not covered:** a
  headset that tells of a button held through the connect only later than
  2 s after it.
- **The key line** has no debounce (it would delay the keying): held since
  the start, it must read open `TXG_KEY_OPEN_POLLS` (5) times in a row, 10
  ms, before it counts as let go.
- **The touch opens the gate, it starts nothing.** Each automatic source
  is OFF after every start, whatever was saved, and is turned on in RAM
  only: `gen_tx_arm`, AUTO, VOX, Web PTT's ON, the CAT and ARQ sessions,
  the hotspot's LINK. Not each of these asks for a hand itself: the
  hotspot's LINK (its pages' key, `hotspot_link`) can also be touched from
  away with the console's `ui touch`. It then links and listens; its transmissions
  are refused by tx_guard (TXG_NO_OPERATOR) until the radio is touched.
- **An online update** at work on the card (a download, INSTALL, GO BACK, a
  start's own mending or rollback): every key-up is refused
  (TXG_CARD_WORK, "an online update is at work"), and none of these begins
  with RF on (`tx_guard_card_work`).
- **A restart is a start**: an update, `restart`, a crash and leaving a
  card app all begin with no touch and nothing armed. The hand-over carries
  Transmit and the TX on Test FPGA answer only.

`tests/test_tx_start.c` has the table: every value of byte 344, and every
source at a power-on with Transmit remembered ON.

## 3. The automatic-transmit watchdog

All in `tx_guard.c`; `tx_guard_may_key()` applies it to every automatic
source (`TXG_SRC_AUTOMATIC`: everything but the mic PTT, the BT PTT and the
console's `tx on`, unknown numbers included).

### The watchdog's one exception: the packet BBS under AUTO

Bruce, 2026-12-18: while the BBS page's AUTO is ON, the BBS may answer
without a panel touch. `tx_guard_bbs_auto(1)` (app/pkt_link.c, each
poll: AUTO ON and not the operator's own connection) lets TXG_SRC_BBS
past the no-touch check, and only on a dial inside the 97.221 segments
on 6 m and up in FM (tx_guard_auto_digital). Nothing else changes:
Transmit OFF, the region hold, a cut (TXG_NO_OPERATOR until a touch),
TXG_SRC_BBS's tries, hour and gap, the band plan and the TOT all hold;
the flag is off at tx_guard_init (every start) and AUTO with it. Where the
exception holds, the hour is 120 key-ups in place of 30 (Bruce, 2026-12-28:
`TX_GUARD_BBS_AUTO_PER_HOUR`; AUTO's keyed seconds an hour unchanged;
test_tx_guard's bbs_auto_hour). Every
other automatic source, the timed APRS beacon included, still stops at
Auto TX minutes without a touch (test_tx_guard's
watchdog_bbs_auto_exception checks each).

### (a) Tries, budgets, gaps (per source)

| Source | Key-down max | Tries without a reply | Per hour | Key-up to key-up at least |
|---|---|---|---|---|
| TXG_SRC_AUTO (not said) | 16 s | 3 | 12 | 60 s |
| FT8 | 16 s | none | 130 (every other slot is 120) | 14 s |
| WSPR | 120 s | none | 6 | 230 s |
| APRS beacon | 5 s | none | 30 | 60 s |
| APRS timed beacon | 5 s | none | 12 | 290 s |
| APRS digipeater | 5 s | — (budget only) | 30 | 0 |
| BBS | 10 s | 5 | 30; 120 under AUTO | 3 s |
| CW memory / beacon | 60 s | 5 | 12 | 60 s |
| Web page PTT | 31 s | 10 | 60 | 0 |
| RTTY TX line | 31 s | 5 | 30 | 3 s |
| PSK TX line | 31 s | 5 | 30 | 3 s |
| FSK Hell TX line | 31 s | 5 | 30 | 3 s |
| FT4 | 8 s | none | 250 (every other cycle is 240) | 7 s |
| SSTV send (branch tx3b) | 120 s | 5 | 8 | 240 s |
| JT65 (branch tx3c) | 51 s | 5 | 30 | 115 s |
| Olivia TX line (branch tx3c-olivia) | 41 s | 5 | 30 | 3 s |
| Antenna sweep (a step) | 1 s | 5 sweeps (one sweep counts one) | 6 sweeps | 60 s from a sweep's end |
| Antenna sweep (CW ID) | 20 s | once a sweep | (the sweep's) | 0 |
| D-STAR DV memory send | 22 s | 3 | 20 | 5 s |
| D-STAR automatic reply | 4 s | 3 | 10 | 30 s |
| Feld Hell TX line | 31 s | 5 | 30 | 3 s |
| DTMF send | 27 s | 5 | 30 | 3 s |
| Voice memory SEND | 23 s | 5 | 60 | 3 s |
| ARDOP frames | 9 s | 10 | 60; **240 in the operator's ARQ session** (below) | 1 s |
| PC sound (USB) | 31 s | 5; **none in the operator's CAT session** | 60; **240 in the operator's CAT session** (below) | 1 s |
| Hotspot, a network call to RF (it can key in this firmware: its lock is open at power-on, the owner's decision of 2026-12-25; `hotspot lock` shuts it until the next start) | 120 s | 10 | 60 | 0 s |

The sweep's steps are not counted one by one: `tx_guard_sweep_begin`
counts the sweep once against its rule, and the steps (each its own
key-up) are refused unless a sweep is open and while its 20 s on the air
are left. docs/ANTENNA_SWEEP.md has the rest.

- **FT8, FT4, WSPR and the APRS beacons have no try limit** (Bruce,
  2026-12-27; 5, 5, 5 and 10 until then), and FT8 and FT4 no hourly
  limit below their own pace (60 until then): they go on until the
  operator stops them. FT8's sequencer (crates/ft8 qso.rs) calls until
  answered; a caller gone silent after our CQ is given 5 reports, then CQ
  goes on; RR73 is sent 5 times at most. Everything else holds them: the
  key-down, the gap, the TOT, the band plan, the SWR trip, heat, supply,
  Transmit OFF and the "ran to its limit" stop. JT65 keeps its 5.
- **Tries**: every key-up granted counts one. `tx_guard_auto_reply(src)`
  (the far station answered: FT8's sequencer moved on, a BBS ack) or any
  operator touch sets it back to 0. At the limit: TXG_NO_REPLY.
- **Per hour**: a fixed window opened by the first key-up; TXG_BUDGET
  when full, until the hour is over. Touches do not reset it. (A fixed
  window: up to twice the figure can fall in some 60 minutes straddling
  two windows.)
- **Gap**: TXG_TOO_SOON if the last key-up of the same source was nearer.
- Refusals are not latched and do not count as tries.
- **The first exception to 60 an hour** (Bruce, 2026-12-18): ARDOP frames
  may key up to 240 an hour (`TX_GUARD_ARDOP_SESSION_PER_HOUR`), each
  still 9 s at most, **only while an ARQ session the operator started by
  a touch is running**. `tx_guard_ardop_session(1)` is accepted only with
  Transmit ON and the panel touched in the last 3 s (the CONNECT key);
  the session's end, Transmit OFF, or 10 minutes with no ARDOP key-up end
  it, and then the 60 holds again (the frames already sent in the hour
  counted). The tries, the gap, the key-down, the operator-idle stop and
  the band plan are unchanged. `test_tx_guard` (auto_limits,
  ardop_session) checks that this is one of only two per-hour limits
  above 60 and that no other source moves while a session runs.
- **The second, and last, exception** (Bruce, 2026-12-18): PC TX
  (TXG_SRC_USBAUDIO) keyed by the PC's CAT PTT (VARA keys a frame at a
  time) may key up to 240 an hour (`TX_GUARD_PCTX_SESSION_PER_HOUR`), each
  still 31 s at most, **with no touch a frame** (its 5 tries do not
  count), **only while a CAT session the operator started by a touch is
  running**: CAT ON on the PC TX page calls `tx_guard_pctx_session(1)`,
  accepted only with Transmit ON and the panel touched in the last 3 s.
  CAT OFF, STOP, closing the page, the USB link going (app/usb_tx.c),
  Transmit OFF, or 10 minutes with no PC TX key-up end it; then its 5
  tries and 60 an hour hold again (the key-ups already sent in the hour
  counted). The gap, the key-down, the operator-idle stop (10 minutes
  with no touch: a VARA session needs a touch on the radio within every
  10 minutes, or SET's longer limit), the band plan, the power cap and
  the SWR trip are unchanged. `tx_guard_tries()` gives the tries in
  force. `test_tx_guard` (auto_limits, pctx_session) checks that these
  two are the only exceptions, that each moves only its own source, and
  it fails on eleven broken versions of the rule (the exception outside a
  session, for every source, tries lifted outside a session or kept in
  one or lifted for all, a session with no touch or with Transmit OFF,
  Transmit OFF or its end not ending it, no idle end, 241 an hour).

### (b) Key-down per transmission, central

`tx_guard_elapse()` (radio task, every poll while keyed) cuts each
transmission at the lower of the time-out timer and its source's key-down
max, whoever keyed. An automatic transmission that runs to its limit is a
fault: automatic transmit then stops (TXG_NO_OPERATOR) until an operator
touch. A TOT under a source's limit wins (WSPR needs a TOT of 2 min or
more).

### (c) The operator

**OFF by default since 2026-12-27** (Bruce: Icom's radio asks for no touch
every so often; a setting for who wants it). What holds with it OFF: the
first touch since the start (2b), each source's key-down, tries, hour and
gap, the "ran to its limit" stop, the time-out timer, the band plan, the
SWR trip, heat and supply. The timed beacon and the digipeater then go on
until they, or Transmit, are turned OFF. (`tests/test_tx_guard.c`,
no_idle_limit; what follows is with minutes set.)

Every automatic keying is refused (TXG_NO_OPERATOR) once nobody has
touched the radio for **Auto TX minutes** (SET > Function > Auto TX
minutes: OFF 1 2 3 5 10 15 20 30 45 60, a touch steps it; saved in the
settings, byte 346; OFF by default, `TX_GUARD_AUTO_MIN_DEFAULT`, and for
every file saved before the row; put into `tx_guard_set_auto_min` at
start and on every change, app/tx_enable.c), until somebody does. A touch: a key,
the screen, a dial (main.c `show_input`, the panel's own input only, not
input injected from the console), or a press of the PTT (holding it down
is not a new touch). Power-on does not count as one (it did until
2026-12-26, when Transmit was still OFF at every power-on). A touch also sets every
source's tries back to 0 and ends the "ran to its limit" stop. A
transmission already under way is not cut by it; its key-down max ends it.
The PTTs are never held by it, and the console's `tx on` only until the
first touch since the start. `tx guard` on the
console shows the time since the last touch.

Why these numbers: conservative first values, to be raised only after
bench and on-air experience. (FT8 and FT4: their own pace, Bruce 2026-12-27.)
WSPR's 230 s gap and 6 an hour keep it at or under the usual 20 % duty;
APRS's 60 s floor is the fastest SmartBeaconing rate in common use, 5 s
key-down is a long frame at 1200 bd with its TXDELAY. The 10 minutes are
long enough (the default until 2026-12-27) for a whole FT8 contact and short enough that a radio left
alone stops itself soon. Icom's own behaviour was looked at only for the
order of magnitude of such limits (its TOT is 3 min by default); no Icom
code or data is used.

The APRS digipeater's key-up-to-key-up gap is **0 on purpose** (the
`TXG_SRC_DIGI` row above): a digipeater is meant to repeat a heard frame
promptly, not hold it. This is a conscious decision, recorded here after
the digipeater safety review (finding L2). It is safe to leave at 0 because
the duty is already bounded without a gap: the per-hour budget is 30 and
the key-down max is 5 s, so the digipeater can key at most 30 × 5 s =
150 s an hour, about 4 % duty, whatever the traffic; the digipeater also
holds only one frame at a time (it drops a new one while one is pending),
listens before it transmits (it does not key over a busy channel —
`radio.squelch_open`, the app's own check ahead of `tx_guard`, review
finding M1), and the operator watchdog stops it after Auto TX minutes with
no touch. If bench or on-air experience shows a gap is wanted, the clean
way to add one is the `gap_s` field of the `TXG_SRC_DIGI` row in
`src/drivers/tx_guard.c tx_guard_rules[]` (0 → the seconds wanted); that
is a `tx_guard` limit and is the operator's/owner's call, not changed by
the review-fix work. `test_aprs_tx.c` (`digi_rate_bound`) guards the
budget and key-down that keep the duty bounded while the gap is 0.

## 4. Open items found in the audit (not changed here)

- Console `tx on`, `ft8 unlock` and the raw `tx subcmd` / `tx sub`
  (sub-CPU writes) are accepted from any console link, the network ones
  included; only `tx expert` is USB-only. Remote control rules (97.109)
  may want `tx on` and `ft8 unlock` USB-only too.
- The PA's temperature, the power source and the supply's voltage are fed
  to `tx_guard` at every poll since 2026-12-26 (docs/TX_SAFETY.md, top): too
  hot, not read, too low or too high refuses every source, the automatic ones too, and
  cuts a transmission. Not yet seen on the radio.
- The SWR thresholds rest on the radio's own calibration; check on the
  bench.

## 5. Bench checklist (low power, dummy load)

(The antenna sweep's own checks, at its 5 %, are in docs/ANTENNA_SWEEP.md.)

Power stays at the 10 % ceiling (about 1 W). A 50-ohm dummy load through
an inline wattmeter/SWR meter; the USB console open (`log` to read the
lines quoted). Nothing here unlocks anything except step 7's `ft8
unlock`, which is undone at its end.

0. Transmit OFF (a fresh card or settings): `tx guard` says `transmit: OFF
   ... ceiling 1%`; `tx on 2` "did not start" with "TX refused: transmit
   is off (SET > Function)" in the log and on the screen; the mic PTT (PTT
   Lock off) the same; `mw` and `dsp dac` refused. Then SET > Function >
   Transmit ON. With Max TX Power at 1 %, check that the output is low and
   steady (some radios have a minimum power floor); then raise Max TX
   Power to 10 % for the steps below. Turn Transmit OFF during a `tx on
   10`: "TX cut: transmit is off" at once.
1. After start: `tx guard` shows `latched no`, `PTT lock on`, `TOT 3 min`,
   `automatic TX: armed; last touch N s ago`. Touch a key: N goes to 0.
2. `tx on 2` into the load: "TX on", "TX off after ~2000 ms", no "TX cut".
3. Console cap: `tx on 60`: off after about 30 s (radio.c's own cap); the
   guard's 31 s does not fire ("TX off after ~30000 ms", no time-out note).
4. SWR, below the trip: a 100-ohm load (2:1): no guard fold, no trip
   (upstream's PA protection may still trim the drive: "TX: folding
   back"). A 200-ohm load (4:1): "TX power folded back to MIN", no cut.
   Note what the radio's SWR reading says against the meter's.
5. SWR trip: a 300-ohm load or an open stub (5:1 and over), `tx on 2`:
   "TX cut: SWR above 5:1" (the log says which check: "the interrupt's
   check" or the task's with |G|), and "TX off after N ms" with N far
   under the 2000 asked (it counts from before tx_on's start-up, about
   0.1 s, so expect a little over 100). If a scope is to hand, TRAS
   (P5_0) or the RF envelope: off within about 12-25 ms of the RF.
   Then: `tx on 2` is refused "high SWR (latched)"; with PTT Lock off the
   mic PTT is refused too; letting go of the PTT does not clear it.
   SET > Function > TX Protection shows "high SWR (latched)"; press it
   ("cleared"), or `tx clear` on the console. Back on the 50-ohm load,
   `tx on 2` works again.
6. PTT and the TOT: PTT Lock off (SET > Function), Time-Out Timer 1 min;
   hold the mic PTT 70 s: cut at 60 s ("TX cut: time-out timer"), keying
   refused until let go, then fine. Set the TOT back to 3 min, PTT Lock
   back on.
7. FT8 into the load (20 m, USB): `ft8 unlock`, `ft8 call ...`, `ft8
   grid ...`; CQ on the FT8 page. Each transmission "TX off after ~13000
   ms"; nobody answers, and CQ goes on every other slot until STOP: let
   it send 8, watching the temperature, then STOP: no more key-ups.
8. The operator limit (SET > Function > Auto TX minutes 10 for this test,
   then OFF again): leave every key, the screen and the dials alone
   for 10 minutes (`tx guard` shows the time), then press CQ by the
   console (`ui touch X Y` on the CQ key: injected input is not a touch).
   The first slot is refused "no operator: touch a key" and the page says
   "transmit refused: contact stopped". Touch the screen: CQ works again.
   Then `ft8 lock`.
9. Not checkable on the bench without a debug build: an automatic
   overrun of its key-down limit (FT8 is let go at 14 s by itself) and a
   hung screen task; both are host-tested (test_tx_guard key_caps,
   swr_fast).
