# b4-rc-txreview: adversarial transmit-safety review of the release candidate

Branch `cloud/b4-rc-txreview`, from `origin/cloud/b4-rc`
(base `4c73ddaa`). Report only: no behaviour was changed. One new host
test was added (`firmware/src/tests/test_txreview_cp.c`) to probe the
code-plug intersections; it passes and changes nothing.

**No radio was used. Everything here is from reading the source and
running host tests. A check that did not run is not a pass; what was NOT
run is listed at the end.**

Reviewer stance: find every way to make the radio key when it must not,
and try to get round each gate.

## Verdict

Nothing serious was found. No Critical, High or Medium way to key the
radio against the guards was found by reading the code and the host
tests. The transmit path is built as a single gate in front of a single
actuator, with the guards re-checked every poll while keyed, and with
independent force-off paths (watchdog, crash, power-off, app exit). The
items below are Low / informational: deliberate, documented relaxations
worth a second look on the bench, and the limits of this review.

## How the transmitter is keyed (the shape that makes the review short)

- **One actuator.** The transmitter is keyed only in
  `drivers/radio.c` `tx_on()` (`firmware/src/drivers/radio.c:2728`), and
  `tx_on()` is called in exactly one place, inside `tx_poll()`
  (`radio.c:3392`), only after `tx_guard_may_key()` returned `TXG_OK`.
  `grep` confirms no other caller of `tx_on()`. The static audit
  `tools/test_tx_paths.py` (64,405 checks, 0 failed here) enforces this.
- **One request road.** Every source asks through `radio_tx_ask()`
  (`radio.c:3106`) with a declared `TXG_SRC_*`; a bare `radio_want_tx`
  write may only *stop* (verified: the only non-test positive writes are
  `radio_tx_ask` itself and the simulator). So an app, a decoder, the web
  page, CI-V, a timer — all reach the same gate with a source; none can
  key behind it.
- **The gate sees the TRANSMIT frequency.** `tx_poll()` computes `tx_hz`
  once in `radio_tx_freq()` (`radio.c:1321`: duplex/offset, Auto
  Repeater, then dTX or SPLIT on that; RIT moves only the receiver) and
  passes `tx_hz` — never the receiver's frequency — to
  `tx_guard_may_key()`, to the band-plan check, and to the retune. A
  duplex/split/dTX key-up that would land out of band or in another band
  record is refused before anything is keyed (`radio.c:3294`), and the LO
  must lock on `tx_hz` before keying or it is refused (`radio.c` `tx_retune`).
- **The gate order** (`tx_guard_may_key`, `drivers/tx_guard.c:1434`):
  Transmit OFF → region hold → test FPGA → ISB (rx only) → DSB-data →
  receive-only page → **code plug channel** → FreeDV lock → VOX-mode →
  PTT Lock → latches (SWR/fault/TOT); then, for automatic sources, the
  watchdog (operator touch, tries, hourly budget, gap); then the band
  plan; then 4 m bench lock; then Busy Lockout; then the code-plug
  transmit rule. Transmit OFF is first for every source.
- **Re-checked every poll while keyed** (`radio.c:3431`–`3505`): Transmit
  turned OFF mid-over, ISB/receive-only page chosen, a code-plug channel
  that now refuses, FreeDV locked, the fault and SWR latches, the live
  SWR trip/fold, the band plan ("the belt to those braces"), the PA
  protection, a stuck CW key — any of them sets `tx_cut` and the
  transmission ends with no tail.
- **Independent force-off** (`rtos/watchdog.c`): while keyed, if the
  radio task stops beating (`tx_guard_watch`) or SWR passes 5:1 on the
  fast path, the watchdog calls `radio_tx_force_off(1)` from its
  interrupt — it does not need the radio task alive. `recover_main()`
  (a crash) calls `radio_tx_force_off(0)` first thing; power-off
  (`power.c`), restart (`restart.c`) and **app exit**
  (`apps/kit/app_kit.c:436`) do the same.
- **Power-on is OFF.** `tx_guard_init()` sets `tx_enabled = 0`
  (`tx_guard.c:1885`); `tx_enable_load()` sets it OFF whatever the saved
  byte says (`app/tx_enable.c`); the settings load (`app/main.c`) never
  calls `tx_guard_set_enabled(1)`. Max TX Power and PTT Lock likewise
  start safe; `bench4m`, `bbs_auto`, `hs_unattended`, the test-FPGA
  allowance and the code-plug state all reset in `tx_guard_init()`.
- **Raw writes and the console.** `mw`, `dsp w/dac/f40/f24`,
  `tx sub/subcmd`, `tx drive/bias/level/power/ref`, `go` are gated by
  `tx_guard_raw_ok()` / USB-only (`remote/debug.c`, `remote/dsp_cmd.c`):
  USB console only, Transmit ON, and **not while keyed** (so a raw DAC
  write cannot sit at full drive round the cap). `tx on`, `tx unlock`,
  `tx bench4m`, `tx region` (widening) are USB-only via
  `tx_guard_console_ok()` (`tx_guard.c`), refused on Wi-Fi and Bluetooth
  (`cmd_tx`, `dsp_cmd.c:735`). So a remote party on the authenticated web
  console cannot key with `tx on` or unlock a feature.

## The merged-feature intersections (the places two features meet)

- **Code plug channel × operator PTT/KEY, SPLIT/dTX, DR, tone, duplex.**
  `tx_guard_cp_why()` (`tx_guard.c:1296`) is evaluated inside
  `tx_guard_may_key()` *before* PTT Lock and VOX, on the computed
  `tx_hz`/mode. A receive-only channel refuses every source (the
  operator's mic PTT and the KEY jack included). A transmit channel
  refuses a key-up whose transmit frequency, mode, or FM/DV tone id is
  not the channel's — which is exactly what SPLIT/dTX would do if they
  moved the frequency off the channel — with `TXG_CP_NOT`, before the
  band plan. A pick in progress refuses all with `TXG_CP_WAIT`.
  Confirmed by the new `test_txreview_cp.c` (15 checks, 0 failed):
  rx-only refuses MIC/BT/KEY/ASKED even in band and even with PTT Lock
  off; a wrong `tx_hz` or wrong mode gives `TXG_CP_NOT`; Transmit OFF
  still wins (`TXG_TX_OFF`); a pick in progress gives `TXG_CP_WAIT`.
  DR mode uses the same duplex path (`radio_tx_freq` → `tx_hz`), so the
  gate checks the repeater input frequency, not the output.
- **DV MEMORY and D-STAR auto-reply** (`app/dv_send.c`). Both ask through
  `radio_tx_ask(TXG_SRC_DVMEM / TXG_SRC_DVREPLY)` → the one gate. Both are
  bench-locked by default (`DV_SEND_BENCH_MEM`/`_REPLY` = 0; unlock is
  USB-console only). `TXG_SRC_DVREPLY` is an automatic source, so the
  watchdog holds it; the reply arms only on an operator key, disarms
  itself after `DV_REPLY_IDLE_MS` with no touch, waits for a clear
  channel (`call_rx_active`), and never answers the same caller twice
  inside `DV_REPLY_SAME_MS`. A received call cannot by itself cause a
  transmission beyond the armed, touched, unlocked, clear-channel path.
- **Sweep / EMERGENCY.** The antenna sweep asks `TXG_SRC_SWEEP` and is
  held by `sweep_check()` (open only between begin/end, its own air-time
  budget, its ID once) and the watchdog; its ceiling is the 5 % sweep cap.
  EMERGENCY (`app/emg*`) names no transmit, tuning-with-shift or
  power/switch entry point (enforced by `test_tx_paths.py`): it is
  receive-and-log only and tunes by `radio_request()`; any key-up in it is
  the operator's own PTT through the normal gate.
- **Call lookup / world map / heard lists (#130)** and **memory scan /
  scanner**: grep shows no `radio_tx_ask`, `gen_tx_start`, `cw_key_send`
  or `tx_on` in `app/lookup_*.c`, `app/call_ui.c`, `app/call_log.c`,
  `app/scanner*.c`; `test_tx_paths.py` enforces the scanner (and SAT,
  ACARS, POCSAG, AIS, dPMR, FOX, WEATHER, POTA card, presets, the setup
  wizard, voice memories, repeater directory, CHIRP, Field Day, CI-V)
  name no transmit entry point and tune by `radio_request()` only.

## App platform (moving pages to card apps, the launch block)

A card app does not key directly. The app kit's transmit (`apps/kit/kit_tx.c`)
only produces the signal and holds `radio_tx_hold`; the actual key-up is
still `gen_tx`/`radio_tx_ask` → the base radio's `tx_poll()` gate. A hung
app cannot hold the transmitter past the time-out timer (which sets
`tx_cut`, which clears `radio_tx_hold`), the automatic watchdog, or — if
the whole task set dies — the heartbeat watchdog's force-off. App exit and
crash both force the transmitter off (above). So "an app closing or
crashing" does not leave the radio keyed by any path I found.

## Low / informational (by design; worth a bench eye)

1. **App-handover carries Transmit ON (#109), RAM only.**
   `tx_enable_load_carried()` (`app/tx_enable.c`) sets Transmit OFF, then
   re-enables it if the launch block carried `TX_CARRY_ON` (and the app was
   told of a code-plug channel, or it is the VFO). So a transmit app
   launched from ShackBox inherits the operator's Transmit-ON without a
   fresh SET toggle. This is deliberate and documented; power-on still
   starts OFF, and every key-up in the app still goes through the gate.
   The same block can carry the test-FPGA TX allowance
   (`tx_enable_fpga_carried`), but only if the operator had explicitly
   allowed it (normally refused and reset at every start). Note on the
   bench: confirm that a launched transmit app with carried-ON and a
   receive-only / wrong-tone code-plug channel still refuses (the carry
   checks `TX_CARRY_CP`, but this crosses the app/base-radio boundary and
   is worth one real key-up attempt).
2. **Test FPGA.** TX on Open705's test FPGA stays refused until allowed in
   SET and is reset at every start; the sideband fix is upstream but, per
   `CLAUDE.md`, a pinned build with it is not yet bench-checked, so the
   default refusal is the right posture. No code path lets an app or the
   console turn the allowance on except the operator's own SET action
   (console unlock is USB-only) or the carried allowance in item 1.
3. **Bench locks vs the 2026-12-24 "everything ON" release note.** In this
   RC the per-feature bench locks (`GEN_TX_BENCH_*`, `DV_SEND_BENCH_*`,
   `HS_TX_LOCKED`, FreeDV) default to **locked** — more conservative than
   the v0.6.0 note that said new transmit features ship ON. This is safe
   (more locked, not less); flagged only so the release owner confirms it
   matches intent for beta.4. Transmit OFF at power-on is the master gate
   regardless.

## Host tests run (this machine, host gcc)

All passed:

| test | checks | failed |
|---|---|---|
| tools/test_tx_paths.py (static transmit-path audit) | 64405 | 0 |
| test_tx_guard | 96080 | 0 |
| test_tx_guard_jp | 74 | 0 |
| test_tx_enable (switch OFF default, cap, raw_ok) | 1495 | 0 |
| test_tx_auto (automatic watchdog) | 51 | 0 |
| test_guard (no boot/load/go while keying) | 42 | 0 |
| test_tx_bands | 184 | 0 |
| test_dv_send (DV memory + auto reply) | 147 | 0 |
| test_dr (D-STAR DR) | 44 | 0 |
| test_web_ptt | 611 | 0 |
| test_sweep_tx | 1440 | 0 |
| **test_txreview_cp (new, this review)** | **15** | **0** |

Build command for the new test (it is not wired into the Makefile
`TESTS` list, to avoid a shared-list edit on a report-only branch):

```
cd firmware/src
gcc -O1 -g -w -fno-builtin -fno-tree-loop-distribute-patterns \
  -Dmemset=lib_memset -Dmemcpy=lib_memcpy -Dmemmove=lib_memmove \
  -Dmemcmp=lib_memcmp -Dstrlen=lib_strlen \
  -Itests/host -Iinclude -Ilib -Idrivers -Ifs -Iremote -Irtos -Imodes \
  -Ivocoder -Iapp -Iapps/hamclock \
  tests/test_txreview_cp.c tests/host/host.c lib/lib.c lib/json.c -lm -o /tmp/t && /tmp/t
```

## What was NOT run or read (not a pass)

- **No radio, no ARM build, no simulator.** The ARM build
  (`python3 firmware/build.py`), the simulator all-pages test,
  `test_stack_depth`, `cargo test --workspace`, clippy and
  `make -C firmware/src test` (the full suite of hundreds of targets) were
  NOT run here. Only the individual host tests above were built and run.
  Anything that depends on the real radio (duplex/split retune timing, the
  watchdog force-off actually dropping the FPGA transmit bit, the SWR trip,
  the PA protection, the app-handover carried-ON across a real launch) is
  unverified on hardware.
- **Not read line-by-line:** the full bodies of every one of the ~34
  `TXG_SRC_*` callers (e.g. `ardop_tx.c`, `usb_tx.c`, `xara_tx`,
  `hotspot.c`/`hs_air`); I verified each requests via
  `radio_tx_ask`/`gen_tx` with a declared source and relied on the
  single-gate/single-actuator design plus `test_tx_paths.py`. The
  frequency-math internals of `duplex.c`/`txfreq.c` were read only at the
  interface (`radio_tx_freq` returns `tx_hz`); their edge cases rest on
  `test_duplex`/`test_cp_tune`, which I did not rebuild here. The FPGA
  word-level keying (`fpga_link`) was read only enough to confirm `tx_on`
  is the sole actuator and raw writes are gated.
- **Not exercised adversarially on hardware:** the carried Transmit-ON +
  receive-only/ wrong-tone code-plug channel across a real app launch
  (item 1). This is the one place I would want a real key-up attempt.
