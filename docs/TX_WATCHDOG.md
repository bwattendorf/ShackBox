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
| Console `tx on [S]` | remote/dsp_cmd.c `cmd_tx` → `radio_tx_ask(S, TXG_SRC_ASKED)` | typed command (USB, or the network console) | 30 s (radio.c), 31 s (tx_guard) | yes | yes | yes |

Automatic paths (keyed with no one at the PTT):

| Path | File:function | Trigger | Try limit (no reply) | Key-down max | Locked today | SWR / TOT / heartbeat |
|---|---|---|---|---|---|---|
| FT8 auto-sequence | app/ft8_tx.c `ft8_tx_poll` → gen_tx_start (app/gen_tx.c) → `radio_tx_ask(14, TXG_SRC_FT8)`; sequencer in the ft8 task | slot timer, after the operator's CQ or answer (which arms FT8 for the contact; its end disarms) | 5 sends without a reply (tx_guard), CQ 5 times (ft8_tx.c), the sequencer's own repeat limit (shackbox-modes, not re-checked here) | 14 s (ft8_tx.c, radio.c), 16 s (tx_guard) | yes: GEN_TX_BENCH_FT8 0; `ft8 unlock` (USB console, not saved) for the bench | yes / yes / yes |
| WSPR transmission | app/wspr_tx.c → gen_tx_start (app/gen_tx.c) → `radio_tx_ask(116, TXG_SRC_WSPR)`; the library transmitter run by the voc task (docs/TX_STATUS.md) | the WSPR page TX key: ONE transmission at the next even minute per press (a touch on the panel arms it) | 5 without an operator touch, 6 an hour, 230 s apart (tx_guard) | 116 s asked (radio.c lets WSPR ask up to its 120 s: tx_guard_ask_max), 120 s (tx_guard) | yes: GEN_TX_BENCH_WSPR 0; `gen_tx unlock wspr` (USB console, not saved) for the bench | yes / yes / yes |
| APRS beacon, SmartBeaconing | not in the firmware (aprs_rx.c receives only; the library's `sbx_aprs_send_*` is never called) | — | 10 beacons without an operator touch (rule ready) | 5 s (rule ready) | no code | would go through tx_poll |
| APRS digipeater | not in the firmware | — | per-hour budget 30 (rule ready) | 5 s (rule ready) | no code | would go through tx_poll |
| Packet BBS | app/bbs.c (receive and store only; `BBS_TX_LOCKED` 1 with an `#error` if 0) | — | 5 without a reply, 30 an hour (rule ready) | 10 s (rule ready) | yes, cannot be built unlocked | would go through tx_poll |
| CW memory / beacon | drivers/cw_key.c `cw_key_send` → `radio_tx_ask(30, TXG_SRC_CW)`; the keyer (sbx_cw_*) run by radio.c `tx_poll` while keyed (docs/HF_TX.md); its only caller the keyer memories' `kmem_send` (MENU > DIGITAL > KEYER, SEND; docs/KEYER.md) | KEYER's SEND (a touch) | 5 sends without an operator touch (tx_guard) | 60 s (tx_guard); a key down over 1.5 s cuts it (cw_key.c, and the SHARC on its own count) | Transmit OFF refuses first; no unlock of its own | yes / yes / yes |
| Web page PTT | app/web_ptt.c (wifi/web.c /ptt/*; docs/WEB_PTT.md) | the web page, behind SET > Function > Web PTT (OFF by default), the console password and the gate's signed login and heartbeat | 10 key-ups without an operator touch, 60 an hour; no touch on the radio for the watchdog's minutes: refused | 31 s (asks 30) | Web PTT OFF: the gate has no key | radio_tx_ask(30, TXG_SRC_WEB) → tx_poll |
| RTTY TX line | app/rtty_tx.c `rtty_tx_send` → gen_tx_start (app/gen_tx.c) → `radio_tx_ask(30, TXG_SRC_RTTY)`; the transmitter (sbx_rtty_tx_*) run by the voc task on gen_tx's FREQ carrier (docs/HF_TX_RTTY.md) | the operator's OK on the RTTY page's TX line (a touch on the panel arms it), HF, USB or LSB; one line per OK | 5 lines without an operator touch | 30 s (radio.c), 31 s (tx_guard); ends when the text is out | yes: GEN_TX_BENCH_RTTY 0; `gen_tx unlock rtty` (USB console, not saved) for the bench | yes / yes / yes |
| PSK31/63 TX line | app/psk_tx.c `psk_tx_send` → gen_tx_start (app/gen_tx.c, AUDIO) → `radio_tx_ask(30, TXG_SRC_PSK)`; the modulator (sbx_psk_tx_*) fed as the ARM's transmit audio | the operator's OK on the PSK page's TX line, USB or LSB | 5 lines without an operator touch | 30 s (radio.c), 31 s (tx_guard); ends when the text is out | yes: GEN_TX_BENCH_PSK 0, and refused while TX_AUDIO_ARM_ENABLED is 0 | yes / yes / yes |
| Feld Hell TX line | app/feld_tx.c `feld_tx_send` → gen_tx_start (app/gen_tx.c, AUDIO) → `radio_tx_ask(30, TXG_SRC_FELD)`; the transmitter (sbx_hell_tx_*) fed as the ARM's transmit audio | the operator's OK on the HELL page's TX line (FELD mode), USB or LSB | 5 lines without an operator touch | 30 s (radio.c), 31 s (tx_guard); ends when the text is out | yes: GEN_TX_BENCH_FELD 0, and refused while TX_AUDIO_ARM_ENABLED is 0 | yes / yes / yes |
| DTMF send | app/dtmf_tx.c `dtmf_tx_send` → gen_tx_start (app/gen_tx.c, FREQ) → `radio_tx_ask(26, TXG_SRC_DTMF)`; the tones made in dtmf_tx.c as the FM deviation, run by the voc task | the operator's SEND on the DTMF page, FM only | 5 codes without an operator touch | 26 s (radio.c), 27 s (tx_guard); ends when the code is out | yes: GEN_TX_BENCH_DTMF 0 | yes / yes / yes |
| Voice memory SEND | app/vmem_send.c `vmem_send_key` (vmem.c reads and checks the clip) → `vmem_send_poll` → gen_tx_start (app/gen_tx.c, AUDIO) → `radio_tx_ask(22, TXG_SRC_VMEM)`; the clip (vmem_send_pcm) at 12 kHz as the ARM's transmit audio | the operator's SEND on the VOICE MEM page; USB, LSB, AM, FM | 5 clips without an operator touch | 22 s (radio.c), 23 s (tx_guard); ends when the clip is out | yes: GEN_TX_BENCH_VMEM 0, and refused while TX_AUDIO_ARM_ENABLED is 0 | yes / yes / yes |
| ARDOP | app/ardop.c (the session's own task) → app/ardop_tx.c `ardop_tx_poll` → gen_tx_start (AUDIO) → `radio_tx_ask(8, TXG_SRC_ARDOP)` for each frame the library's session has ready (`sbx_ardop_tx_poll`), its 12 kHz audio (the CW ID in front when due) as the ARM's transmit audio | armed by the operator's CONNECT on the ARDOP page (`ardop_connect`: Transmit ON, a touch, the bench lock), which starts the 240-an-hour session; then each frame automatic (ARQ), USB or LSB; never answers a call | 10 frames with no frame heard back | 8 s (radio.c), 9 s (tx_guard) a frame | yes: GEN_TX_BENCH_ARDOP 0, refused while TX_AUDIO_ARM_ENABLED is 0 | yes / yes / yes |
| PC sound (USB) | app/usb_tx.c `usb_tx_key`, or `usb_tx_cat_ptt` (CI-V 1C 00 01/00 from civ.c) → gen_tx_start (app/gen_tx.c, PC carrier: the SHARC's source 3, the PC's USB sound) → `radio_tx_ask(30, TXG_SRC_USBAUDIO)`; ends by usb_tx.c `live` (the PC quiet, at full scale, no probe, the USB link gone) or the PTT off | the operator's TX on the PC TX page: one touch, one transmission; or, with CAT ON (a touch, which starts the CAT session), the PC's CAT PTT a frame at a time; USB or LSB | 5 without an operator touch; none in the CAT session | 30 s (radio.c), 31 s (tx_guard) | yes: GEN_TX_BENCH_USBAUDIO 0, and refused while TX_AUDIO_ARM_ENABLED is 0 | yes / yes / yes |
| Hotspot, HOME | app/hotspot.c, app/home.c | — | receive only: no keying call | — | — | — |
| AUTO TUNE, XFC, VOX | app/radio_ui.c `no_transmit` → `tx_guard_feature` | screen keys | always refused (TXG_LOCKED) | — | yes | — |

"Rule ready" means the limits are in `tx_guard_rules[]` and enforced in
`tx_guard_may_key` for that source, so the path is held the day it is
written and unlocked, provided it keys through `radio_tx_ask(seconds,
TXG_SRC_x)`. A caller that writes `radio_want_tx` directly, without
`radio_tx_ask`, is taken as TXG_SRC_AUTO, the strictest rule.

### Transmit OFF by default, and Max TX Power (branch `tx-enable`)

Bruce, 2026-12-16: ShackBox ships with transmit OFF. **SET > Function >
Transmit** (settings byte 344; ON only for exactly 1, so every older
file and a reset read OFF) is checked in the transmit code, not the
menu:

- `tx_guard_may_key()` answers TXG_TX_OFF ("transmit is off (SET >
  Function)", the screen's note) for every source, the unknown ones too,
  before the region hold, the PTT lock, the latches and the band plan;
- `radio.c tx_poll()` asks it first, before its own refusals, so the
  screen says why; it cuts a transmission when the switch goes OFF, and
  `tx_on()` does not bias the PA if it went OFF meanwhile;
- the console's raw writes that could key round all of this (`mw`, `dsp
  w`, `dsp dac`, `dsp f40`/`f24`, `tx sub`, `tx subcmd`) need the USB
  console and Transmit ON (`tx_guard_raw_ok`); `go` needs the USB console.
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
   over the floor (20), it latches TXG_HIGH_SWR and calls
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

Limits (from `tx_guard.h`): |G| comes from stock's formula on the radio's
own calibration points, so readings far above 2:1 are extrapolated; no SWR
calibration on a band means no trip, only fold-back to MIN. Check against
a wattmeter on the bench.

## 3. The automatic-transmit watchdog

All in `tx_guard.c`; `tx_guard_may_key()` applies it to every automatic
source (`TXG_SRC_AUTOMATIC`: everything but the mic PTT, the BT PTT and the
console's `tx on`, unknown numbers included).

### (a) Tries, budgets, gaps (per source)

| Source | Key-down max | Tries without a reply | Per hour | Key-up to key-up at least |
|---|---|---|---|---|
| TXG_SRC_AUTO (not said) | 16 s | 3 | 12 | 60 s |
| FT8 | 16 s | 5 | 60 | 14 s |
| WSPR | 120 s | 5 | 6 | 230 s |
| APRS beacon | 5 s | 10 | 30 | 60 s |
| APRS digipeater | 5 s | — (budget only) | 30 | 0 |
| BBS | 10 s | 5 | 30 | 3 s |
| CW memory / beacon | 60 s | 5 | 12 | 60 s |
| Web page PTT | 31 s | 10 | 60 | 0 |
| RTTY TX line | 31 s | 5 | 30 | 3 s |
| PSK TX line | 31 s | 5 | 30 | 3 s |
| FSK Hell TX line | 31 s | 5 | 30 | 3 s |
| Feld Hell TX line | 31 s | 5 | 30 | 3 s |
| DTMF send | 27 s | 5 | 30 | 3 s |
| Voice memory SEND | 23 s | 5 | 60 | 3 s |
| ARDOP frames | 9 s | 10 | 60; **240 in the operator's ARQ session** (below) | 1 s |
| PC sound (USB) | 31 s | 5; **none in the operator's CAT session** | 60; **240 in the operator's CAT session** (below) | 1 s |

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

Every automatic keying is refused (TXG_NO_OPERATOR) once nobody has
touched the radio for **10 minutes** (`TX_GUARD_AUTO_MIN_DEFAULT`, 1-60 by
`tx_guard_set_auto_min`, no menu yet), until somebody does. A touch: a key,
the screen, a dial (main.c `show_input`, the panel's own input only, not
input injected from the console), or a press of the PTT (holding it down
is not a new touch). Power-on counts as one. A touch also sets every
source's tries back to 0 and ends the "ran to its limit" stop. A
transmission already under way is not cut by it; its key-down max ends it.
The PTTs and the console's `tx on` are never held by it. `tx guard` on the
console shows the time since the last touch.

Why these numbers: conservative first values, to be raised only after
bench and on-air experience. FT8: the 5 tries of the requirement;
WSPR's 230 s gap and 6 an hour keep it at or under the usual 20 % duty;
APRS's 60 s floor is the fastest SmartBeaconing rate in common use, 5 s
key-down is a long frame at 1200 bd with its TXDELAY. The 10 minutes are
long enough for a whole FT8 contact and short enough that a radio left
alone stops itself soon. Icom's own behaviour was looked at only for the
order of magnitude of such limits (its TOT is 3 min by default); no Icom
code or data is used.

## 4. Open items found in the audit (not changed here)

- Console `tx on`, `ft8 unlock` and the raw `tx subcmd` / `tx sub`
  (sub-CPU writes) are accepted from any console link, the network ones
  included; only `tx expert` is USB-only. Remote control rules (97.109)
  may want `tx on` and `ft8 unlock` USB-only too.
- The PA temperature hook (`tx_guard_temp`) is still not fed (TX_SAFETY.md
  4.4).
- The SWR thresholds rest on the radio's own calibration; check on the
  bench.

## 5. Bench checklist (low power, dummy load)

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
   ms"; nobody answers, so after 5 CQs: "CQ 5 times, no answer" and no
   more key-ups.
8. The operator limit: leave every key, the screen and the dials alone
   for 10 minutes (`tx guard` shows the time), then press CQ by the
   console (`ui touch X Y` on the CQ key: injected input is not a touch).
   The first slot is refused "no operator: touch a key" and the page says
   "transmit refused: contact stopped". Touch the screen: CQ works again.
   Then `ft8 lock`.
9. Not checkable on the bench without a debug build: an automatic
   overrun of its key-down limit (FT8 is let go at 14 s by itself) and a
   hung screen task; both are host-tested (test_tx_guard key_caps,
   swr_fast).
