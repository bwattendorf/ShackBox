# Transmit keying audit (cloud/tx-audit)

Read-only trace of every path in `firmware/src` that can key the radio, and
of which safeguards stop each one. No code was changed. Line numbers are
against `master` at the branch point (`d91ff2e`, "fpga stock refusal
retested on the radio"). A programmer's reading for the laptop to verify on
the radio, not legal advice and not a bench result.

Headline: **the design is sound.** Every keying path funnels through one
actuator (`radio.c` `tx_poll`) and one decision (`tx_guard_may_key`), and
every drive value goes through one ceiling (`tx_guard_drive_target` /
`tx_guard_sweep_drive`). No path was found that keys while skipping the
master switch, the band plan, the power cap, or the latches. No default is
ON that should be OFF. The findings below are a handful of accepted-by-design
holes and documentation/data caveats, none of which lets an untested feature
key on its own.

---

## 1. How keying actually happens (the choke point)

There is exactly one actuator and one gate.

- **One request channel.** Everything that wants to transmit calls
  `radio_tx_ask(seconds, src)` (`drivers/radio.c:2699`), which stores
  `want_src` + `radio_want_tx` under interrupts-off. The mic/Bluetooth PTT
  and the KEY-jack (BK-IN) paddle are the exceptions: they are picked up
  inside `tx_poll` itself (`radio.c:2766` PTT, `radio.c:2772` BK-IN via
  `key_tx_want` from `radio_key_poll`).
- **One gate.** `tx_poll` (`radio.c:2724`) is the only code that keys. It
  calls `tx_guard_may_key(src, hz, mode, digital)`
  (`drivers/tx_guard.c:1112`) at `radio.c:2815` (to get the "transmit is
  off" note) and the operative check at `radio.c:2857-2859`; keying
  proceeds only when `why == TXG_OK` and the radio is in receive
  (`radio.c:2865`), then `tx_on()` runs (`radio.c:2889`).
- **One actuator.** `tx_on()` (`radio.c:2365`) is called nowhere else
  (confirmed: only `radio.c:2889`). The RF keying is the ARM pins TRAS
  (`P5_0`) and SCTXS (`P4_9`) plus the FPGA TX bit, all set only inside
  `tx_on`/`tx_off`/`radio_tx_force_off` (`radio.c:2389, 2428, 2339-2343`).
  `fpga_link_word00` (the FPGA key word) is emitted only from those
  functions (`radio.c:2392,2430,2433,2438,2465,2470` and the force-off path
  `radio.c:2341`); `fpga_link.c:11` is the only definition.
- **One drive producer.** The drive DAC (`rf_dac(RF_DAC1, 0, ...)`) is
  written for transmit only at `radio.c:2415` (key-up, starts at the MIN
  point) and `radio.c:3020` (per-poll slew), both from
  `tx_drive_of(band, pct)` (`radio.c:2139`), which returns
  `tx_guard_sweep_drive(...)` (sweep) or `tx_guard_drive_target(...)`
  (everything else, `tx_guard.c:1319`). `tx_guard_drive_target` caps the
  result at `tx_guard_drive_of(t, tx_guard_ceiling())` even for a by-hand
  value (`tx_guard.c:1325,1332`). `radio.c:3017` then further caps to the PA
  protection drive. Force-off writes drive `0` (`radio.c:2337`).

Because the gate is one function and the actuator is one function, the audit
reduces to two questions per path: (a) does it reach keying only through
`radio_tx_ask`/`tx_poll`? and (b) is its drive the ceiling-limited one? For
every path below the answer to both is yes.

---

## 2. The locks, with defaults

All in `drivers/tx_guard.c` / `.h` unless noted. Checked in this order inside
`tx_guard_may_key` (`tx_guard.c:1114-1127`):

1. **Master switch — Transmit OFF.** `tx_enabled` (`tx_guard.c:122`),
   checked first for every source (`tx_guard.c:1114`, `TXG_TX_OFF`).
   Default **OFF**: `tx_enabled` is `.bss`/static 0; set from settings by
   `tx_enable_load` → `tx_guard_enabled_of(s.tx_enable)` which is 1 only for
   the exact byte `TXG_ENABLE_ON` (`tx_enable.c:9`, `tx_guard.c:341`). A
   fresh/old/reset settings byte reads 0 → OFF. `tx_poll` also re-checks it
   and cuts a live transmission if it turns OFF (`radio.c:2941`).
2. **Region hold.** `hold != TXG_HOLD_NONE` → `TXG_REGION`
   (`tx_guard.c:1115`). `radio_region_begin()` sets `TXG_HOLD_WAIT` and the
   narrowest plan at startup, **before any task is created**
   (`app/main.c:901`, `app/radio_region.c:96-97`), and only releases to
   `NONE` (or `STUCK`) once the radio's E/J code is read
   (`radio_region.c:134-142`).
3. **Test FPGA.** `test_fpga && !test_fpga_ok` → `TXG_TEST_FPGA`
   (`tx_guard.c:1116`). Default refused; `tx_guard_test_fpga(1)` is set when
   the radio runs on Open705's trial FPGA (`remote/dsp_cmd.c:525`,
   `app/main.c:646`), and the only allow is the on-radio screen
   (`app/menu_ui.c:1648` → `tx_guard_test_fpga_allow(1)`), never a console or
   network command, never saved (`tx_guard.c:985-994,1027-1037`).
4. **Receive-only mode (DSB/ISB)** → `TXG_RX_ONLY` (`tx_guard.c:1117`);
   **receive-only page (POCSAG/AIS/dPMR)** → `TXG_RX_PAGE`
   (`tx_guard.c:1118`). Both also cut a live transmission (`radio.c:2945,2949`).
5. **PTT Lock** for mic/BT/KEY → `TXG_PTT_LOCK` (`tx_guard.c:1119`). Default
   **OFF every start** (`ptt_lock = 0`, `tx_guard.c:596`; forced 0 in
   `tx_guard_init`, `tx_guard.c:1476`); console may turn it on, not off
   (`remote/dsp_cmd.c:673-680`).
6. **Latches** — fault (heartbeat lost), PA over-temp, high-SWR trip,
   time-out — `tx_guard_latched()` (`tx_guard.c:958`, checked at
   `tx_guard.c:1120`).
7. **Automatic-control watchdog** for any `TXG_SRC_AUTOMATIC` source:
   `auto_check` / `sweep_check` (`tx_guard.c:909,930`, called at
   `tx_guard.c:1122-1123`) — operator-idle (`TXG_NO_OPERATOR`), tries,
   hourly budget, gap.
8. **Band plan** `tx_guard_freq` (`tx_guard.c:466`, called at
   `tx_guard.c:1125`) — US/JP/UK/EU/narrowest tables
   (`tx_guard.c:43-111`, US entries `board/ic705/board_tx_bands_us.h:25+`);
   also re-checked live (`radio.c:2981`).
9. **4 m bench lock** (`TXG_BENCH_4M`, `tx_guard.c:1126`).

Power ceiling (separate from the gate, applied to drive). Both were raised
to 100 % for the v0.6.0 release (Bruce, 2026-12-24: full power, 10 W); the
values below are the current ones, not the branch-point ones:
- **Build cap** `TX_GUARD_POWER_MAX_PCT` default **100 %**
  (`tx_guard.h:674-676`).
- **Operator cap** `Max TX Power` default **100 %**
  (`TX_GUARD_MAX_POWER_DEFAULT 100`, `tx_guard.h:683`; `max_pct` static-init
  100, `tx_guard.c:276`). `tx_guard_ceiling()` = lower of the two (still
  clamps a bad in-memory word back to 1 %, never the default,
  `tx_guard.c:372-381`). Enforced in
  `tx_guard_drive_target` (`tx_guard.c:1325,1332`) and `tx_guard_power`
  (`tx_guard.c:1296`). A console `tx power N` is pre-clamped
  (`remote/dsp_cmd.c:800-803`).

SWR: fold-back over 3:1, latched trip over 5:1 from the radio task
(`tx_guard_swr`, `tx_guard.c:1239`, driven at `radio.c:2963-2977`), plus an
independent interrupt-level fast trip every 2 ms while keyed
(`tx_guard_swr_fast`, `tx_guard.c:1276`; `rtos/watchdog.c:67` →
`radio.c:2353` → `radio_tx_force_off(1)`).

Heartbeat: the watchdog interrupt forces off if the radio task stops beating
while keyed (`tx_guard_watch`, `tx_guard.c:1076`; `watchdog.c:69`).

Raw console hardware writes (`dsp w`, `dsp dac`, `dsp f40/f24`, `tx sub`,
`tx subcmd`, `mw`) are gated by `tx_guard_raw_ok` = USB-local **and**
Transmit ON **and not keyed** (`tx_guard.c:346-352`; `remote/dsp_cmd.c:168`,
`remote/debug.c:78`). `tx drive`/`tx bias` additionally need expert mode,
USB-only, off at power-on (`remote/dsp_cmd.c:371-377,792,833`).

Console keying/unlock words (`on`, `unlock`, `drive`, `bias`, `power`,
`flash`, `bench4m`, `sub`, `subcmd`, `ref`, `level`) are USB-only via
`tx_guard_console_ok` (`tx_guard.c:1435-1447`, enforced at
`remote/dsp_cmd.c:653`). Wi-Fi/Bluetooth cannot key through the console; the
only remote key path is the web PTT (see the table).

---

## 3. Path table

Every source in `enum tx_guard_src` (`tx_guard.h:343-377`) and the real-world
path that drives it. "Locked by default" = cannot key on a shipped build
without a deliberate on-radio action (Transmit ON) and, where noted, a
USB-console unlock.

| # | Path / `TXG_SRC_*` | Entry (file:line) | Reaches gate? | Feature lock (default) | Notes |
|---|---|---|---|---|---|
| 1 | Mic PTT `MIC` | `radio.c:2766-2771` → `tx_poll` gate `2858` | yes | Transmit OFF; PTT Lock; band plan; power cap; TOT | operator's own |
| 2 | Bluetooth PTT `BT` | `radio.c:2769` (`ptt_src==2`), gate `2858` | yes | as mic | operator's own |
| 3 | Console `tx on` `ASKED` | `remote/dsp_cmd.c:762` → `radio_tx_ask` | yes | Transmit OFF; USB-only (`console_ok`); band plan; cap; 31 s rule | key `ASKED` rule `tx_guard.c:648` |
| 4 | KEY jack / BK-IN `KEY` | `radio_key_poll` → `key_tx_want` `radio.c:2014,2772` | yes, gate `2858` | Transmit OFF; PTT Lock; CW/CW-R only (`radio.c:2842`); cap; TOT | operator's own |
| 5 | CW keyer / keyer-memory `CW` | `drivers/cw_key.c:45` (`cw_key_send`) ← `app/kmem.c` | yes | Transmit OFF checked first (`cw_key.c:33`); CW/CW-R only; cap; auto-watchdog | text taken with the ask (`radio.c:2789`) |
| 6 | FT8 / FT4 / JT65 `FT8/FT4/JT65` | `app/ft8_tx.c:134/148/162` → `gen_tx_start` → `radio_tx_ask` (`gen_tx.c:249`) | yes | `gen_tx` bench lock **0=locked** (`gen_tx.h:84/117/123`); arm needs operator touch; Transmit; cap; band plan | FREQ carrier |
| 7 | WSPR `WSPR` | `app/wspr_tx.c:55` → `gen_tx` | yes | bench lock 0 (`gen_tx.h:87`); arm; Transmit; cap | FREQ carrier; 120 s key rule |
| 8 | RTTY `RTTY` | `app/rtty_tx.c:47` → `gen_tx` | yes | bench lock 0 (`gen_tx.h:93`); arm; Transmit; cap | FREQ carrier |
| 9 | PSK `PSK` | `app/psk_tx.c:45` → `gen_tx` | yes | bench lock 0 **+** AUDIO carrier → `TX_AUDIO_ARM_ENABLED 0` → `GEN_TX_NO_SOUND` (`gen_tx.c:220-221`, `radio.h:243`) | double-locked |
| 10 | FSK Hell `HELL` | `app/hell_tx.c:60` → `gen_tx` | yes | bench lock 0 (`gen_tx.h:96`); arm; Transmit; cap | FREQ carrier |
| 11 | Feld Hell `FELD` | `app/feld_tx.c:65` → `gen_tx` | yes | bench lock 0 **+** AUDIO carrier (compile-locked) | double-locked |
| 12 | SSTV `SSTV` | `app/sstv_tx.c:96` → `gen_tx` | yes | bench lock 0 (`gen_tx.h:120`); arm; Transmit; cap | FREQ carrier; 120 s rule |
| 13 | Olivia `OLIVIA` | `app/olivia_tx.c:58` → `gen_tx` | yes | bench lock 0 (`gen_tx.h:126`); arm; Transmit; cap | FREQ carrier |
| 14 | DTMF `DTMF` | `app/dtmf_tx.c:167` → `gen_tx` | yes | bench lock 0 (`gen_tx.h:132`); arm; Transmit; cap | FREQ carrier |
| 15 | Voice memory SEND `VMEM` | `app/vmem_send.c:104` → `gen_tx` | yes | bench lock 0 (`gen_tx.h:135`); arm; Transmit; cap | FREQ carrier |
| 16 | APRS beacon `BEACON` / timed `TBEACON` | `app/aprs_tx.c:162/175` → `gen_tx` | yes | bench lock 0 (`gen_tx.h:99/114`); arm; Transmit; auto-watchdog; cap | FREQ carrier |
| 17 | Packet link / BBS `BBS` | `app/pkt_link.c:164` → `gen_tx` | yes | bench lock 0 (`gen_tx.h:110`); Transmit; auto-watchdog (BBS-AUTO exception, §4.2); cap | FREQ carrier |
| 18 | ARDOP `ARDOP` | `app/ardop_tx.c:52` → `gen_tx` | yes | bench lock 0 **+** AUDIO carrier (compile-locked); CAT-session exception (§4) | double-locked |
| 19 | PC TX via CAT / USB audio `USBAUDIO` | `app/usb_tx.c:96` → `gen_tx` | yes | bench lock 0 **+** PC carrier → `TX_AUDIO_ARM_ENABLED 0` → `NO_SOUND` (`gen_tx.c:222-223`); CAT-session exception (§4) | double-locked |
| 20 | XARA (XARA.BIN) `XARA` | `apps/xara/xara_tx.c:57` → `gen_tx` | yes | Transmit checked first (`xara_tx.c:73`); bench lock 0 (`gen_tx.h:144`) **+** AUDIO carrier (compile-locked); XARA-session exception (§4) | triple-locked |
| 21 | Web page PTT `WEB` | `app/web_ptt.c:182` → `radio_tx_ask` | yes | Transmit OFF; `gen_tx` bench lock `WEBPTT` 0 (`gen_tx.h:151`, blocks login `web_ptt.c:134,147,159,176`); Web-PTT setting ON; console password + salt/key; signed MAC + heartbeat; watchdog cuts on stale/operator-touch (`web_ptt.c:210-216`); cap | only remote key path |
| 22 | Antenna sweep step `SWEEP` / ID `SWEEP_ID` | `app/sweep_tx.c:404`, `cw_key.c:66` | yes | Transmit; `gen_tx` arm (`sweep_tx.c:140`); `tx_guard_sweep_begin` budget/operator (`tx_guard.c:1337`); **own 5 % ceiling** `tx_guard_sweep_drive` (`tx_guard.c:1384`); CW/CW-R; TOT | opens a sweep only |
| 23 | D-STAR DV memory `DVMEM` / auto-reply `DVREPLY` | `app/dv_send.c:128` → `radio_tx_ask` | yes | Transmit OFF first (`dv_send.c:112,285`); operator touch (`dv_send.c:116,297`); DV mode; cap; auto-watchdog | reply armed only with operator present |
| 24 | Hotspot RF relay `HOTSPOT` | `app/hs_air.c:135` → `app/hotspot.c:136` `radio_tx_ask` | yes | Transmit (`hs_air.c:94`); **`HS_TX_LOCKED` default shut** (`hotspot_tx.h:31`), route refused `HSW_TX_LOCKED` (`hs_core.c:141`); USB-only unlock (`hotspot.c:873`); DV mode only (`radio.c:2853`); unattended limits (§4.3); cap | locked |

Not keying paths (confirmed receive/network only, no `radio_tx_ask`):
Network Terminal TX framing (`app/nt_tx.c` — sends to the network via
`nt_send_fn`, never RF; the mic PTT in NT mode is routed to the network and
suppressed at `radio.c:2761-2764`); POCSAG/AIS/NAVTEX/ACARS/scanner/800 MHz
(receive-only pages, and `tx_guard_rx_page` blocks all keying while one holds
the receiver, `tx_guard.c:1118`). The SHARC DSP (`src/dsp`) only modulates;
it cannot assert TRAS/SCTXS or the FPGA TX bit, so it cannot key on its own —
even the start-up Morse / replay audio is receive-side only.

---

## 4. Named exceptions to the automatic-control watchdog (all bounded)

These relax only the *operator-idle* / *tries* / *per-hour* limits; the master
switch, band plan, cap, SWR trip, TOT and key-down limit all still hold.
`test_tx_guard` asserts there are exactly three session exceptions
(`tx_guard.c:619-627`).

- **4.1 ARDOP / PC-TX / XARA sessions** (`tx_guard.c:773-801`): 240 key-ups/h
  instead of 60, only inside a session the operator started with a panel
  touch within 3 s (`exc_session`, `tx_guard.c:758-771`); auto-ends on
  Transmit OFF or 10 min idle (`tx_guard.c:851-857`). PC-TX additionally
  waives per-frame touch but is compile-locked by `TX_AUDIO_ARM_ENABLED 0`.
- **4.2 BBS AUTO** (`tx_guard.c:891-906, 915`): a BBS answering under AUTO may
  key without a fresh touch, but only inside the 97.221 segments on 6 m+ in
  FM (`tx_guard_auto_digital`, `tx_guard.c:525`) and with AUTO explicitly on
  (`bbs_auto`, **0 at every start**, `tx_guard.c:1477`).
- **4.3 Unattended hotspot** (`tx_guard.c:706-714, 916`): only while
  `hs_unattended` (**0 at every start**, `tx_guard.c:1478`), and `hotspot.c:240`
  sets it only when `on && rf_tx && tx_unlocked` — i.e. the bench lock is
  open. Still bounded by 2 min/call, 60/h, 10 tries, TOT.

No exception removes Transmit OFF, the band plan, or the power cap.

---

## 5. Findings, ranked

No finding below is a path that keys while skipping the master switch, band
plan, power cap, or latches. They are ranked by how much they matter.

### MEDIUM — accepted-by-design holes worth a second look

- **M1. Transmit ON persists across power cycles.** *Done 2026-12-22
  (992b454d5): `tx_enable_load` now sets Transmit OFF at every start,
  whatever the byte says; Max TX Power is still kept.*
  `tx_enable_toggle` saves the state to `s.tx_enable` (`app/tx_enable.c:14-15`)
  and `tx_enable_load` restores it (`tx_enable.c:9`), so a radio whose
  operator turned Transmit ON and saved comes back **ON** after a restart —
  unlike PTT Lock, which is forced OFF every start (`tx_guard.c:1476`). This
  matches the stated rule ("OFF by default / after a fresh install or reset",
  CLAUDE.md), and every other guard (power cap, band plan, bench locks, region
  hold) still holds, so a stored-ON radio still cannot key an untested
  feature. *Flag only because it is a reasonable surprise:* if Bruce wants
  Transmit to be OFF at **every** power-on (defence-in-depth, like PTT Lock),
  that is a one-line change in `tx_enable_load` (ignore the saved byte). No
  code change made here — this is a product decision.

- **M2. Raw USB `dsp dac 1 0 FF` is not power-capped at the instant of
  writing.** `raw_hw_ok` requires USB-local + Transmit ON + **not keyed**
  (`tx_guard.c:346-352`), and the comment there explains the "not keyed" rule
  exists precisely so a raw drive-DAC write cannot sit above the cap during a
  transmission. In practice `tx_on` resets drive to the MIN point and
  `tx_poll` re-applies the ceiling-limited `tx_drive_of` every poll
  (`radio.c:2409-2415, 3011-3022`), so a pre-key raw DAC value is overwritten
  before RF is produced, and the analog T/R (TRAS/SCTXS) and PA bias are only
  set by `tx_on`. So the raw DAC alone cannot produce capped-exceeding RF.
  This is the documented expert/raw-hardware escape hatch, gated to USB +
  Transmit ON. *No defect; recorded so the laptop knows the one uncapped
  register write exists and is bounded by "not keyed".*

- **M3. SWR trip needs per-band calibration.** When the band has no SWR
  calibration (`gamma < 0`), `tx_guard_swr` folds the drive to MIN but does
  **not** latch a trip (`tx_guard.c:1243-1248`), and `tx_guard_swr_fast`
  returns 0 (no fast trip) with no calibration (`tx_guard.c:1278`). So on an
  uncalibrated band a genuine high SWR only folds to the MIN drive point
  rather than cutting. At a low Max TX Power the delivered power is tiny, but
  the release now defaults to full power, so this matters more; it is the
  documented meter limitation (`tx_guard.h:741-745`), and it means
  "SWR trip" is not guaranteed on every band. Verify on the bench which bands
  have `cal_swr` populated.

### LOW — data / documentation caveats (no code change here)

- **L1. Region→band-plan data is unverified against a real non-US radio.**
  The gate structure is correct — `radio_region_begin` holds all keying until
  the code is read (`radio_region.c:96`), then applies the destination-code's
  plan (`radio_region.c:130-136`) from `radio_region_codes[]`. But per the
  handoff (CLAUDE.md "Fix (HIGH) … E radios") that table was only checked
  against a web summary of sq6emm's `FREQUENCY_RANGES.md`, and no European or
  Japanese radio's destination code has been read on hardware. If a code is
  wrong or unlisted, `radio_region_plan` returns `TXG_REGION_NARROW`
  (`radio_region.c:81`) — the safe side — so a mis-read only ever *narrows*.
  Confirm the actual code bytes on a US and, ideally, a European/Japanese
  radio.

- **L2. `TX_GUARD_HF_SIDEBAND_CHECKED 0`** (`tx_guard.h:239`) widens the HF
  emission check to both sidebands (`tx_guard.c:416`) because the HF transmit
  sideband is not bench-verified. This is correct caution; it should stay 0
  until the HF bench test, and the audit notes it so nobody flips it blind.

- **L3. PA over-temperature protection is a hook only.** `tx_guard_temp`
  exists (`tx_guard.c:1193`) but nothing feeds it (the THML reading location
  is unknown, `tx_guard.h:831-843`), so `TXG_HOT` never fires and a live
  transmission is not cut on temperature. It is an unfinished safeguard (more
  so now that the release allows full power); the band/SWR/TOT/heartbeat
  guards are unaffected.

### INFORMATIONAL — confirmed resolved / out of keying-lock scope

- **I1.** The handoff's MEDIUM "`radio_tx_force_off()` does not send the 00
  word" is **resolved on master**: `radio_tx_force_off` now emits the FPGA
  force-off word (`radio.c:2341-2343` via `fpga_link_force_off`,
  `fpga_link.c:32`), and `fpga_link_off_due` lets the radio task finish it
  (`radio.c:1490`).
- **I2.** `tx_guard_init()` is not called by the app (`grep` finds it only in
  tests); the firmware relies on `.bss`/static initialisers, which match the
  safe power-on state exactly (`tx_enabled` 0, `max_pct` 100, `ptt_lock` 0,
  `test_fpga` 0, `rx_only`/`rx_page` 0, `bench4m` 0, `hold` 0 then set to WAIT
  by `radio_region_begin`). A fresh program load zeroes `.bss`, so this is a
  genuine cold-start state. Not a defect; recorded because the function's
  doc-comment implies it runs at power-on.
- **I3.** The handoff's "Wi-Fi task calls float library code (web PTT) without
  an FP context" (being fixed in int18) is a FreeRTOS FPU-register-corruption
  reliability bug, **not** a keying-lock bypass, and is out of this audit's
  scope. Left for the laptop/int18 to confirm.

---

## 6. What this audit did NOT verify (needs the laptop / radio)

- Nothing was run or keyed; all statements are from reading `master` source.
- Which bands have `cal_swr` populated (affects M3), and the real
  destination-code bytes (L1) — need the radio.
- That the `gen_tx` arming's `GEN_TX_PRESS_MS` 3 s touch window and the
  session touch windows behave on real touch input (the host tests cover the
  logic; the panel wiring is not exercised here).
- The actual contents of `cal_power`/`cal_po` tables vs. 1 % → ~0.1 W
  (bench measurement, not source).

---

*cloud/tx-audit, read-only. Report only; no code changed. Deadline
2026-12-22 18:00 ET.*
