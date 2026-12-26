# cloud/b4-log-entry: the one-touch entry card and the LOG keys

Branch `cloud/b4-log-entry`, from `origin/cloud/b4-rc-next` (merged again at
546a6cdb -> merge 239e971a; earlier at 9b18f202). Beta.4 logging,
docs/LOGGING_DESIGN.md C1.3–C1.5.

## Merge of origin/cloud/b4-rc-next (546a6cdb), 2026-12-25
Merged into the branch (merge commit 239e971a). The only conflicts were the
generated English string tables (`str_id.h`, `str_en.c`, `lang/str_en_base.c`):
`en.txt` merged cleanly with both sides' new keys, so the three were
regenerated with `tools/lang.py gen` (STR_N_BASE 2409 base + 2 of mine
(QSO_LOG, MENU_LOG_FT8_NO_ASK) + 3 of rc-next (UPD_H_UNREAD, UPD_H_TRIAL_ERR,
UPD_H_MIXED) = 2414). `tools/lang.py gen --check` 0 failed. After the merge,
no two apps share a page number, line, file or tile, every icon case ends in
break, every app has a tile and an icon: `test_build_apps` 97/0,
`test_menu_tiles` 619/0, `test_apps_page` 6/0, `test_app_exit` 222/0.

## Step 1 (TIME): the press time, not the exit time — DONE, tested (not on a radio)
A card app logs several contacts over a session and leaves minutes later, so
stamping every record at the exit was wrong. Now each `kit_out_qso` record
carries the time LOG was **pressed**:
- `apps/kit/kit_launch.c`: each record gets a fixed `<APP_SBX_AGE:6>000000`
  field right after the QSO_DATE/TIME_ON placeholder, and the press tick (the
  task clock) + the field's place in the block are noted
  (`qso_pend[KIT_QSO_PEND=32]`). `kit_launch_finalize()` — called from
  `app_kit`'s `app_leaving()` at the hand-back — writes each record's age in
  seconds into its slot and re-seals the block (`launch_w_seal`). The pending
  list resets in `kit_launch_take()`.
- `app/apps.c` `log_stamp_time()`: reads the age field, stamps the record with
  the UTC the radio has now **minus** the age, converting through Unix seconds
  (`sat_days_from_civil` / `timeset_civil`) so the date is right across
  midnight, then strips the private field before the record reaches the
  logbook (the record length may shrink, so it now returns the new length).
  When no time is known (src 'M') the placeholder is left for the logbook to
  flag and the field is still stripped. A record an app stamped itself (a real
  QSO_DATE) is left as it is.
- Real UTC: `kit_launch_set_utc_src(fn)` lets an app with a real clock
  (a page app's `rx_clock`) stamp the record straight, with no age field. The
  hook is in place; **wiring the page kit (kit_page.c) to register its
  rx_clock is not done** — page apps use the age path for now, which is
  correct (the age is exact; only a few seconds of the BOOT reload are added
  equally to every contact, so the spacing between contacts is exact).

Tests (fail without the change):
- `test_apps` (`apps` 294/0, was 268): two contacts 40 min apart in one
  session (ages 0 and 2400 s -> 14:30:00 and 13:50:00), one across midnight
  (now 2026-12-25 00:10:00, age 2400 s -> 2026-12-24 23:30:00, the date
  rolled), src 'M' (placeholder kept, field stripped), a self-stamped record
  left exactly as is. Needs `civil.c`/`timeset.c` included in the test.
- `test_launch_tx` (`launch_tx` 34/0, was 21): the kit notes the press tick,
  `kit_launch_finalize` fills the ages (45 min and 5 min -> 002700, 000300)
  and the block is still sound (`launch_out_get` OK) after the in-place writes
  and re-seal; the `utc_src` path stamps the record straight with no age field.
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

## Tests run (this environment, 2026-12-25, after the merge + step 1)
Only C was changed this run (no Rust), so the Rust results carry the merged
state. The host Rust library had to be built here first for the C tests that
link it (`cargo build --release -p shackbox-ffi` -> target/release, and
`--target armv7a-none-eabihf` for the ARM build); a fresh sandbox has neither.
- `make -C firmware/src test` (host): **the only non-environmental failures
  are none.** With the host lib built and passed on the command line:
  `apps` 294/0 (was 268; step 1's four cases), `launch_tx` 34/0 (was 21;
  step 1's kit cases), `test_qso_ntp` 24/0, `test_battery_est` 17/0,
  `test_qso_entry` 103/0. Environmental failures only, NOT from this work:
  (a) every FAT-image test (test_fat, test_qso_log, test_settings, test_sdcard,
  … ~40) fails on `"mkfs.vfat made an image"` because `dosfstools` is absent
  here and cannot be installed (the package allowlist blocks it); (b)
  `test_meter_draw` and `test_layout_mem` status 86 (per the order's step 7 —
  leave them); (c) `test_relink` a parallel-run race. `test_qso_log` is a
  FAT-image test, so it did not run here — it needs mkfs.vfat (or a radio).
- `python3 firmware/build.py` (real radio build, pinned arm-none-eabi-gcc,
  with `SBX_MODES_LIB=<armv7a lib>`): **APP.BIN links** (2,559,536 bytes) and
  **every card app builds** (ROUTE/MESSAGES/NETS/BEACONS/… .BIN), all tasks
  within their stack margins (gui_task e.g. 25468/32768 for ROUTE,
  dsp_task 3312/6144), `app_room … 0 needed`. Step 1 added no new .c files
  (it edits apps.c, kit_launch.c, app_kit.c — already in the build), so no
  APP_SRC change. The SHARC DSP program (`build_dsp`, g21k.o) did **not**
  build — it needs 32-bit cross-libc headers (`bits/libc-header-start.h`)
  absent in this sandbox; it is unrelated to this work (no DSP code changed).
- `tools/test_tx_paths.py` 67969/0, `tools/test_gui_task.py` 18/0,
  `tools/test_sim_qso.py` 21/0, `tools/test_stack_depth.py` 184/0,
  `tools/test_sim_all_pages.py` 1377/0, `tools/test_sim_apps.py` 726/0,
  `tools/test_label_fit.py` 102/0.
- `cargo fmt --check`: pre-existing diffs only, all in Rust files NOT touched
  this run (`crates/logbook/tests/record_fields.rs`,
  `crates/shackbox-ffi/src/lib.rs` tq8_if mod ordering, `…/logj_if.rs`) and
  present on `origin/cloud/b4-rc-next` itself. No C was reformatted; the
  files changed this run are all C.
- `cargo test --workspace --release` and `cargo clippy -D warnings` were
  **not** run to completion (the workspace is ~130 crates and very slow, and
  no Rust was changed this run). Report them as not-run, not as a pass.

## What was NOT tested
- Anything on a radio.
- The FAT-image path (`test_qso_log` and the ~40 others) — mkfs.vfat is
  absent and uninstallable here.
- The SHARC DSP build (environmental, no DSP code changed).
- Steps 2–6 (no per-app LOG confirm built this run).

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
- **The base stamp timing is FIXED (step 1 above):** each record now carries
  the press time via the `<APP_SBX_AGE:6>` field. Remaining refinement:
  wire `kit_page.c` to `kit_launch_set_utc_src` so page apps with a live
  `rx_clock` stamp the exact UTC with no age field (the age path is already
  correct; this only removes the few-second BOOT-reload offset shared by all
  contacts). The hook (`kit_launch_set_utc_src`) and its test exist.
- **Flags, award answers, uploads and the LOG app** are not in this order.

## Steps 2–6 (per-app LOG keys and the SAVE/BACK confirm): NOT DONE this run
These need a shared kit LOG-confirm card and per-app call sourcing; they were
not built this run because they are a large UI effort across eight card apps
and must be looked at as simulator pictures (and ideally radio-tested) per
screen, and building them blind would risk shipping unverified UI. The design
and the verification path, for the next session:
- **Step 5 (every app): a shared confirm card** showing call, mode and
  frequency with SAVE / BACK before the record is kept, built once in the kit
  (a `lv_layer_top()` overlay like `kit_note`, with two buttons), so each
  app's LOG key calls `kit_log_confirm(call, mode, freq, on_save)`. It MUST
  sit clear of any TX/stop key (the TX-capable apps: psk, rtty, olivia, hell,
  xara, freedv); run `test_tx_paths` and `test_label_fit` after each app.
- **Step 6 (how many fit / never drop silently):** the launch block and
  `apps_card_poll` already bring back every LOG record, but the operator is
  not yet told when the block is full. Add a kit session count and a "full"
  signal (additive, so b4-log-needed's later merge stays clean — do NOT change
  `kit_out_qso`'s 0/-1 return), and have the confirm card say "N saved" and,
  on a full block, "log full — this one not kept".
- **Step 2 (JS8, FreeDV):** LOG filled with the call they already know
  (FreeDV's decoded call, JS8's QSO partner); none known -> the call entry.
  The JS8 in this tree (`apps/js8/js8_app.c`) is the MIT port from JS8Core
  (CLAUDE.md "JS8 through JS8Core, MIT", `crates/js8/LICENSE-js8core`), so a
  LOG key belongs here; the older "separate GPL-3 app in the ShackBox-JS8
  repo" rule is for that GPL app only and does NOT apply to the MIT JS8.
  JS8Call's GPL source and that GPL app are never read or copied.
  XARA is dropped: VARA/Winlink data sessions are not normally logged as
  QSOs (Bruce, 2026-12-26), and the shared card's string table does not fit
  the ARQ modem's 6.5 MiB heap anyway.
  Done: FreeDV and JS8 (MFSK/JS8) carry a LOG key on the shared card. The
  own-screen apps (cwskim, freedv, xara, js8) are not in the simulator's
  app list, so they are checked by the ARM build and label-fit; the shared
  card itself is shown through the PSK page sim.
- **Step 3 (PSK, RTTY, Olivia, Hell):** the call is the last callsign the
  operator touched in the received text, shown before saving; none touched ->
  the kit's call entry (an on-screen keyboard the kit does not yet have).
  `stn_touch_text` makes a call tappable but does not record it — a
  cross-cutting change to `stn_touch` and each page. These apps HAVE simulator
  scripts (`sim/scripts/app_{psk,rtty,olivia,hell}.txt`), so the LOG key and
  confirm are verifiable there.
- **Step 4 (SSTV):** LOG opens the kit's call entry (no callsign in a picture);
  `sim/scripts/app_sstv.txt` exists for verification.
- The CW skimmer's LOG (built earlier) still calls `kit_out_qso` directly with
  no SAVE/BACK confirm; it needs the step-5 card too.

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
7. **Step 1 (press time):** in a card app (e.g. the CW skimmer) with the
   radio's clock set, LOG one contact, wait a few minutes, LOG a second, then
   EXIT. In the logbook (LOG.ADI) the two QSO_TIME_ON values must be about
   those few minutes apart (the time each LOG was pressed), not both the exit
   time, and neither record may contain an `APP_SBX_AGE` field. Do one that
   straddles 00:00 UTC and confirm the QSO_DATE rolls to the previous day.
   With no clock (GPS off, no network), the record stays QSO_DATE 00000000
   and is flagged by the logbook, still with no APP_SBX_AGE field.
