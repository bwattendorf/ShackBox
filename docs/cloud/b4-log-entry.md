# cloud/b4-log-entry: the one-touch entry card and the LOG keys

Branch `cloud/b4-log-entry`, from `origin/cloud/b4-rc-next` (merged, last at
9b18f202). Beta.4 logging, docs/LOGGING_DESIGN.md C1.3–C1.5.
**Nothing here was tried on a radio.** No LOG key keys the radio, changes a
transmit path, or covers or moves a transmit or stop key; `test_tx_paths`,
`test_gui_task` and `test_sim_qso` pass after every step.

The entry card itself (`qso_offer`, `qso_offer_from_radio`, the PATH preset,
the needed line, the band/class/dupe logic) landed earlier and is in
`origin/cloud/b4-rc-next`; this file covers the LOG keys this session added
on top of it.

## Done and tested in the simulator

### 1. Main screen LOG (SSB/AM/FM/CW and every DV mode)
A **LOG** tile at the end of the FUNCTION popup (`app/radio_ui.c`,
`F_LOG`). It calls `qso_offer_from_radio()` (the GUI task), which fills the
card from the radio now — mode, frequency, reports, PATH — and, for a DV
mode, the call from the last call received (`call_log_get(0)`). FM's eight
FUNCTION tiles plus LOG need a third row, so `ui/func_popup.*` `UI_FUNC_MAX`
went 8 → 12 and the popup now takes one to three rows.
*Tested:* `sim/scripts/qso_funckey.txt` taps FUNCTION > LOG in FM; the card
opens with `mode="FM"`. Pictures: `qso_funckey.png`, `func_fm.png` (three
rows), `func_usb.png`.

### 2. RX HISTORY LOG (and the call card)
A **LOG** soft key on the RX HISTORY list and detail pages
(`app/call_ui.c`): it builds the draft from the chosen past call (its call,
the frequency and mode it was heard on, the DV kind as the submode) and
opens the entry card. On the list it takes the DETAIL key's slot; a row
double-tapped still opens its detail, so nothing is lost. The **live call
card** is logged from the main screen's FUNCTION > LOG (it already fills the
call from the last call received), so there is no separate chip on the card.
*Tested:* `sim/scripts/qso_history.txt` — a made-up D-STAR call heard
(`dvheard K1ABC`), LOG tapped, the card filled `call="K1ABC"`
`submode="DSTAR"`. Picture: `qso_history.png`.

### 3. FT8 / FT4 at 73
When the FT8 sequencer finishes a contact (`sbx_ft8q_done_waiting`),
`app/ft8_ui.c` (`ft8_log_done_poll`, in `ft8_ui_update`, the GUI task)
offers it on the entry card filled with the call, grid, both reports and
the slot's frequency (dial + TX offset). A new **SET > Function "Log FT8
without asking"** (settings byte 900, `ft8_log_ask`, OFF by default and for
every older file) instead logs it at once with no card
(`sbx_ft8q_log_done`). The card carries an ADIF mode for data modes with no
`RADIO_*` (`qso_draft` `adif_mode`/`adif_submode`, used by
`qso_draft_mode`), so an FT8 contact logs `MODE=FT8`, not SSB.
*Tested:* the simulator serves a finished contact (console `ft8done`,
`sim/fake_modes.c`); `sim/scripts/qso_ft8.txt` opens FT8, triggers it, and
the card shows `call="K1ABC"` `mode="FT8"` `rst="-06/+02"` `grid="FN31"`.
Host: `test_qso_entry` (the `adif_mode` override), `test_settings` (byte
900, default 0, old files). FFI: `sbx_ft8q_result` / `sbx_ft8q_done_drop`
have a cargo test. Picture: `qso_ft8.png`.

### 4. CW skimmer LOG
The CW skimmer card app (`apps/cwskim/cwskim_app.c`) gets a **LOG** key that
logs the picked station (NEXT, `next_line.call`) as a CW contact through the
shared `kit_out_qso` helper. Receive-only; it keys nothing. (The "CW contact
helper" page the order also mentions is not in the build — there is no
`cwassist` firmware page; `app/cw_ui.c` is only the CW decoder.)
*Tested:* it compiles for the simulator and the ARM build; `test_label_fit`
(102 checks) confirms the six-key row fits. There is no full CWSKIM app
simulator (only the label-fit build), so the LOG was not driven end to end;
see "What is not done".

### 5. Card-app LOG infrastructure
`apps/kit/kit_out_qso(call, grid, mode, submode, rst_sent, rst_rcvd)`
(`apps/kit/kit_launch.c`) builds one ADIF record from what a card app knows
and the receiver's frequency, and hands it back through `kit_out_log`.
A card app has no clock the logbook trusts, so the record carries a fixed
placeholder `<QSO_DATE:8>00000000<TIME_ON:6>000000` at the start, and
ShackBox stamps the UTC when it saves (`app/apps.c` `log_stamp_time`, with
`qso_time_now`; an in-place overwrite of the same lengths). The app
simulator now prints each returned contact (`app LOG: …` in `sim/sim_app.c`)
so an app's LOG key can be checked end to end.
*Tested:* compiles for the simulator and ARM; the stamp and the helper are
covered indirectly by `test_apps` and `test_launch_tx` (which now stub
`qso_time_now`/`kit_rx_get`). The CW skimmer is the one app wired (above).

### 6. Japanese
Every added string is in `ja.txt` (`QSO_LOG=ログ`,
`MENU_LOG_FT8_NO_ASK=FT8を確認せず記録`). Pictures taken with a full
Japanese card (ja.txt → LANG.TXT, NotoSansSC → LANG.FNT), the simulator run
`-l -c <card>`: the FUNCTION LOG tile (ログ / 記録), the entry card
(交信を記録, コール, 記録/経路/詳細), the RX HISTORY LOG (受信履歴, ログ) and
the FT8 card. The SET > Function row renders from `ja.txt` + the generated
font (walked by `test_sim_all_pages`).

## Files of other work touched (lines)
- `app/radio_ui.c` — FUNCTION LOG tile (enum, `func_item`, `func_tapped`,
  `open_func_popup`, include): ~12 lines.
- `ui/func_popup.c` / `.h` — up to three rows: ~4 lines.
- `app/call_ui.c` — RX HISTORY LOG soft key + `log_sel`: ~30 lines.
- `app/ft8_ui.c` — `ft8_log_done_poll` + includes: ~45 lines.
- `app/menu_ui.c` — SET > Function row (`F_FT8_LOGASK` in the enum,
  `func_row`, `func_open`): ~15 lines.
- `app/qso_entry_logic.c` / `.h`, `app/qso_entry.c` — `adif_mode`/
  `adif_submode` on the draft and `qso_draft_mode`: ~25 lines.
- `app/apps.c` — `log_stamp_time` + `qso_time.h`: ~22 lines.
- `apps/kit/kit_launch.c` / `.h` — `kit_out_qso`: ~45 lines.
- `apps/cwskim/cwskim_app.c` — LOG key: ~12 lines.
- `sim/sim_app.c`, `sim/fake_modes.c`, `sim/sim_main.c`, `sim/label_fit.c` —
  the simulator's `app LOG` dump, the `ft8done` trigger and the
  `sbx_ft8q_*` stand-ins: ~70 lines.
- Register commits (shared lists only, added lines): language files
  (`QSO_LOG`, `MENU_LOG_FT8_NO_ASK`); `crates/shackbox-ffi/src/ft8q_if.rs`
  + `include/shackbox_ft8q.h` (`sbx_ft8q_result`, `sbx_ft8q_done_drop`).

## Settings bytes used
- **900** `ft8_log_ask` (from the free range `pad900`, now `pad901[23]`):
  SET > Function "Log FT8 without asking". OFF (0) by default and for every
  older file. Recorded in `firmware/docs/SETTINGS_MAP.md`. The only new
  settings byte.

## Kit calls / FFI added
- `kit_out_qso(...)` (app side, `apps/kit/kit_launch.h`).
- `sbx_ft8q_result(call, call_cap, grid, grid_cap, sent, rcvd)` and
  `sbx_ft8q_done_drop()` (`include/shackbox_ft8q.h`), read-only.

## Tests run (this environment)
- `make -C src test` (host): all of this branch's changes pass. The only
  failures are pre-existing and independent of it: `test_meter_draw` and
  `test_layout_mem` (status 86, an AddressSanitizer library-ordering quirk
  of this sandbox — they pass with `LD_PRELOAD=libasan.so`), and
  `test_relink` (a parallel-run race — it passes standalone, 23/0).
  `test_apps` 268/0, `test_launch_tx` 21/0, `test_settings` 13387/0,
  `test_qso_entry` 103/0 all pass.
- `python3 firmware/build.py` was not run directly; instead the real ARM
  build was done with `make all SBX_MODES_LIB=<armv7a lib> CROSS=arm-none-eabi-`
  after rebuilding the ARM `libshackbox_modes.a` (it carries the new FFI):
  APP.BIN links, 22 tasks 0 over their stack, gui 12116 bytes left, RAM
  margin ok. The card apps' own ARM build (CWSKIM.BIN …) was **not** built
  here (the laptop does the radio build); the kit and skimmer compile for
  the simulator and APP.BIN links the same `kit_launch.c`.
- `tools/test_tx_paths.py` 67969/0, `tools/test_gui_task.py` 18/0,
  `tools/test_sim_qso.py` 21/0, `tools/test_stack_depth.py` 151/0,
  `tools/test_sim_all_pages.py` 1377/0, `tools/test_label_fit.py` 102/0.
- `cargo test -p shackbox-ffi` 234/0; `cargo fmt -p shackbox-ffi --check`
  clean on `ft8q_if.rs` (the lib.rs mod-order and other fmt diffs are
  pre-existing on `origin/cloud/b4-rc-next`); `cargo clippy -p shackbox-ffi`
  no warnings in the changed code.
- `cargo test --workspace --release` was **not** run to completion (very
  slow; no other crate changed). Only `shackbox-ffi` was changed and tested.

## What was NOT tested
- Anything on a radio.
- The CW skimmer LOG end to end (no full CWSKIM app simulator; the key
  compiles and the row fits).
- The card-app log path end to end through a real card app's LOG key (only
  the skimmer is wired; the helper, the stamp and the `app LOG` dump are in
  place for it).
- The SET > Function row's Japanese text as a close-up screenshot (it
  renders from the font; only walked by the all-pages test).

## What is not done
- **Card-app LOG for the other apps (JS8, PSK, RTTY, Olivia, Hell, FreeDV,
  SSTV, XARA).** The shared helper (`kit_out_qso`) and the base time-stamp
  are ready; what each app needs is its own "current call" source, which
  differs a lot and is best decided and radio-tested with Bruce:
  - *FreeDV, JS8* carry a decoded call (FreeDV's text channel; JS8's QSO
    partner, like FT8) — a LOG key can pass that call, mode `FREEDV` /
    `MFSK`+`JS8`.
  - *PSK, RTTY, Olivia, Hell* are free-text keyboard modes with no
    structured partner; a one-touch LOG needs a call-selection affordance
    (e.g. the last callsign tapped in the RX text, which `stn_touch_text`
    already makes tappable but does not record). That is a cross-cutting
    change to `stn_touch` and each page, better done with radio testing.
    These are TX-capable apps, so the LOG key must sit clear of the TX/stop
    keys (check the screenshot and `test_tx_paths`).
  - *SSTV* has no callsign (a received picture); a LOG key would need the
    operator to type one.
  - *XARA* (Winlink) has a target call; a LOG key can pass it, but XARA has
    no clock, so it relies on the base stamp (the save time, not the press
    time).
  Each wires the same way: a LOG key in the app's key row → `kit_out_qso`
  with the call it knows; verify in the app simulator (`app LOG: …`) and the
  app's screenshot, and run `test_tx_paths` / `test_label_fit`.
- **The base stamp is at save (app-exit) time, not press time**, for apps
  with no clock. For a card app that logs mid-session and keeps operating,
  the stamped UTC can be minutes late (same day, so dupe/awards are fine).
  Page apps carry `rx_clock`, so a future refinement is to pass the app's
  own UTC into `kit_out_qso` and skip the placeholder.
- **Flags, award answers, uploads and the LOG app** are not in this order.

## Steps to test it on the radio
1. Build APP.BIN (laptop) and load it; no card-app rebuild is needed for
   steps 2–4.
2. **Main screen LOG:** on SSB/AM/FM/CW press FUNCTION, then LOG — the entry
   card opens from the radio; type a call, SAVE; confirm it is in the
   logbook (LOG.ADI). On a DV mode with a call received, the card is
   pre-filled with that call.
3. **RX HISTORY LOG:** receive a DV call (or use any history), open RX
   HISTORY, select a row, press LOG — the card opens filled from that call;
   SAVE and confirm.
4. **FT8 at 73:** run an FT8 QSO to completion; with "Log FT8 without
   asking" OFF the entry card appears filled (call, grid, -NN/+NN, the
   slot's frequency) — SAVE. Turn the setting ON and confirm the next
   contact logs with no card. Check the logged MODE is FT8 (not SSB) and the
   time is the slot's.
5. **CW skimmer:** build CWSKIM.BIN (laptop), open the skimmer, NEXT to a
   spotted call, press LOG — confirm a CW contact for that call lands in the
   logbook with the right frequency and the UTC stamped.
6. Confirm no LOG key ever keys the radio or changes Transmit, and the FT8
   setting survives a restart and a settings reset (OFF).
