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

## Part 2 — several networks at once: the core is built and PC-tested

### Built and tested on the PC

- `firmware/src/app/hs_multi.c` / `hs_multi.h` — pure. Two things:
  - **The router** (`hs_links_route_rf`): where a handheld's RF call goes
    among up to `HS_LINK_N` (3) links. Rules, first match wins, among LINKED
    links: (1) a DMR call with a talk group -> a DMR link whose `tg` matches,
    else one whose `tg_prefix` matches the talk group's leading digits
    (a per-DMR-network prefix, e.g. 310 -> TGIF); (2) a link whose network's
    own RF mode matches the handheld's; (3) the default link. It routes ONLY
    an RF-originated call; **there is no net-to-net router**, so a call from
    one network is never passed to another, by construction.
  - **The one floor** (`hs_mfloor`): one call at a time across every link,
    first come first served, then the hang time for the side (or net link)
    that spoke. A second call, from the handheld or from another linked
    network, is **refused while one is on, never queued**. A stalled call is
    freed after `HS_MF_LOST_MS` so the channel is never stuck.
  - `hs_links_ok` validates the config (at most one default, no two DMR
    links on the same talk group, every `tg_prefix` 1..7 digits).
- `firmware/src/tests/test_hs_multi.c` — **45 checks, 0 failed** (PC).
  Covers the BrandMeister+TGIF+YSF example, exact-TG vs prefix vs mode vs
  default routing, unlinked links never chosen, the validator, single-link
  back-compatibility, and the floor: first-come-first-served, every other
  taker (RF and other net links) refused while one holds it, the hang time
  for the owner only, the lost-frame timeout, and that no symbol routes a
  net call to another net.
- Registered in the Makefile (`hs_multi` in `TESTS`, `TEST_SRC_hs_multi :=
  app/hs_core.c`, `app/hs_multi.c` in `APP_SRC`). Strict compile
  (`-Wall -Wextra -Werror`) clean.

P25 and NXDN reflectors stay IDs-only (no sound): `hs_net_mode` returns -1
for them, so a P25/NXDN handheld never matches a network by mode and the
codec/XCODE check in `hs_route_rf` still governs whether a reframed/
transcoded path is allowed.

### Not built yet in part 2 (needs settings, HOTSPOT.TXT and the task/UI)

- **Per-link settings.** Today one network lives in `settings` (bytes
  464..615). Three links need a byte block (server/port/TG/prefix/default
  per link) renumbered with the other beta.4 branches, OR the links read
  from `HOTSPOT.TXT` on the card (its `DMR_PASSWORD@server=` lines already
  parse, `app/hs_card.c` / `nt_core.c nt_card_pass`); extend that file with
  a line per link (type, server, port, TG, prefix, default) and build
  `struct hs_links` from it. Keep the single-network settings working.
- **The task** (`app/hotspot.c`): hold a `struct hs_links` and a
  `struct hs_mfloor`, run each link's existing per-network code (hbp/ysfnet/
  m17net/dextra) in parallel, route a received RF call with
  `hs_links_route_rf` and take the floor with `hs_mfloor_take`, and feed a
  network call to the speaker / air only while its link owns the floor.
- **DV GW** showing each link's type/server/TG/status.

## Part 3 — cross-mode with AUTO and multi-link: the decision core is built

The transcoding itself (every codec pair, both ways) already exists and is
tested (`app/hs_xcode.c`, `tests/test_hs_xcode.c`, `firmware/docs/HOTSPOT.md`
"Transcoding"). Part 3 composes it with AUTO (part 1) and the multi-router
(part 2):

- `hs_multi_route` (`app/hs_multi.c`) picks the link for an RF call AND says
  how it travels there: `HSR_SAME`, `HSR_REFRAME` (same codec, no transcode),
  `HSR_TRANSCODE` (only when XCODE is on, else `HSW_CODEC` refused). A
  monitor-only network (P25/NXDN reflector) is never a relay destination. DV
  GW reads this to show "mode heard -> network used" and "converted" when
  the how is `HSR_TRANSCODE`. `hs_core.h hs_how_between` was exposed for it.
- `tests/test_hs_multi.c cross_mode()` (part of the 68 checks): DMR->DMR
  same; NXDN->DMR reframe (no XCODE); M17->DMR refused with XCODE off,
  transcoded with it on; P25->D-STAR transcoded; a P25 reflector refused as
  a destination; nothing accepts -> `HSW_NO_NET`.

### Not built yet in part 3 (the task and the live chain)

- Wiring `hs_multi_route`'s `how`/`to_net` into the RF relay (`hs_relay.c`,
  `hs_xcode.c`) and the DV GW status line, with AUTO choosing the RF receive
  mode and several links live at once.
- The end-to-end run of the whole chain (AUTO + several links + every
  transcode pair both ways) against `firmware/tools/dv_lab.py`
  (`tests/test_dv_lab.c`), which needs the task on the ARM build / radio.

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
