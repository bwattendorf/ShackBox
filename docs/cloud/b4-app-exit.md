# b4-app-exit: receive works again after every app closes

Branch `cloud/b4-app-exit`, from `cloud/b4-integration`. A QA sweep, no new
feature. Nothing here has been tried on a radio.

## What was asked

For every app in `firmware/build.py` APPS (34 card apps), trace what it
changes on opening and prove, from the code, that closing it puts each back,
for every way out: the EXIT key, the POWER key, a crash or watchdog restart,
the card pulled out, and a second app opened from it. Then a host test over
all apps, fixes for any gap (but transmit-path fixes reported, not made), and
a bench list.

## The key fact: closing an app is a full reload of ShackBox

A card app is a separate program that BOOT.BIN loads in place of APP.BIN
(`docs/APP_PLATFORM.md`). When it closes, `apps/kit/app_kit.c` loads BOOT.BIN
again, which loads APP.BIN (ShackBox), which starts **from nothing**:

- EXIT (or the console `exit`): `card_poll()` sees the request and runs
  `app_leaving()` (the app's own cleanup + the log saved + the tuned
  frequency handed back), keeps the AF/RF/SQL knobs in the settings, flushes
  the settings, `radio_tx_force_off(0)`, then `start_boot_home()` — the
  reload. `firmware/src/apps/kit/app_kit.c:386` (card_poll), `:231`
  (app_leaving), `:216` (keep_knobs), `:414` (start_boot_home).
- POWER held 1 s: `app_switch_off()` calls the app's `switching_off()` (for
  a part that must be told first, e.g. Wi-Fi off), saves the log, and powers
  the radio off; the next power-on is a cold start.
  `firmware/src/apps/kit/app_kit.c:197`, `:244` (power_task).

So ShackBox re-initialises the FPGA, the DSP (DSPPROG reloaded from scratch),
the radio, the scope, Bluetooth and GPS exactly as on any start
(`firmware/src/app/main.c:635` bt_init, `:637` gps_init, `:638` wifi_init,
`:666`/`:680` dsp_start, `:698` radio_init, `:759` scope_start), and the
receive frequency and mode come back through the launch block
(`apps/kit/app_kit.c:320`–`335`): where ShackBox was before it launched the
app (`keep_tune = 0`), or where the app left the main receiver
(`keep_tune = 1`: NAVTEX, SAT, FOX, CUBESAT, PACKET, NETS, ROUTE, and the
transmit pages). This means **almost everything an app changes — frequency,
mode, filter, the DSP audio line (discriminator/replay/voice), the band
scope, FM tone, RF gain — is undone by the reload, not by the app.** The
AF/RF/SQL knobs are carried into the settings on purpose so they survive
(keep_knobs); ShackBox reads them back.

Two things OUTLIVE the reload and so each app must put them back itself:

1. **The Wi-Fi module.** It stays powered across the reload, and a module not
   stopped cleanly fails its calibration on ShackBox's quick restart of
   APP.BIN (the `-4110` note in `firmware/src/wifi/wifi.c:326`, start()). So a
   Wi-Fi app leaves the module on EXIT and turns it off on POWER:
   - `kit_wifi_leave` → `wifi_leave_wait` → `stop(keep_power=1)`: the module
     is stopped (sl_Stop) but left powered, so ShackBox's `nwp_power(1)`
     resets it cleanly. `wifi.c:712`, `:213` (stop, keep_power), `:59`
     (off_asked == 2).
   - `kit_wifi_off` → `wifi_off_wait` → `stop(keep_power=0)`: fully powered
     down, for POWER-off. `wifi.c:707`.
   It sets both `app_def.leaving` and `app_def.switching_off`.

2. **The FM discriminator's keying block.** While an app listens on the
   discriminator (`apps/kit/kit_disc.c` `voc_link_listen`), every keying is
   refused (`tx_guard_set_rx_page(1)`, `kit_disc.c:35`). The app gives the
   listener back when its page closes, which lifts the block
   (`voc_link_listen(0)`). The reload would reset tx_guard anyway, but the
   apps release it on the page's `.closed` so the block never outlasts the
   page.

## The ways out

| Way out | What happens | Receive after |
|---|---|---|
| EXIT key / console `exit` | `app_leaving` (cleanup, hand-back, log), knobs to settings, `radio_tx_force_off`, reload BOOT→APP | ShackBox restarts; receive restored by its own startup + the launch block. `app_kit.c:386`,`:414` |
| POWER held 1 s | `switching_off()` (Wi-Fi off), log saved, `power_off()` | radio off; next power-on is a cold start. `app_kit.c:197` |
| Crash / hang (watchdog) | `rtos_recover` → `start_boot` → **BOOT.BIN in remote mode**, not ShackBox | **not automatic** — same as a ShackBox crash; the operator restarts. `rtos/watchdog.c:9`,`:124`; `app_kit.h:44`. Pre-existing, see "Reported" |
| Card pulled out | `start_boot_home()` cannot load BOOT.BIN → stays in the app, which keeps receiving; the page shows "BOOT.BIN could not be loaded"; EXIT retries when the card is back | receive continues in the app; restored once the card returns. `app_kit.c:414`–`416`, `kit_page.c:185` |
| A second app opened from it | there is no app→app launch in the tree (no `launch_out_begin`/`handover` outside the kit); an app EXITs to ShackBox, and ShackBox launches the next | same as EXIT, then ShackBox's own launch |

## Per-app table

Columns: **Change** = what it touches beyond plain tuning; **Restored** =
where (central reload unless noted); **keep_tune** = ShackBox comes back where
the app left the receiver (1) or where it was before (0).

| App | keep_tune | Change beyond tune | Restored (file:line) | Gap |
|---|---|---|---|---|
| XARA | 0 | ARQ modem (gen_tx, bench-locked) | reload; `radio_tx_force_off` app_kit.c:413; closable app_kit_exit xara_app.c:82 | none |
| HAMCLOCK | 0 | screen only; reads WORLD.MAP/stations from card | reload; closable hamclock_app.c:43 | none |
| MAP | 0 | screen only; reads map/stations from card | reload; closable map_app.c:41 | none |
| FREEDV | 0 | FreeDV mode (gen_tx, bench-locked) | reload; closable fdv_app.c:82 | none |
| JS8 | 0 | JS8 rx/tx (gen_tx, bench-locked) | reload; closable js8_app.c:147 | none |
| WEFAX | 0 | rx-only decoder (16 kHz feed) | reload; closable wefax_app.c:126 | none |
| JT9 (weak) | 0 | rx-only decoder (16 kHz feed) | reload; closable weak_app.c:134 | none |
| CWSKIM | 0 | rx-only skimmer (16 kHz feed) | reload; closable cwskim_app.c:175 | none |
| AWARDS | — | screen only; reads ADIF logs | reload; page shell | none |
| NAVTEX | 1 | tunes; rx decoder | reload + hand-back navtex_app.c:66; page shell | none |
| ACARS | — | AM rx decoder | reload; page shell | none |
| FOX | 1 | ATT/RF-gain, GPS track to card | reload (radio_init resets ATT); hand-back fox_app.c:32 | none |
| SAT | 1 | tunes (Doppler) | reload + hand-back sat_app.c:21 | none |
| MORSE | — | side tone/paddle (rx only, no keying) | reload; page shell | none |
| POCSAG | 0 | **discriminator**; tunes | listener given back pocsag_ui.c:520 → pocsag_rx.c:257; radio restored pocsag_ui.c; reload | none |
| AIS | 0 | **discriminator**; tunes | listener given back ais_ui.c:616 → ais_rx.c:214; reload | none |
| DPMR | 0 | **discriminator** + voice | listener given back dpmr_ui.c:294 → dpmr_rx.c:190; reload | none |
| CUBESAT | 1 | 1200 BPSK rx (16 kHz feed) | reload + hand-back cubesat_app.c:87 | none |
| PACKET | 1 | **discriminator** | listener given back packet_ui.c:315 → packet_rx.c:115; reload | none |
| HELL | 1 | tx page (gen_tx, bench-locked) | reload + hand-back hell_app.c:80 | none |
| ARDOP | 1 | tx session (gen_tx, bench-locked); session ended first (card_busy) | reload + hand-back ardop_app.c:51 | none |
| WINLINK | 1 | **Wi-Fi** + ARDOP tx; password forgotten | leave wl_app.c:60 / off wl_app.c:71; reload + hand-back | none |
| WLGW | 1 | **Wi-Fi** (gateway list) | leave wlgw_app.c:55 / off :56; reload + hand-back | none |
| P25TRUNK | 0 | **discriminator** (trunk follower) | listener given back p25t_ui.c:307 → p25t_run.c:326; reload | none |
| WEATHER | — | **Wi-Fi** (NWS/SWPC) | leave weather_app.c:42 / off :43; reload | none |
| DXC | — | **Wi-Fi** (telnet cluster) | leave dxc_app.c:90 / off dxc_app.c:101; reload | none |
| OLIVIA | 1 | tx page (gen_tx, bench-locked) | reload + hand-back olivia_app.c:76 | none |
| PSK | 1 | tx page (gen_tx, bench-locked) | reload + hand-back psk_app.c:66 | none |
| RTTY | 1 | tx page (gen_tx, bench-locked) | reload + hand-back rtty_app.c:74 | none |
| SSTV | 1 | tx page (gen_tx, bench-locked) | reload + hand-back sstv_app.c:83 | none |
| PROP | 0 | screen only (never tunes) | reload prop_app.c:47 | none |
| ROUTE | 1 | tunes (a repeater row) | reload + hand-back route_app.c:49 | none |
| MESSAGES | — | screen only; forms to card | reload; page shell | none |
| NETS | 1 | tunes (a net) | reload + hand-back nets_app.c:79 | none |

**No gaps found.** Every app that keeps the module leaves it on both exit
paths; every discriminator app gives the listener back when its page closes;
every app is closable (a page app on `kit_page_shell`, or it calls
`app_kit_exit`). Because closing is a full reload, receive is restored by
ShackBox's own startup regardless of what the app did to the radio.

## The host test

`firmware/tools/test_app_exit.py` (added to `firmware/src/Makefile`'s `test`
target). It reads `firmware/build.py` APPS, resolves each app's linked
sources from the Makefiles, and for every app checks:

- it is closable (`kit_page_shell` or `app_kit_exit`);
- if it links the Wi-Fi module (`wifi/wifi.c`), it sets `app_def.leaving`
  (→ kit_wifi_leave) **and** `app_def.switching_off` (→ kit_wifi_off);
- if it listens on the discriminator (`apps/kit/kit_disc.c`), it is a page
  app whose close gives the listener back (`voc_link_listen` with a null
  listener).

Running over the whole list means a **new app is checked by itself** — a new
Wi-Fi app that forgets to leave the module, or a new discriminator app that
never lifts the keying block, fails the test. It reads source only and names
no transmit path. Embedded self-checks give the predicates teeth, and a
throwaway edit (removing WEATHER's `switching_off`) was confirmed to make the
test fail, then reverted.

## Reported, not fixed (transmit / hook / watchdog — out of this branch)

- **Crash or hang leaves the radio in BOOT.BIN's remote mode, not
  receiving.** `rtos/watchdog.c` recovers a faulted or hung app into
  BOOT.BIN's console (`start_boot`), exactly as it does for a ShackBox crash;
  the hook starts a card program only after a POWER press, so the operator
  must restart to get receive back. This is the existing fault behaviour, not
  an app regression, and changing it would touch the watchdog and the hook.
  Flagged for Bruce; not changed here.

## Bench list (receive only; no transmit in any step)

Do these with the radio on an antenna or a signal you can hear. For each app:
note the frequency/mode before, open the app, then close it each way and
confirm the radio receives again (S-meter moves, audio, scope sweeps).

1. **EXIT key.** Open each app (MENU > DIGITAL tiles, or `ui open NAME`).
   Press EXIT. ShackBox should come back and receive: for a plain app
   (ACARS, AWARDS, MESSAGES, PROP, HAMCLOCK, MAP) on the frequency/mode you
   left; for a tuning app (NAVTEX, SAT, FOX, ROUTE, NETS, the tx pages) where
   the app left the receiver.
2. **POWER key.** Open an app, hold POWER ~1 s: the radio powers off. Power
   on again: cold start, receiving.
3. **Wi-Fi apps (WEATHER, DXC, WLGW, WINLINK).** With Wi-Fi joined, open the
   app, let it connect, then EXIT. ShackBox should rejoin Wi-Fi within a few
   seconds without a module error in the log (watch for `-4110` / "did not
   start"). Repeat with POWER-off instead of EXIT, then power on. Then EXIT
   while it is still connecting (before it joins) and confirm the same.
4. **Discriminator apps (POCSAG, AIS, DPMR, P25TRUNK, PACKET).** Open the
   app (it tunes and listens; keying is refused meanwhile). EXIT. Confirm
   the radio is back on the previous frequency/mode and receives, and that
   keying is allowed again (e.g. the TX-OK state on a normal page).
5. **Card pulled.** Open an app, pull the SD card, press EXIT: the app should
   stay up (page shows "BOOT.BIN could not be loaded") and keep receiving,
   not freeze. Reinsert the card and EXIT again: ShackBox comes back.
6. **Crash path (optional, expected to need a restart).** If a crash can be
   forced, confirm the radio drops to BOOT.BIN's console (not ShackBox) and a
   restart brings receive back — the known behaviour above.
7. **Second app.** Open app A, EXIT to ShackBox, open app B, EXIT. Receive
   should be fine after each.

## Tests run on this branch

- `python3 firmware/tools/test_app_exit.py` (from `firmware/src`):
  **34 apps, 4 on Wi-Fi, 5 on the discriminator; 192 checks, 0 failed.**
- Teeth check: WEATHER's `switching_off` removed by hand → the test FAILED
  with the WEATHER Wi-Fi message; reverted (`git diff` clean).

## Not run here (no ARM toolchain / library on this machine)

`arm-none-eabi-gcc` and the `shackbox-modes` library are not present, so the
ARM build (`python3 firmware/build.py`), `make -C firmware/src test` (it
compiles the C host tests), the simulator's all-pages test,
`test_tx_paths` and `test_stack_depth` were **not run** on this machine. This
branch adds only a Python test, its one-line registration in the Makefile
`test` target, and this doc; it changes no C source, no Rust, and no transmit
path, so those checks are unaffected by the change, but a check that did not
run is not a pass.
