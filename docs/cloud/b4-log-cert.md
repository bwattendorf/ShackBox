# cloud/b4-log-cert — loading a ham's own LoTW certificate onto the radio

Work order: docs/LOGGING_DESIGN.md B5 ("Loading the ham's own certificate
onto the radio"). Branch `cloud/b4-log-cert`, based on `beta4`, now merged up
to `origin/cloud/b4-rc-next` (the one logbook landed there and the cert app
needs the current base).

**Not tried on a radio. Made-up certificates only (Q-prefix calls, a
"ShackBox TEST CA" authority). No real certificate, key, call or password
was used, stored or sent anywhere. Nothing here transmits or can transmit.**

## What is done (on this branch)

All of it is the backend and the "doors": the pure decision logic, the web
upload gate, the browser-side file check, and the places a certificate or a
password must never leak out. The crypto and the file formats are the
`tq8` crate's (already on the base, `crates/tq8`, FFI
`crates/shackbox-ffi/include/shackbox_tq8.h`): PKCS #12 reading, the cert's
public fields, and sealing/opening the private key.

| Piece | Files | What it does |
|---|---|---|
| Certificate screen decisions | `firmware/src/app/cert_logic.c/.h` | The message for each wrong file (`.tq6`, `.tq5`, a gzip/backup, `.pem`, old-format `.p12`, no-password, unknown), the date state (ok / expired / not-yet / no-date), the renewal level, which of several certificates signs a contact (B5.4/B5.5). |
| Flow decisions (new, this run) | `firmware/src/app/cert_flow.c/.h` | On top of `cert_logic`: the step-4 "is this your certificate?" warnings as a bitmask (expired **blocks**; not-yet / no-date / other-call / non-ARRL / replace are notes), which row a certificate draws on the CERTIFICATES list and its renewal "!", and whether a renewal note is due (30 days, expiry included). |
| Web upload window + RAM buffer | `firmware/src/wifi/cert_recv.c/.h` | The radio takes a `.p12` from the `/cert` page ONLY while the LOAD screen is open (a 5-minute window, one file, 16 kB max, held in RAM, never written to the card); otherwise "closed" (B5.1). |
| The browser-side check + page | `firmware/src/wifi/cert_page.html`, `firmware/tools/test_cert_page.js` | The upload page refuses a passphrase-less `.p12` in the browser before any byte leaves, and never carries the passphrase. |
| Door: `get` never sends a certificate | `firmware/src/remote/transfer.c` | The console/USB `get` and the Wi-Fi log read refuse `CONFIG\TQ8\*` and any `*.P12` (B5.7). |
| Door: bug bundle + backups | `tools/bug_scrub.py`, `tools/test_bug_scrub.py`, `docs/BACKUP.md` | A bug bundle that holds a `.p12`/`.sea`/`.crt` fails the scrub; the backup note warns the sealed file in a card copy is as private as the `.p12`. |

### Tests that actually ran, with their result lines

Host tests (`gcc`, `make -C firmware/src test`; this session has no
`mkfs.vfat`, so the many FAT/card tests that build a FAT image did not run —
see below):

```
test_cert_logic   65 checks, 0 failed
test_cert_flow    36 checks, 0 failed     (new this run)
test_cert_recv    2035 checks, 0 failed
test_build_apps   97 checks, 0 failed
test_tx_paths     66930 checks, 0 failed  (transmit paths as strict as before)
test_stack_depth  151 checks, 0 failed
```

Python / node, run on their own:

```
tools/test_bug_scrub.py   all bug_scrub tests passed
tools/test_cert_page.js   30 checks, 0 failed
```

Simulator, every page the radio's `ui open` knows (merge did not break any
page):

```
test_sim_all_pages  1377 checks, 0 failed
```

`cert_flow` is pure logic (no LVGL, driver, card or radio state), host-tested
like `cert_logic`, so it ports with the radio. It is the logic the
CERTIFICATES screens will drive; it is NOT yet linked into any firmware
target (the app that would use it is not built — see below), so the ARM
build does not compile it yet.

## What is NOT done

The **LOG SEND card app itself and its six CERTIFICATES screens are not
built** (docs/LOGGING_DESIGN.md B5.4). That is the large remaining piece and
it was not finished in this run. Specifically still to build:

1. The `LOGSEND` page app: `firmware/src/apps/logsend/` (an `app_def` on the
   kit page, like `apps/prop` or `apps/wwv`), with the six LVGL screens:
   the CERTIFICATES list (screen 0), LOAD NEW where-is-the-file (1), the
   file look (2), the TQSL-password keyboard (3, radio-only field), the
   "is this your certificate?" confirm (4), the station location (5), and
   seal (6) / DONE. The list and confirm screens are driven by the finished
   `cert_flow`; the file look by `cert_file_message`; the password and seal
   by the `tq8` FFI (`sbx_tq8_p12_info`, `sbx_tq8_seal`, `sbx_tq8_open_seal`);
   the web way by `cert_recv`.
2. The on-card certificate store: read/add/remove `\SHACKBOX\CONFIG\TQ8\Cn.CRT`
   (public fields + location-profile name) and `Cn.SEA` (the sealed key),
   up to 8, with REMOVE and REPLACE overwriting the old file's bytes with
   zeros before deleting (B5.3, B5.5, B5.7). Host-testable with `host_card`.
3. The "radio only" field mark (B5.7): the web keyboard refuses it and the
   screen pictures go grey while a password is typed. `cert_recv` and the
   `/cert` route exist; the field attribute and its enforcement in the web
   keyboard and `/screen` do not.
4. Registration in the shared lists (one "Register LOG SEND" commit, added
   lines only): `firmware/build.py` APPS, `apps/pages.mk`
   (PAGE_APPS/LOGSEND_PAGE/PAGE_INC), `app/app_tiles.c`, `app/menu_nav.c/.h`
   (its page id, its tile and section — "logbook/operating", its name, the
   MENU_DIGI_N count), `app/menu_ui.c` (its icon, the case ending in
   `break`), `fs/sd_paths.h`, `tests/test_menu_nav.c`, the simulator's page
   pickup, and the language files.
5. English and Japanese strings for every screen (`ui/lang/en.txt`,
   `ui/lang/ja.txt`, `apps.txt`, and the regenerated string tables).
6. Simulator pictures of each screen (the per-app `LOGSEND-sim` binary +
   `tools/test_sim_apps.py`), and the on-radio flow (B5.9's radio items).
7. The station-location step (5): profile, grid-from-GPS, the state/county
   lists for the entity. The logbook's LOCATIONS/LOCS.TXT is the base to
   build on; the glue is not written.

The B5.6 "ask for a certificate from the radio" and B5.8 "make a PIN worth
something" are explicitly later / owner questions and were not touched.

## Checks: what ran and what did not

- `make -C firmware/src test`: the cert tests above and `test_build_apps`,
  `test_tx_paths`, `test_stack_depth` pass (0 failed). The FAT/card/settings
  family (`test_fat`, `test_transfer`, `test_log_card`, `test_settings`,
  `test_qso_log`, …) **did not run**: they shell out to `mkfs.vfat` to build
  a FAT image and this session has no `dosfstools` (no install candidate).
  A check that did not run is not a pass.
- `cargo fmt --check`: reports an import-ordering nit in
  `crates/logbook/tests/record_fields.rs` and `crates/shackbox-ffi/src/{lib,logj_if}.rs`.
  This reproduces **identically on `origin/cloud/b4-rc-next` unchanged**, so
  it is pre-existing in the merged base (a rustfmt-version ordering
  difference), not from this branch, which changed no Rust.
- `cargo test --workspace --release`: did **not finish** in the session's
  time box — the workspace is ~130 crates and was still compiling in release
  at ~9.5 min. This branch changed no Rust; the base is
  `origin/cloud/b4-rc-next` unchanged.
- `clippy -D warnings`: not run to completion for the same reason (same
  release compile).
- `python3 firmware/build.py` (real-radio ARM build): the pinned
  `arm-none-eabi-gcc` was absent; `build.py` fetched it (9-2020-q2-update)
  and built. **All firmware C compiled for the radio with no error and
  `BOOT.BIN` linked (126908 bytes).** The final `APP.BIN` link **failed**
  only because the prebuilt ARM Rust modes library is not staged here
  (`~/shackbox-modes/target/armv7a-none-eabihf/release/libshackbox_modes.a`,
  or `$SBX_MODES_LIB`): "No such file or directory". Building that `.a` is
  the same ~130-crate release cross-compile (target `armv7a-none-eabihf`)
  that did not fit the time box. This is an environment gap, not from this
  branch; `cert_flow.c` is a host-test-only module and is not in the ARM
  source list, so this build would not compile it regardless.
- `test_sim_all_pages`: 1377 checks, 0 failed.
- `test_tx_paths`, `test_stack_depth`, `test_build_apps`: 0 failed (above).

## How to test on a radio (when the app is built)

B5.9's on-radio items, with a made-up certificate first: the whole flow both
ways in (web page and card); typing a 14-character passphrase on the touch
screen; the time to open the seal; power off at each step leaves no open key
on the card. Only then the owner's own certificate (B4.7). Nothing here is
to be run against the real LoTW service or with a real certificate.
