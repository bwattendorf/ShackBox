# cloud/b4-dxc: DX CLUSTER app (DXC.BIN)

Branch `cloud/b4-dxc`, from `origin/beta4`. Item 10 of
`docs/cloud/BETA4_APPS.md`: a card app that shows DX spots from a telnet
cluster over Wi-Fi. **Receive only. Not tried on a radio.**

The DX cluster *library* (`crates/dxcluster`, its C interface
`include/shackbox_dxc.h` / `sbx_dxc_*`) was already in the branch, built and
tested, from the earlier `cloud/dx-cluster` work (see
`docs/cloud/dx-cluster.md`). This branch adds the firmware **page app** that
the library's "Not done" note asked for: the screen, the telnet client that
feeds `sbx_dxc_feed`, the filters and the needed-mark plumbing.

## What it does

MENU > DIGITAL > DX CLUSTER (`DXC.BIN`, a kit page app on
`apps/kit/kit_page.h`):

- **Off by default.** Nothing connects until the operator types a server.
  SETUP > SERVER opens the keyboard to type a cluster host (or `host:port`;
  port 7300 assumed). The page says plainly that the operator's call
  (SET > My Station) is sent as the login — the **only** byte ever written
  to the socket. CONNECT opens the telnet link over the kit's Wi-Fi
  (`kit_wifi.h`, one `wifi/tcp_stream.h` stream, plain TCP); on OPEN the
  login line is sent once (and once more after 6 s if nothing arrived); the
  bytes read are fed to `sbx_dxc_feed`. Telnet IAC negotiation bytes are
  stripped before the parser sees them and are not answered.
- **The list** (newest first): `*`-mark, DX call, frequency, comment, mode,
  continent, age. A row TUNEs the main receiver to the spot (`kit_rx_tune`,
  CW/USB/LSB by mode) and ShackBox comes back there (`keep_tune`). Nothing
  keys.
- **Filters:** BAND, MODE, CONTINENT keys cycle; saved in the app's file.
- **Solar:** the last WWV/WCY line's SFI / A / K is shown.
- **Needed marks:** when a worked list is loaded, spots whose DXCC
  entity/band/mode is not worked are green with a `*`; NEED (in SETUP) then
  shows only those. The worked list is empty by default (so nothing is
  mis-marked); it is filled for now by the console `dxc worked <dxcc>`
  (a link to the live QSO log is a follow-up — see "Not done").
- **Console:** `dxc` (status), `dxc feed <line>` (feed a line straight to
  the parser — a quick try with no server, receive only), `dxc worked
  <dxcc> [band] [mode]`, and `wifi` (state). None transmit.
- **Everything in English and Japanese** (`DXC_*` and `NAV_DIGI_DXC*` keys).
- A missing `DXC.BIN` shows the tile dimmed ("not installed"); the page
  never shows a dead key. A missing/empty/bad `DXC.TXT` falls back to the
  defaults (no server), never a crash.

## Screens (simulator)

`tools/test_sim_apps.py --only DXC` passes (21 checks, 0 failed: the page
builds, `ui page` names it, the shots are not blank, nothing is off the
screen, EXIT hands back). Looked at by eye (the fake library
`src/sim/fake_dxc.c` gives canned spots):

- the start page: "No server: SETUP to type a DX cluster, then CONNECT".
- the list after `dxc feed`: five spots (JA1XYZ 20 m FT8 AS, G3ABC 40 m CW
  EU, EA8ABC 15 m SSB AF, PY2ABC 10 m FT4 SA, VK2ABC 30 m CW OC) and
  "SFI 140  A 8  K 2".
- after `dxc worked 223`: G3ABC (EU) plain, the other four green with `*`.
- SETUP: server/login line, SERVER / NEED / FORGET / DONE keys.
- the SERVER keyboard: "Type the DX cluster: host or host:port".

All text fits and every key is fully on the screen.

## Files

New app (`src/apps/dxc/`): `dxc_app.c` (the `app_def`, Wi-Fi lifecycle, the
console), `dxc_ui.c`/`.h` (the page), `dxc_net.c`/`.h` (the telnet client,
the library's work, the status), `dxc_cfg.c`/`.h` (the DXC.TXT settings).
`src/include/shackbox_dxc.h` is the library header, copied in beside the
other `shackbox_*.h`. Simulator: `src/sim/fake_dxc.c` (a stand-in for
`sbx_dxc_*`), `sim/scripts/app_dxc.txt`. Test: `src/tests/test_dxc_cfg.c`.

Settings file on the card: `\SHACKBOX\CONFIG\DXC.TXT` (`SDF_DXC`, a plain
`KEY=VALUE` text file: HOST, PORT, BAND, MODE, CONT, NEED).

## Kit calls and settings added

- **No new kit call.** The app uses the existing kit: `kit_radio.h`
  (`kit_rx_tune`, `kit_rx_get`, `kit_mode_name`), `kit_wifi.h`
  (`kit_wifi_*`, `kit_net_get`), `kit_page.h`, `app/cfg_file.h`,
  `wifi/tcp_stream.h`, `settings.h` (read only: the call).
- **No new SETTINGS.BIN byte.** The app keeps its own card file; the only
  shared-store change is one new `enum sdp_file` entry (`SDF_DXC`) for that
  file and `SDP_APP_DXC` for `DXC.BIN`.
- Shared lists (one "Register DXC" commit): `firmware/build.py` APPS,
  `apps/pages.mk`, `app/app_tiles.c`, `app/menu_nav.c`/`.h` (the mode row,
  the DIGITAL "More" tile, `MENU_DIGI_N` 44 -> 45, the name), the icon
  (`I_DXC` in `app/menu_ui.c`), `fs/sd_paths.{h,c}`, the language files
  (`en.txt`, `ja.txt`, `apps.txt` + the generated `str_id.h`, `str_en.c`,
  `lang/str_en_base.c`).

## Test results (this machine)

Ran and passed:

- `cargo test -p dxcluster --release` — 36 tests, 0 failed.
- `crates/shackbox-ffi/c` `test_dxc` (the C interface end to end) — PASS.
- `cargo fmt --check` — clean. `cargo clippy -p dxcluster -p shackbox-ffi
  --all-targets -- -D warnings` — clean. `cargo build -p shackbox-ffi
  --target armv7a-none-eabihf --release` — builds (the FFI, dxc included,
  compiles for ARM).
- `make -C firmware/src sim` — builds clean (DXC-sim links; no warning in
  any `apps/dxc/*` or `sim/fake_dxc.c`).
- `tools/test_sim_apps.py --only DXC` — 21 checks, 0 failed.
- Host C tests: `test_dxc_cfg` — 44 checks, 0 failed; `test_menu_nav` —
  6710 checks, 0 failed (the `MENU_DIGI_N` 45 and a new DX CLUSTER back-nav
  check); `test_menu_tiles` — 461, 0 failed (tile, icon and section);
  `test_sd_paths` — 193, 0; `test_app_port` — 48, 0 (no driver/register/
  Wi-Fi-module name in the app); `test_lang` — 1085, 0 (ja.txt fully
  translated, printf conversions match); `test_tx_paths` — 52604, 0 (no
  transmit path added).

Did **not** run on this machine (said plainly, not a pass):

- `python3 firmware/build.py` (the ARM firmware with all apps) — there is
  no `arm-none-eabi-gcc` cross C toolchain here, so the firmware C cannot
  be built for the radio. The FFI (Rust) builds for ARM; the firmware C
  builds for the host (the simulator).
- `tools/test_stack_depth.py` and the gui-stack check — they read the
  built ARM `.elf`, which needs the ARM build above.
- `cargo test --workspace --release` and `make -C firmware/src test` whole
  — too large to finish in the time here; the dxcluster/ffi tests and the
  individual host tests above were run instead. No Rust was changed by this
  branch, so the rest of the workspace is as it was on `beta4`.

## Not done

- **Not tried on a radio.** The telnet link, the login, the Wi-Fi path and
  the TUNE have only run in the simulator (where Wi-Fi is "no network" and
  the spots come from `dxc feed`). The ARM build and the stack-depth check
  could not run here (no cross C toolchain).
- **The worked list for the needed marks** is set by hand (the console)
  for now. Building it from the operator's QSO log is left to the firmware
  (it ties into the logbook and the station-info work, issue #130); the
  app is ready for it (`dxc_net_worked_add`, and the mark is only shown
  once a worked list is loaded).
- **Memory and stack not measured** (no ARM build). The library's work is
  a fixed 16 KB static buffer in the app (the library needs ~12 kB); the
  app checks `sbx_dxc_work_size()` fits at start and shows a plain message
  if not.

## To test on the radio

1. Put `DXC.BIN` in `\IC-705\APPS`. Set your call (SET > My Station) and
   Wi-Fi (`WIFI.TXT`).
2. Open MENU > DIGITAL > DX CLUSTER. With no server it says so; with
   `DXC.BIN` missing the tile is dimmed.
3. SETUP > SERVER, type a public DX cluster (host, or host:port). DONE,
   then CONNECT. Check it joins, sends the call once, and spots fill the
   list. Confirm nothing else is written to the server (a packet capture:
   only the call line out).
4. Cycle BAND / MODE / CONTINENT; confirm the list filters and the choice
   survives EXIT and re-open (read from `DXC.TXT`).
5. Touch a spot; confirm the receiver tunes there and nothing keys
   (Transmit stays OFF), and EXIT comes back on that frequency.
6. Confirm a WWV/WCY line shows SFI/A/K; confirm a dropped Wi-Fi or a
   server close shows a plain message, never a hang.
7. `dxc feed <line>` over USB with a known spot line; confirm it appears.
