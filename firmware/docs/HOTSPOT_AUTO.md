# Automatic RF mode (SETUP > RF > RF MODE: AUTO)

Branch `cloud/b4-hotspot-auto`, part 1. PC only; nothing here has run on a
radio.

The built-in hotspot (docs/HOTSPOT.md) talks to a handheld on one simplex
frequency. Until now the operator had to set the radio's digital-voice mode
by hand (D-STAR, DMR, YSF, P25, NXDN or M17) to match the handheld: **FIXED**
mode. **AUTO** mode lets the hotspot find the handheld's mode by itself, the
way an MMDVM hotspot does, so a handheld in any enabled mode is heard without
the operator changing a setting.

## Why it cannot be instant: one receiver

The IC-705 has a single receiver, so the hotspot can listen for only one
digital-voice mode at a time. In AUTO, between calls, it steps that one
receiver through the modes the operator enabled in SETUP > RF, parking in
each for a short window; the radio's own per-mode receiver reports when it
hears a call, and that mode is then held for the whole call and the hang
time. This is the same idea as the SCANNER page's AUTO channel
(`app/scanner.c scanner_detect`), not a second detector.

## How much of a call's start is lost

Because the receiver is parked in one mode when a handheld keys up, part of
the call's start can be missed while the finder lands back on the right
mode. The finder's timing (`app/hs_auto.c`, `HS_AUTO_DWELL_MS` 400 ms per
mode, `HS_AUTO_SETTLE_MS` 80 ms retune settle) gives, for the set of modes
the operator enabled (checked in `tests/test_hs_auto.c`,
`hs_auto_worst_lost_ms` / `hs_auto_typical_lost_ms`):

| Enabled modes | Worst-case start lost | Typical start lost |
| --- | --- | --- |
| 1 | 0 | 0 |
| 2 | 480 ms | 0 |
| 3 | 960 ms | 0 |
| 6 (all) | 2400 ms | 0 |

- **Worst case** is a call that begins the instant the finder leaves its
  mode: it waits a full cycle of the other modes (each `DWELL + SETTLE`)
  before it is parked in the right one again.
- **Typical** is 0 extra: the finder tries the **last-heard mode first**, so
  a QSO that stays in one mode (the normal case) is caught at once, and so
  is a reply in the same mode (held through the hang time). The only loss
  then is the receiver's own frame-sync time, which is **not measured here**
  (it needs a real handheld on the bench).

To keep it short, enable only the modes you actually use: two or three modes
lose at most about half a second to a second of the first transmission, and
nothing on a reply.

Re-decoding buffered audio to recover the lost start was considered and is
**not done**: the detector consumes the live 16 kHz feed, and holding raw
discriminator samples across a full mode cycle would cost far more heap than
the hotspot task can lend. If a radio check shows the lost start matters, the
cheaper fix is a shorter dwell, traded against fewer false "nothing heard"
steps; that is a tuning decision for the bench, not new memory.

## What never changes the mode

The finder (`hs_auto_poll`) leaves the mode exactly where it is when the
caller reports it **busy** — a call on either side, the floor's hang time,
the radio transmitting, or the operator working the radio — and when the
hotspot is off or in FIXED mode. When the hotspot is switched off, the task
restores the operator's own frequency and mode (the glue below).

FIXED is the default and the behaviour of every older settings file
(`hsx_rf_auto` byte 614 is `HSX_RF_AUTO` = 0x5A only for AUTO; 0 or anything
else is FIXED), so nothing changes for anyone who does not turn AUTO on.

## What is built and tested (this branch, part 1)

- `app/hs_auto.c` / `.h`: the pure finder. State machine: enabled modes, the
  mode to be in, the last-heard mode (tried first), held-during-a-call, the
  per-mode dwell. No OS, radio, socket or screen; it decides only which mode
  to tune to and never keys the radio or asks tx_guard.
- `tests/test_hs_auto.c` (134 checks, 0 failed on the PC): FIXED leaves the
  operator's mode alone; AUTO with one mode never cycles; AUTO cycles only
  the enabled modes in a stable order; a call holds its mode and is tried
  first afterwards; busy and off stop every change; a held call whose mode
  is turned off is dropped; an empty enabled set deactivates; the last-heard
  mode survives an off/on cycle; the worst/typical lost-start numbers above.
- Settings byte 614 `hsx_rf_auto` (+ helper `settings_hsx_rf_auto`), FIXED
  default, carried into `struct hs_cfg rf_auto` by `hs_set_cfg`
  (`tests/test_hs_set.c`, 256 checks).

## What is NOT built yet (for the local session, with the radio)

These touch the LVGL page and the hotspot task, which are ARM/FreeRTOS code
not host-testable and need the 480x272 screen and the gui-task / label-fit /
lang tests to verify; they were deliberately left for the session that can
build for ARM and check on the radio, rather than written blind:

1. **The SETUP > RF row "RF MODE: AUTO / FIXED"** (`app/hs_set.*`,
   `app/hotspot_ui.c`). The RF SETUP page is a full 2x6 grid of 12 keys, so
   this needs a layout change (a third page, a third shorter column, or
   7 rows) checked on the real screen. Add a cycling field `HSF_RF_MODE`
   (`hs_set_next` toggles `hsx_rf_auto` between 0 and `HSX_RF_AUTO`,
   `hs_set_text` shows "AUTO" / "FIXED") with its label in `ui/lang/en.txt`
   and `ja.txt`, passing the label-fit test.
2. **The task glue** (`app/hotspot.c`, integer code, never drawing): own a
   `struct hs_auto`, `hs_auto_init` it, call `hs_auto_set(cfg.rf_modes,
   cfg.rf_auto, now)` on each configure and retune the receiver when it
   returns 1; in the task poll, build `busy` from `hs_floor_owner != NONE ||
   transmitting || operator-active`, call `hs_auto_poll` and retune on 1;
   on a received RF call's begin/end call `hs_auto_call_begin` /
   `hs_auto_call_end`; on hotspot-off, restore the operator's saved
   frequency/mode. The net-to-handheld mode stays the last-heard handheld
   mode, else TX MODE (as today), with XCODE converting when they differ.
3. The console `hotspot` status line should show RF MODE and, in AUTO, the
   mode being tried or held.

Parts 2 (several networks at once) and 3 (cross-mode with AUTO + multi-link)
are not started on this branch.
