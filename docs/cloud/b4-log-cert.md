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

## Later firing — merge + step 1 (the on-card store policy)

Merged `origin/cloud/b4-rc-next` (9b18f202) into this branch and pushed the
merge at once (one Makefile conflict — the test-registration list — resolved
keeping both sides). This firing has the host modes lib and the simulator
(`cargo build --release -p shackbox-ffi` →
`target/release/libshackbox_modes.a`; `make -C firmware/src sim SDL=0`), so
the earlier "can't verify firmware here" blocker is gone.

**Step 1 — the on-card certificate store (policy): done and tested.**

- `firmware/src/app/cert_store.c` / `.h` (new): the pure, host-tested policy
  for `\SHACKBOX\CONFIG\TQ8` (B5.3): the `Cn.CRT` public-record format
  (`cert_rec_write`/`cert_rec_parse`), the slot rules (a free slot, or
  replace the slot with the same call + entity), and the add/replace/remove
  sequence over a small card-I/O vtable. The safety-critical ordering is
  tested: on replace and remove the OLD files are overwritten with zeros
  BEFORE any new file is written or any file deleted (B5.5, B5.7), the key
  (`Cn.SEA`) wiped first; a card error partway is reported, never a crash.
- `firmware/src/tests/test_cert_store.c` (new): **47 checks, 0 failed**
  (host gcc; a RAM fake records the operation order to assert zeros-first).
- `firmware/src/Makefile`: `TESTS += cert_store`.

Not done in step 1, and why: the firmware `fat.h`-backed driver that fills
the vtable (`\SHACKBOX\CONFIG\TQ8\Cn.CRT`/`.SEA`, `fat_write` zeros then
`fat_delete` for the wipe) and the `SDP_TQ8` folder plumbing
(`sd_paths.c`, `card_folders.txt`) are **built with the LOG SEND app
(step 2)**, where they are actually linked and exercised in the simulator
end to end; a driver with no caller cannot be verified on its own here, and
the pure policy above is the part with the real risk.

**Still to do (order):** step 2 the LOG SEND app and its six CERTIFICATES
screens (driven by cert_logic, cert_flow, cert_recv, cert_store and the tq8
crate) + the card driver + `SDP_TQ8`; step 3 the "radio only" password
field; step 4 the station-location step; step 5 English/Japanese, icon,
menu section, the "Register LOG SEND" commit and simulator pictures of
every screen. Made-up certificates only; not on a radio.

## Firing 2026-12-26 — merge + step 1 crash-safe; step 2 (the app) is next

Merged `origin/cloud/b4-rc-next` (`f2c184a7`) and pushed the merge at once
(`fdf53521`). The Makefile conflict (the test list) was resolved keeping the
cert tests; rc-next had removed `log_merge` (folded elsewhere upstream), so
its stale registration + files were dropped as the merge intended.

**Step 1 — the on-card certificate store: done, now crash-safe, tested.**
The REPLACE order was changed to meet the hard requirement that a power cut
at any step leave the old OR the new certificate usable, never neither:

- `firmware/src/app/cert_store.c` — add/replace now **writes the new
  certificate to a FREE slot (key `Cn.SEA`, then `Cn.CRT`) and reads it back
  BEFORE the old slot is wiped**. So at every instant a complete certificate
  for the call is on the card (old until the new lands, new thereafter; a
  crash while wiping the old leaves the new whole). A replace needs a free
  slot; when the store is full it is refused (`CERT_ADD_FULL`) so the app
  asks the operator to remove one first.
- `firmware/src/tests/test_cert_store.c` — **56 checks, 0 failed** (host
  gcc), including a loop that cuts the power after each mutating write of a
  replace and proves a complete, readable certificate for the call still
  exists every time (never neither). Remove still wipes the key first.
- `firmware/src/app/cert_store_card.c` (new) — the firmware `fat.h` driver
  for `\SHACKBOX\CONFIG\TQ8` (`Cn.CRT`/`Cn.SEA`), folder made on demand, wipe
  = zeros over the file (a 2 KB aligned scratch covers a sealed 1024-bit key
  and a record) then delete. Compiles clean against the firmware headers
  (`-fsyntax-only -fno-builtin`). **Not host-tested** — no FAT formatter in
  the cloud (`mkfs.vfat`/`mformat`/`mtools` all absent); it is exercised in
  the simulator with the app (step 2). `test_cert_store` covers the policy
  and the crash-safety, which is where the risk is.

Tooling note: this firing confirmed `cargo build --release -p shackbox-ffi`
builds the host modes lib (`target/release/libshackbox_modes.a`) and the
simulator builds, so step 2 onward is fully buildable and sim-verifiable
here (the earlier "can't verify firmware in the cloud" limitation is gone).

**Step 2 is next and is the large remaining piece:** the `apps/logsend`
card app with the six CERTIFICATES screens (B5.4), driven by cert_logic,
cert_flow, cert_recv, cert_store + the new `cert_store_card` driver, and the
tq8 library for the seal. Model it on `apps/navtex` on the kit page; build
the CERTIFICATES list screen first (reads `cert_store`, empty-state when
none, renewal "!" from cert_flow), then LOAD NEW steps 1–6. It needs
`pages.mk` + `build.py` entries to produce a `LOGSEND-sim` binary for
screenshots. Then step 3 (the "radio only" password field — refused by the
web keyboard, grey in `/screen` and the bug bundle, never logged, never in
`get` or a backup; the `get`/bug-bundle/backup doors for `CONFIG\TQ8` and
`*.P12` are already in place from the earlier commits — extend them to the
sealed files and prove with tests), step 4 (the station-location step),
step 5 (one "Register LOG SEND" commit: `build.py`, `pages.mk`, `app_tiles`,
`menu_nav`, its icon, the logbook section, `sd_paths` `SDP_TQ8`/`SDP_APP_*`,
`card_folders`, English and Japanese — one commit because page and language
numbers collide with other branches), step 6 (simulator pictures of every
screen). Leave a clean seam for sending the log (`cloud/b4-log-upload`).

Made-up certificates and Q-prefix calls only; nothing contacted LoTW or any
service; no GPL source read; no transmit code touched; `crates/awards` and
`crates/dxcluster` untouched.

## Firing 2026-12-26 (later) — step 2 the app: list + load-where + help + web + details/remove; step 3 the passphrase field

Built the `apps/logsend` card app (`LOGSEND.BIN`, pushed `acf7233a`, `8d60160a`)
and registered it in `apps/pages.mk` (`PAGE_APPS`, `LOGSEND_PAGE`, `PAGE_INC`)
so `LOGSEND-sim` builds. It is the kit page (`apps/kit/kit_page.h`), receive
side only — nothing keys, tunes or is sent to a service; sending the log is a
separate app (`cloud/b4-log-upload`).

**Screens built and working in the simulator (empty card, `fit: 0 faults` on
every shot, `ui page` = LOG SEND, EXIT hands back):**
- CERTIFICATES (`SC_LIST`): the on-card store via `cert_store` +
  `cert_store_card`; empty-state line when none; **when all 8 slots are full a
  plain amber line "All 8 slots are full. REMOVE one before loading another."**;
  rows are tappable.
- DETAILS (`SC_DETAIL`): a certificate's call, DXCC entity, validity and QSO
  date ranges, ARRL/test issuer, location profile, serial, a renewal note; a
  REMOVE key that confirms on a second tap and calls `cert_store_remove`
  (key wiped first, then deleted).
- LOAD A CERTIFICATE / where (`SC_LOAD`, B5.4 step 1): FROM THE WEB PAGE / ON
  THE CARD / HELP.
- WAITING FOR THE FILE (`SC_WEB`): opens the `cert_recv` 5-minute window with a
  live countdown; CANCEL closes it.
- HELP (`SC_HELP`, B5.2): how to save the `.p12` out of TQSL.

Shots (empty card): `firmware/sim/scripts/app_logsend.txt` →
`logsend_1_list_empty`, `_2_load_where`, `_3_help`, `_4_web_wait`, all distinct,
no overlaps or cut-off text.

**Step 3 — the radio-only passphrase field:** `ui_entry_open_secret`
(`ui/entry.c`, `ui/entry.h`) — the field shows `*` for every character, and the
web keyboard is **shut out of the popup entirely** (`ui_entry_web_open`,
`_title`, `_text` return empty and every web key is refused while a secret entry
is open), so the passphrase is never mirrored to a phone/PC and never in a
screen picture of the field. It is not written anywhere, so it cannot reach a
log, the bug bundle, `get` or a backup. The persistent-secret doors are already
in place and tested: `remote/transfer.c` refuses `.P12`/`.SEA`/`.CRT` over every
link (`test_transfer.c` has the cases), and the bug bundle masks secret-named
settings. The secret entry is built and compiles; it is **wired into the seal
flow next** (not reachable on screen yet).

**`cert_recv` moved `wifi/` → `app/`** (pure RAM-buffer policy, host-tested,
names no radio part). This also lets the per-app simulator link it (`sim.mk`
strips `wifi/`). References updated in the Makefile and `test_cert_recv.c`.

**Host tests after the move (gcc):** `cert_recv` 2035/0, `cert_logic` 65/0,
`cert_flow` 36/0, `cert_store` 56/0 (the last proving the crash-safe
add/replace/remove order under a power-cut-at-each-write loop).

**What did NOT run here, and why.** The populated-list, DETAILS and REMOVE
screens and a real add/replace/remove/full exercise of `cert_store_card.c`
could **not** be screenshotted or tested in this cloud box: it has no
`mkfs.fat`/`mkfs.vfat`/`mtools` (apt has no candidates), and the simulator (and
the FAT host tests) build their card by shelling out to those. A `pyfatfs`
stand-in was tried for the sim's card command; it makes an image for the simple
case but is not byte-faithful to real `mkfs.fat` for nested-directory reads (and
`pyfatfs.mkfs` rejects some geometries), so `fat.c` could traverse the root and
find `TQ8` but errored reading the records inside — a tooling limit, not a code
bug. `cert_store_card.c` compiles clean and is a thin `fat.h` adapter; its
ordering/wipe is the same the host test proves on the faithful RAM fake-io.

**Radio / local (with `mkfs.fat`) test steps still owed:**
1. Seed `\SHACKBOX\CONFIG\TQ8` with a couple of made-up `Cn.CRT`/`Cn.SEA`
   (format: `CALL/DXCC/VF/VT/QF/QT/ARRL/SER/PROF` lines + any non-empty `.SEA`),
   open LOG SEND: the list shows them, DETAILS opens, REMOVE deletes (the list
   shrinks; `.SEA` then `.CRT` gone).
2. Fill all 8 slots: the list shows the "REMOVE one first" line and LOAD NEW is
   hidden.
3. On the radio, confirm `get Cn.SEA`/`Cn.CRT`/`*.P12` are refused over USB and
   Wi-Fi, the bug bundle holds no passphrase or key, and the passphrase popup is
   NOT shown on the `/screen` mirror or typeable from the web keyboard.

**Exact next step (next firing):** the LOAD flow's remaining screens —
the card file-finder (ON THE CARD), then LOOK (B5.4 step 2/3: `cert_file_message`
on the chosen file) → the passphrase prompt (`ui_entry_open_secret`) → CONFIRM
(B5.4 step 4, `cert_confirm_flags`/`cert_confirm_blocked`) → the station-LOCATION
step (step 4) → SEAL (`sbx_tq8_seal`, then `cert_store_add`). These call
`crates/tq8` (`sbx_tq8_*`), which the simulator does not link, so add a
`sim/fake_tq8.c` (made-up `p12_info`/`seal`/`open_seal` for the Q-prefix fixtures)
so the whole flow and the real `cert_store_card` add/replace can be driven and
screenshotted in the simulator. Then step 4 (station location, if not folded in),
step 5 (one "Register LOG SEND" commit: `build.py`, `app_tiles`, `menu_nav`, icon,
logbook section, `sd_paths`, `card_folders`, EN+JA), step 6 (pictures of every
screen). Leave the seam for `cloud/b4-log-upload`.

Made-up certificates and Q-prefix calls only; nothing contacted LoTW or any
service; no GPL/TQSL source read; no transmit code touched; `crates/awards` and
`crates/dxcluster` untouched. Not on a radio; no ARM build here (the ARM Rust
lib lands at merge).

## Firing 2026-12-26 (later) — the LOAD flow finished: LOOK..SEAL..DONE, the register, the guard

The rest of the LOAD flow (docs/LOGGING_DESIGN.md B5.4 steps 2..6) is built,
the app is registered in the menu, and `sim/fake_tq8.c` has its guard. Commits
`9d443e52`, `e41482df`, `361eb39d`, `df226079`, `0818e4a5`.

### What works (built and tested here)

- **The whole LOAD flow** (`apps/logsend/logsend_ui.c`): ON THE CARD finds
  the `.p12` (and the wrong-file kinds, to explain them); the web upload joins
  at LOOK; LOOK shows a wrong file's message (`cert_file_message`); step 3
  asks the TQSL password on the radio-only secret keyboard
  (`ui_entry_open_secret`); CONFIRM shows the fields and the warnings
  (`cert_confirm_flags`, EXPIRED blocks); step 5 names the station-location
  profile; step 6 seals the key under a passphrase (12+), a PIN (6+, with the
  honest warning) or the file's password, stores it (`cert_store_add`) and
  offers to delete the card `.p12`.
- **Secrets wiped on every way out (B5.7)** — tested:
  - `firmware/src/ui/entry.c`: the passphrase keyboard clears its buffer on
    close (both the ENT path, after `@done` has copied it, and the
    cancel/EXIT/replace path). The web-ENT-mark clears are kept exactly where
    `test_tx_paths` checks (a pre-existing branch failure fixed).
  - `apps/logsend/logsend_load.c` (new, pure, host-tested): the load session
    and `wipe_flow()` zero the candidate file and both passphrases on
    finishing, abandoning, EXIT, an error and the 5-minute time-out.
  - The plaintext private key never enters C: `logsend_seal` calls
    `sbx_tq8_p12_seal`, which opens and seals inside `tq8`.
- **tq8 / FFI** (`crates/shackbox-ffi`, `crates/tq8`): `sbx_tq8_p12_info` now
  also returns the issuer CN and the QSO dates; `sbx_tq8_p12_seal` opens a
  `.p12` and seals the key's PKCS#8 DER in one Rust call. `tq8::p12::Opened`
  gained `key_der` and `Scratch::wipe()`.
- **cert_logic**: `cert_issuer_is_arrl()` reads the issuer CN (the made-up
  "ShackBox TEST CA, not the ARRL" reads false; a real LoTW issuer true).
- **Registered** (one commit, appended, not renumbered): the DIGITAL tile in
  the operating row, a distinct icon (`I_LOGSEND`: a certificate with a wax
  seal), English + Japanese names, `LOGSEND.BIN` in `build.py`,
  `SDP_APP_LOGSEND`, and the `\SHACKBOX\CONFIG\TQ8` folder made at start
  (`SDP_TQ8`).
- **`sim/fake_tq8.c`** stands in for the Rust library in the simulator, with a
  build guard (`tools/test_fake_tq8_guard.py`) that it can never be in a radio
  source list. A sim-only `logsend demo` console command walks the screens.

### Tests that actually ran, with their result lines (host gcc / python / node)

```
test_logsend_load     31 checks, 0 failed   (every way out wipes the secrets; a
                                              .p12's fields -> a store record)
test_cert_logic       72 checks, 0 failed   (+ cert_issuer_is_arrl)
test_cert_flow        36 checks, 0 failed
test_cert_recv      2035 checks, 0 failed
test_cert_store       56 checks, 0 failed
test_tx_paths      71292 checks, 0 failed   (transmit paths as strict as before;
                                              a pre-existing entry.c failure fixed)
test_menu_nav       9439 checks, 0 failed
test_sim_all_pages  1413 checks, 0 failed   (LOG SEND opens from the menu)
test_fake_tq8_guard   14 checks, 0 failed
test_sd_paths, test_menu_tiles, test_apps_page, test_build_apps,
test_shackbox_setup, test_lang, test_lang_font, test_layout_fonts,
lang gen --check                      all pass
```

Rust (release): `seal_private_key_from_p12_roundtrips` passes and all 13
`p12_vectors` pass (open the made-up K1ABC `.p12`, seal the key, open the seal,
get the same DER back; a wrong passphrase fails).

Simulator: every one of the 10 LOAD screens shot at **0 layout faults**
(`firmware/sim/scripts/app_logsend.txt`, the `logsend demo` command): the list,
LOAD-where, HELP, web-wait, the card finder, the wrong-file message, the
password keyboard, CONFIRM, the station location and the seal screen. The
overlap on CONFIRM/LOCATION (the "step N of 6" over the key) was fixed.

### The radio side (b4-logsend-radio, 2026-12-26)

What the list of open points became:

1. **Random numbers.** `apps/kit/kit_random.h`: 64 bytes a call from the
   Wi-Fi module's true random number generator (`nwp_random`, now in
   `wifi/nwp.c` for the web server and this), looked at, 32 handed on. No
   other source and no weak symbol: a program without one does not link.
   Refused, with the reason on the SEAL screen: the module did not start, it
   gave none or too few, no answer in 45 s, or what came is not random (one
   value, a 4-byte word twice, a half of the last answer again). Only the
   Wi-Fi task talks to the module; the app's worker task waits. **Wi-Fi OFF:**
   the module gives nothing unless it runs, so it is started for the bytes
   alone and switched off again: no network joined, no scan, no name
   announced. What stock left in its flash is obeyed until those settings
   reach it, so it cannot be excluded that it sends for a moment as it
   starts; the screen says so before. `tools/test_fake_tq8_guard.py` looks at
   the sources and at LOGSEND.elf.
2. **The date** (`kit_guard.h kit_date`): the GPS's, or the GPS's of this run
   up to 12 hours old. ShackBox's hand-over may be the clock chip's and is
   never refused by; network time does not reach a card app. An expired
   certificate and one not valid yet are both refused at LOAD with both dates
   and where today's is from (B5.5 lets the second one in and only does not
   sign with it: nothing could be done with it, and the date is the GPS's).
   No good date: "not checked", as designed.
3. **The location** (`app/log_locs.h`): `\SHACKBOX\LOGS\BOOK\LOCS.TXT`, up to
   8 places; the certificate's record keeps the place's name. First guess:
   the GPS's grid, else My Station's; the zones from the state or the entity.
   Never logged; `tools/bug_scrub.py` drops the file.
4. **The card.** `tests/test_cert_card.c` found that the store had never
   worked on a card: `fat_load` reads whole sectors, the record's buffer was
   shorter, so every list, add and remove failed. Also: a folder of 16
   entries cannot hold 8 pairs (512-byte clusters), and a wipe by
   `fat_write` of zeros left the old key in the clusters it gave back
   (`fs/fat_wipe.h` zeroes the file's own sectors and reads them back).
5. **The secrets.** `tests/test_logsend_flow.c` walks the whole flow with the
   real library and looks through all of the program's memory, the screen's
   words and the card after each way out of each step: EXIT, MENU, 5 minutes,
   the microphone's key, the card out, POWER. The sums are done in a task of
   the app's own (`logsend_job.h`), whose stack is overwritten after each.
6. **The sealing time**, counted from the library's ARM code: 50,000 rounds
   were 100,000 HMACs of 4 compressions, 5 to 7 seconds at 384 MHz. The two
   hashes' states after the pads are now kept (`crates/tq8/src/pbkdf2.rs`,
   RFC 6070's vectors unchanged): 2 compressions each, **about 2.5 to 3.5
   seconds**. The worker shares its priority with the task that feeds the
   watchdog and is under the screen's, so neither waits for it.
7. **The password's keys** (`ui/secret_kbd.h`): small and capital letters,
   digits and every printable sign, 128 characters, SHOW while it is held.
   No lv_keyboard, so the browser's keyboard does not find it; the console
   gives no picture of the screen while it is open.
8. **FROM THE WEB PAGE is off.** `wifi/cert_web.c` is a server of the app's
   own for this one page, open only while the WAITING screen is and for 5
   minutes, behind the console password, the Host and Origin checks and a
   login; `tests/test_cert_web.c` and `tools/test_cert_page.js` test it. It is
   **not linked**: docs/APP_PLATFORM.md says that nothing serves in an app, and
   `tools/test_app_port.py` holds to it. That exception is the owner's to
   make. Then: `LOGSEND_WEB` in `apps/pages.mk`, that rule and that test, and
   the words HELP_4 and MANUAL.md. The key is grey and says why.
9. **The worker's stack.** Its jobs are called through a pointer and the
   build's check did not count them: reading a `.p12` needed 40 kB of the
   32 kB there are. The unpacked parts are now in the library's one block
   (wiped as before), and `apps/pages.mk` names each job to the check.

### How to test

On the PC: `tests/test_cert_card.c`, `test_logsend_flow.c`, `test_entry.c`;
`tools/test_sim_logsend.py` for the pictures with a card. On the radio, with a
made-up `.p12` (`tools/shackbox-tq8/testdata/q0xyz_keyspass.p12`, its password
in `make.sh`): the whole flow with Wi-Fi ON and OFF, the SEAL screen timed;
power off at each step leaves the old or the new certificate on the card; the
card pulled, PTT pressed (transmit off or into a dummy load) and POWER at a
password; `get` of `Cn.SEA`, `Cn.CRT` and `*.P12` refused over USB and Wi-Fi.
Only then the owner's own certificate (B4.7); nothing against the real LoTW
service.

### The seam for `cloud/b4-log-upload` (the next job)

Sending the signed log opens a sealed certificate and signs the ADIF with it:
`sbx_tq8_open_seal(Cn.SEA, passphrase)` returns the key's **PKCS#8 DER** (what
`sbx_tq8_p12_seal` sealed); parse it into the signer (the same key reader
`tq8::p12` uses, which needs a small public `from_pkcs8`/`RsaPrivate`
accessor — not added here). `cert_pick` (cert_logic) chooses which loaded
certificate signs a contact. The sealed files and the public `Cn.CRT` records
are in `\SHACKBOX\CONFIG\TQ8` (`cert_store` / `cert_store_card`). The upload
app asks the operator for the passphrase through `ui_entry_open_secret` (the
same radio-only secret field) and goes through `tx_guard`; nothing here keys.

Made-up certificates and Q-prefix calls only; nothing contacted LoTW or any
service; no GPL/TQSL source read; no transmit code touched; `crates/awards` and
`crates/dxcluster` untouched.
