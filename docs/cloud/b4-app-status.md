# b4-app-status: the battery and Wi-Fi on a card app's status bar

Branch `cloud/b4-app-status`, from `beta4`. Not tried on a radio.

## What it does

A card app that fills the screen (the apps built on the kit's page shell,
`apps/kit/kit_page.c`: NAVTEX, ACARS, FOX, SAT, MORSE, POCSAG, AIS, DPMR,
WEATHER, WLGW, and the transmit-page apps) draws the same status bar as
ShackBox's main screen (`ui/status_bar.h`). Before this change the bar
showed the battery as **"--"** and no Wi-Fi sign, because `kit_page.c`
hardcoded `batt_pct = -1` and set no Wi-Fi field, and nothing in the app
runtime polled the charger.

Now the bar shows the real values, the same way `app/radio_ui.c` does on
the main screen:

- **Battery**: the charge (a percentage or four bars per SET > Battery), a
  bolt while charging, amber low, a red cross with no battery, and the
  power source (DC / USB) after it.
- **Wi-Fi**: the module's state (joining / connected with 1–3 arcs /
  failed) for an app that uses Wi-Fi (e.g. WEATHER). An app that links no
  Wi-Fi draws no sign, as before — not a guess.

Bluetooth is still not shown in an app (nothing pairs there).

## Why it was broken (found in `firmware/src/apps/kit`)

Two causes, both in the kit:

1. `kit_page.c`'s `status()` set `.batt_pct = -1` outright and never set
   the `wifi` fields of `struct ui_status`.
2. Even if it had read the charger, `charger_percent()` returns `-1` until
   the charger has been polled twice (`charger.polls >= 2`), and the card
   app runtime (`apps/kit/app_kit.c`) never called `charger_poll()`.
   ShackBox's `app/main.c` polls it once a second; the app kit did not.

## The fix

New file `apps/kit/kit_status.c` (+ `kit_status.h`), lvgl-free, linked into
every app through `KIT_SRC`:

- `kit_status_battery(struct ui_status *s)` — fills the battery fields from
  `drivers/charger.h` (percent, no-battery, charging, four-bars from SET,
  the low blink, the power source), exactly as `radio_ui.c`'s
  `battery_state()`.
- `kit_status_net(struct ui_status *s)` — **weak** default: Wi-Fi OFF, no
  bars. `apps/kit/kit_wifi.c` (linked only for a Wi-Fi app) gives the
  **strong** version, which reads `wifi_status()` and maps the state and
  RSSI to the bar, as `radio_ui.c`'s `icon_states()`. This mirrors the
  weak/strong pattern `kit_wifi.c` already uses for its network stand-ins.

`apps/kit/kit_page.c` now calls both helpers in `status()` instead of the
hardcoded `-1`.

`apps/kit/app_kit.c` polls the charger once a second in the gui task, as
`app/main.c` does, so `charger_percent()` has a reading. It reads only the
one `charge_off` byte with `SETTINGS_FIELD` (not the 960-byte settings
struct) to keep the gui task's stack unchanged.

The screen simulator's app runtime (`sim/sim_app.c`) polls the made-up
charger too, so a card-app sim shows the battery.

Nothing added touches transmit: no `tx_guard`, power cap, SWR trip, PA
protection, band plan or watchdog change; no new way to key. The charger
is receive-side housekeeping (charging the pack while on, reading its
voltage), the same code `main.c` already runs.

## Files

- `firmware/src/apps/kit/kit_status.c`, `kit_status.h` — new.
- `firmware/src/apps/kit/kit_page.c` — `status()` fills battery and Wi-Fi.
- `firmware/src/apps/kit/kit_wifi.c` — the strong `kit_status_net`.
- `firmware/src/apps/kit/app_kit.c` — once-a-second `charger_poll` in the
  gui task.
- `firmware/src/sim/sim_app.c` — the sim polls the charger.
- `firmware/src/Makefile` — `kit_status.c` in `KIT_SRC`; the new host test.
- `firmware/src/sim/sim.mk` — `kit_status.c` in `SIM_KIT`.
- `firmware/src/tests/test_kit_status.c` — new host test.

## Kit calls and settings added

- Kit: no new kit call. The helpers are part of the kit's page shell.
- Settings: none added. Reuses the existing `charge_off` (SET > Charging)
  and `batt_bars` (SET > Battery) bytes. No new `SETTINGS_MAP.md` byte.

## Tests

Failing-first host test `test_kit_status` (16 checks): the battery follows
the charger's reading (not "--"), the DC/USB/battery source maps to
`UI_PWR_*`, the low-battery blink is off the clock, and the weak
`kit_status_net` default is `UI_WIFI_OFF`. Confirmed it fails before the
fix: against a pre-fix `kit_status.c` (battery hardcoded `-1`, Wi-Fi left
untouched) **9 of its 16 checks fail**; against the fixed file all 16 pass.

Ran on this machine (PC only, no radio, no arm-none-eabi toolchain):

- `make -C firmware/src test` (host gcc): **test_kit_status 16/0**; the
  directly-affected tests pass — kit_ui 38/0, kit_ui_plain 32/0, kit_radio
  114/0, app_tiles 521/0, apps 273/0, menu_nav 6590/0, batt_low 79/0,
  launch 60433/0. The only failing tests are **environment-only, not from
  this change**: the FAT/card-image tests (test_fat, test_transfer,
  test_replay, test_log_card, test_settings, …) fail with "mkfs.vfat made
  an image" because `dosfstools`/`mtools` are not installable here, and
  test_card_check / test_bug_report fail to link because the Rust host
  library `libshackbox_modes.a` was not built here.
- The screen simulator built for every card-app page (`make -f sim/sim.mk
  sim`), **RC 0**, with `kit_status.o` linked into every one.
- `python3 tools/test_sim_all_pages.py`: **1150 checks, 0 failed** — every
  page opens, no crash, no blank, no layout overflow.
- A card-app sim shot (NAVTEX) now shows the battery and source
  (`[66] USB`, the simulator's made-up pack) where it was "--" before; the
  Wi-Fi sign is absent because the simulator makes Wi-Fi up as off and does
  not link `kit_wifi.c` (so the weak default runs).
- The added code was syntax-checked against the real `wifi.h`,
  `status_bar.h`, `charger.h` and `settings.h`.

## Checks that did NOT run here (no toolchain / library)

A check that did not run is not a pass:

- The ARM build `python3 firmware/build.py` (no `arm-none-eabi-gcc`), so
  the real `app_kit.c` / `kit_wifi.c` objects and `test_stack_depth` /
  `test_tx_paths` (which read the ARM ELF) were not run. The `app_kit.c`
  change adds only a few bytes to one gui-task stack frame (an `int` and a
  `uint8_t`, not a settings struct) and no transmit path, so neither check
  should regress, but they were not run.
- The FAT/card-image host tests (need `mkfs.vfat` + `mtools`).
- `cargo test --workspace --release`, clippy, `cargo fmt --check`: no Rust
  crate was changed, so these are unaffected, but the full Rust suite was
  not run here.
- Japanese text / `fit` for every screen beyond the all-pages run.

## To test on the radio

1. Build and load the card (`python3 firmware/build.py`, put over USB).
2. Open a card app that fills the screen — e.g. MENU 2 > DIGITAL > NAVTEX.
   The status bar should show the battery and source (a percentage or
   bars, DC/USB), matching the main screen, not "--".
3. Run on battery, then DC, then USB: the icon and source follow.
4. Let the pack run low: the battery goes amber, then blinks at 5 % and
   under, as on the main screen.
5. Open WEATHER with Wi-Fi joined: the Wi-Fi arcs show while the app runs.
   Open a non-Wi-Fi app (NAVTEX): no Wi-Fi sign.
6. Confirm charging still behaves as SET > Charging (Power ON) says while
   an app is open (the CHARGE LED), the same as on the main screen.
