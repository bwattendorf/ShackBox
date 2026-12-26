# cloud/b4-hotspot-auto: the hotspot as a stand-alone DV hotspot

Branch `cloud/b4-hotspot-auto`, from `cloud/b4-rc-next`. Goal (Bruce): the
IC-705 a complete digital-voice hotspot by itself (no Pi, no PC) — a handheld
on one simplex frequency, the radio to networks over Wi-Fi, MENU > DV GW.
Three parts: (1) automatic RF-mode finding, (2) several networks at once,
(3) cross-mode across both. Nothing here has been on a radio. The crate
`mmdvmmodem` / branch `cloud/b4-mmdvm-modem` was not used (a modem for a Pi,
not wanted).

## Part 1 — automatic RF mode: the core is built and PC-tested

Full design and the measured start-loss numbers:
`firmware/docs/HOTSPOT_AUTO.md`.

### Built and tested on the PC

- `firmware/src/app/hs_auto.c` / `hs_auto.h` — the pure RF-mode finder. With
  one receiver, AUTO steps it through the enabled DV modes between calls,
  parks in each for `HS_AUTO_DWELL_MS` (400 ms) with an `HS_AUTO_SETTLE_MS`
  (80 ms) retune settle, holds the mode a call is heard in for the call and
  the hang time, and tries the last-heard mode first. FIXED (the default)
  never changes the mode. No OS, radio, socket or screen; it never keys the
  radio and asks nothing of tx_guard. Reuses the SCANNER-style step idea
  (`app/scanner.c`), not a second detector.
- `firmware/src/tests/test_hs_auto.c` — **134 checks, 0 failed** (PC, gcc).
  Covers: FIXED leaves the operator's mode alone; AUTO with one mode never
  cycles; AUTO cycles only the enabled modes, in a stable order, only after
  a mode's dwell passes; a call holds its mode and that mode is tried first
  afterwards (a reply comes back in it through the hang time); `busy` and
  off stop every change; a held call whose mode is turned off is dropped; an
  empty enabled set deactivates; the last-heard mode survives an off/on
  cycle; and the worst-/typical-case start loss.
- Settings byte 614 `hsx_rf_auto` (`firmware/src/rtos/settings.h`,
  `HSX_RF_AUTO` = 0x5A, helper `settings_hsx_rf_auto`). FIXED for 0 and
  every older/shorter settings file, so existing radios are unchanged.
  Carried into `struct hs_cfg.rf_auto` by `hs_set_cfg`
  (`firmware/src/app/hs_set.c`). `firmware/docs/SETTINGS_MAP.md` updated.
- Registered: `hs_auto` in the Makefile `TESTS` list, `app/hs_auto.c` in
  `APP_SRC` (`firmware/src/Makefile`).

### Measured (PC), honest

Start of a call lost while finding the mode (from the finder's own timing;
the receiver's per-mode frame-sync time is **not** included and needs a real
handheld on the bench):

| Enabled modes | Worst case | Typical (last-heard, same mode) |
| --- | --- | --- |
| 1 | 0 | 0 |
| 2 | 480 ms | 0 |
| 3 | 960 ms | 0 |
| 6 | 2400 ms | 0 |

### Tests run here (PC)

- `test_hs_auto` 134/0; `test_hs_core` 216/0; `test_hs_set` 256/0 (all gcc,
  the host-test harness).
- `python3 tools/test_settings_bytes.py` 206/0.
- `gcc -Wall -Wextra -Werror -c app/hs_auto.c`: clean.

Not run here (no ARM toolchain / radio in this cloud session; the ARM
compiler is fetched from developer.arm.com and the full build pulls FreeRTOS
and LVGL, too heavy for this session — the laptop builds at merge): the full
`make test`, the simulator, `test_tx_paths`, `test_task_fp`,
`test_stack_depth`, `test_gui_task`, `test_lang`, `test_label_fit`, and
`python3 firmware/build.py`.

### Not built yet in part 1 (needs the ARM build and the 480x272 screen)

Left for the local session on purpose, rather than written blind against
tests that need the radio (see `firmware/docs/HOTSPOT_AUTO.md`, "What is NOT
built yet"):

1. The SETUP > RF row **RF MODE: AUTO / FIXED** (the RF page is a full 2x6
   grid; adding a 13th key needs a layout change checked on the real screen,
   plus `en.txt` / `ja.txt` and the label-fit test).
2. The **hotspot task glue** (`app/hotspot.c`): own a `struct hs_auto`, call
   `hs_auto_set` on configure and `hs_auto_poll` in the task poll (with
   `busy` = floor held, transmitting, or operator active), retune the
   receiver when either returns 1, call `hs_auto_call_begin` /
   `hs_auto_call_end` on a received RF call, and restore the operator's
   frequency/mode when the hotspot is switched off.
3. The console `hotspot` status line showing RF MODE and the mode tried/held.

## Part 2 — several networks at once: NOT started

Planned (from the task): up to 3 links together, each with its own
type/server/port/password/TG/status in `HOTSPOT.TXT` and on DV GW; rules in
plain words pick which network a handheld call goes to (by its TG or mode,
else the default network; an optional per-DMR-network TG prefix); one call
at a time, first-come-first-served then the hang time, the others ignored
(never queued); a call from one network is NEVER passed to another (no
bridging, no loops) — to be tested hard; P25 and NXDN reflectors stay IDs
only, no sound; existing single-network settings keep working unchanged.

## Part 3 — cross-mode with AUTO and multi-link: NOT started

Planned: any handheld mode to any linked network and back with XCODE on,
with AUTO and several links; DV GW shows mode heard, network used, and
"converted" when transcoded; every pair tested both ways and the whole
chain against `firmware/tools/dv_lab.py` (`tests/test_dv_lab.c`).

## Safety (unchanged, must stay)

Transmit only through `radio_tx_ask(TXG_SRC_HOTSPOT)`; tx_guard, SWR trip,
PA protection, 2 min a call, 60 calls an hour; Transmit OFF at power-on, RF
TX OFF by default, networks OFF by default; the operator's PTT wins; never
transmit on a frequency the screen does not show; the hotspot stays refused
on a code-plug channel. The AUTO finder keys nothing and asks nothing of
tx_guard; it only chooses the receive mode.

## Bench check for part 1 (one DMR handheld, dummy load)

Once the UI row and task glue are in on the ARM build:

1. Dummy load on the antenna socket, Transmit ON off (RF TX stays OFF for
   this receive-only check; the finder never keys).
2. SET > My Station and your DMR ID; DV GW > SETUP: NET to your DMR master,
   FREQ the simplex frequency, RELAY as wanted; SETUP > RF: enable DMR and
   one or two other modes; RF MODE **AUTO**.
3. Key the DMR handheld on FREQ: the radio should land on DMR within one
   mode cycle (worst case from the table above) and HEARD should show the
   call; let go, key again within the hang time and confirm it is caught at
   once (last-heard first).
4. Switch the hotspot off: confirm the radio returns to the frequency and
   mode the operator was on before.
5. Set RF MODE **FIXED** and confirm the mode never changes on its own.
6. Repeat with two more enabled modes and time the worst-case first-call
   loss against the table; note the real per-mode sync time (not measured on
   the PC).
