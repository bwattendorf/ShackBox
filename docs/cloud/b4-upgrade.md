# Does an owner's data survive the update to beta.4?

Branch `cloud/b4-upgrade` (from `cloud/b4-integration`). Goal: prove that
the files the firmware keeps on the card or in the radio — settings,
memories, code plugs, logs, themes, language and the rest — load correctly
after a user updates to beta.4, that transmit comes up OFF and no old byte
raises a power limit or turns on a transmit or network feature, and that
the other way round (a beta.4 file read by an older build) loses nothing
unexpectedly. Damaged, empty and half-written files must give safe
defaults, never a crash.

**Nothing here has been tried on a radio. These are host tests only.**

Scope note: the only files whose on-card format changed between
`v0.6.0-beta.0` and beta.4 are `SETTINGS.BIN` (the versioned settings
struct grew) and `MEMORY.CSV` (one mode name added). Every other persistent
format is byte-for-byte unchanged since beta.0, and the code plug is new in
beta.4 (no older file exists). The evidence and reasoning are below.

## What I changed (tests only)

- `firmware/src/tests/test_upgrade.c` (new): SETTINGS.BIN loaded as each
  released version wrote it, and the reverse. Registered in
  `firmware/src/Makefile` (`TESTS`, three lines) as `upgrade`.
- `firmware/src/tests/test_memory.c`: added `test_upgrade()` for the one
  MEMORY.CSV change (the FreeDV mode name) both ways.

I changed no firmware source, no Rust, and nothing in the do-not-touch set
(`cp_*.c`, `settings.*`, `tx_guard.*`). One finding below needs a change in
`settings.c`/`tx_guard.c`; it is reported with the exact lines, not made.

## File-by-file: what an old version wrote, and whether beta.4 reads it

### SETTINGS.BIN — the one versioned struct, fully tested

`\IC-705\SETTINGS.BIN` (and `.BAK`): a 20-byte header (`"IC705SET"`, u16
version, u16 size, u32 count, u32 CRC-32) then `struct settings`
(`rtos/settings.c`, `rtos/settings.h`; map in `docs/SETTINGS_MAP.md`).

What each released tag wrote (confirmed from the tags):

| Version | `VERSION` byte | data size | the tail it lacks |
|---|---|---|---|
| v0.6.0-beta.0 | 3 | 864 | bytes 864..971 |
| v0.6.0-beta.2 | 3 | 972 | — |
| v0.6.0-beta.3 | 3 | 972 | — |
| beta.4 (this branch) | 3 | 972 | — (struct identical to beta.3) |
| int16 (older) | 2 | 728 | capped at `V2_KEEP` 728 |
| int15 and before | 1 | — | capped at `V1_KEEP` 424 |

The loader (`settings_load` → `read_named`) validates the magic, the size
bounds, `HEADER + n == size` and the CRC; caps a version-1 file at 424 and a
version-2 file at 728 (except the one 760-byte xmas-morse file); then copies
`min(n, sizeof struct)` bytes over the defaults, so any field the file does
not reach keeps its (safe) default. The layout is append-only, so bytes
0..863 are identical in every version from beta.0 on (verified by diffing
`struct settings` across the tags: the only changes in 0..863 are two bytes
that were padding in beta.0 and are now `tx_auto_min` at 346 and
`dv_call_own` at 862 — both read 0 from an old file, which is their safe
default: Auto TX 10 min, DV call follows My Station).

`test_upgrade.c` proves, for files shaped exactly as each version above:

- **Common fields read in place, not shifted** (`test_common_fields_in_place`):
  AF/RF/SQL, `utc_offset_q`, `tx_region`, `web_ptt` at their real offsets in
  a beta.0 file; `tx_auto_min` and `dv_call_own` read their safe defaults.
- **Transmit OFF on every version** (`test_transmit_off_every_version`): a
  file with the Transmit byte ON and 100 % still comes up with
  `tx_guard_enabled() == 0` after `tx_enable_load`, on v1/v2/beta.0/beta.2,
  and Max TX Power within `[1, ceiling]`.
- **No old/short file turns on a transmit or network feature**
  (`test_tail_features_default_off`): with junk (0xAA, 0x5A) filling
  everything the file does hold, the tail features — hotspot XCODE (on-air
  transcode), 800 MHz RX, Heard Map, FM/DV duplex, dTX/XIT, SPLIT, Busy
  Lockout — all read OFF (they are past a beta.0 file's 864 bytes, and past
  the v1/v2 caps). A version-1 file sprayed with the ON magic everywhere
  still reads the hotspot's own RF-TX/RELAY/net bytes OFF (dropped by the
  424 cap). PSKReporter (byte 861, inside beta.0's 864) is OFF unless its
  exact magic (2) is set (`test_pskreporter_off`).
- **Damaged / empty / half-written / wrong-version / oversize**
  (`test_damaged_and_short`): an empty file, a bad-magic file, a good
  header with a flipped data byte (CRC fails), a file whose declared size
  exceeds its bytes, and an over-1024-byte file are all rejected → defaults,
  Transmit OFF, no crash. A shorter but self-consistent 500-byte version-3
  file is read as far as it goes, the rest default.
- **The reverse direction** (`test_reverse_loss_boundary`): beta.4 code
  reads a full 972-byte file and sees the tail; an older beta.0 build (864-
  byte struct, and — unlike beta.2+ — no "more" tail) keeps bytes 0..863
  and drops the 18 newer settings in 864..971 (WFM de-emphasis, NB/NR, TX
  monitor, hotspot XCODE, FreeDV sub-mode, 800 MHz RX, Heard Map, FM/DV
  duplex, FM tone squelch, VOX, card-language flag, sleep and dim timers,
  setup-wizard-seen, dTX, SPLIT, Busy Lockout, D-STAR TX message). beta.2
  and beta.3 share beta.4's 972-byte layout, so beta.4 ⇄ beta.2/beta.3
  loses nothing either way.

### MEMORY.CSV — one mode name added (tested)

`app/memory.c` is unchanged since beta.0 except the mode-name list, which
gained `"FreeDV"` (`RADIO_FDV`). MEMORY.CSV stores the mode by name, so:

- forward: a beta.0..beta.3 file (modes LSB..NXDN) loads unchanged;
- beta.4 also parses the new `FreeDV` name;
- reverse: a channel whose mode name an older build does not know is a bad
  line and skipped, the rest of the file loads, no crash
  (`memory_parse_mode` returns -1 for an unknown name).

Proven in `test_memory.c` `test_upgrade()` (the suite's existing
`test_parse` already covers an unknown mode → skipped).

### Code plugs — new in beta.4, nothing to migrate

The code plug is the `crates/codeplug` library, added in beta.4 (it is
absent from the `v0.6.0-beta.0` tree). No firmware code writes a code-plug
file to the card (no `CPLUG`/`CODEPLUG` writer in `app/` or `apps/`), so no
owner has a code-plug file from beta.0..beta.3 to carry forward. The crate
has its own golden tests (`crates/codeplug/tests`).

### Logs, themes, language, keyer/voice memories, packet, home, scanner, track — formats unchanged

Every one of these modules is byte-for-byte unchanged between
`v0.6.0-beta.0` and beta.4 (`git diff v0.6.0-beta.0 HEAD -- <file>` empty):
`app/call_log.c` (CALLLOG.BIN, versioned), `app/pkt_cfg.c` (versioned),
`app/kmem_file.c` (KEYER.TXT), `app/vmem_card.c` (voice-memory clips),
`app/theme_card.c` (themes), `app/lang_card.c` (LANG.TXT selection),
`app/track_card.c`/`track_log.c`, `app/home_cfg.c` (HOME.CSV),
`app/scanner_file.c`/`scanner_log.c`. So a file one of these wrote on
beta.0 is identical to one beta.4 would write: migration is a no-op, and
each already has its own test, including damaged/empty/garbage cases
(`test_call_log`, `test_pkt_cfg`, `test_kmem`, `test_vmem`,
`test_theme_card`, `test_track`, `test_home_cfg`, `test_scanner`). The
beta.4 additions that read new files (hotspot `REFLECT.CSV`/`HOTSPOT.TXT`,
`dvdir`, `world`, `bug`) add new readers of new files, not changes to an
existing format.

## Finding (reported, not fixed)

**Max TX Power can rise from 1 % to 100 % when updating from
`v0.6.0-beta.0`.** `v0.6.0-beta.0` initialised `struct settings` without a
`tx_max_pct` value, so an owner who never opened *SET > Function > Max TX
Power* has `tx_max_pct == 0` saved in their file. Under beta.0,
`tx_guard_max_power_of(0)` returned 1 % (its `TX_GUARD_MAX_POWER_DEFAULT`
was 1). Under beta.4 the default is 100 %, so the same byte loads as 100 %.
The 1 % limit the owner had on beta.0 becomes 100 % after the update.

Safety still holds: Transmit comes up OFF (`app/tx_enable.c:14`
`tx_guard_set_enabled(0)`), and `tx_guard` clamps to the build ceiling
(`TX_GUARD_POWER_MAX_PCT`), so nothing transmits above spec. Only the stored
*limit* changes. This affects only the beta.0 → beta.4 path: beta.2 and
beta.3 already treat a 0 byte as 100 % (`TX_GUARD_MAX_POWER_DEFAULT` became
100 at beta.2), so their 0 is unchanged.

This is a direct consequence of Bruce's 2026-12-24 decision ("go full power
it is 10 watts and the radio is able to handle it", default 100 %), so it
may be intended. If an upgrading beta.0 owner's effective 1 % should be
preserved, the file size distinguishes the two cases (beta.0 wrote 864
bytes; beta.2+ wrote 972), so a precise migration is possible. Both the
check and the fix are in the do-not-touch set, so they are only proposed:

- `rtos/settings.c`, in `settings_load`, right after the struct is copied
  (after line 150 `keep_more(n);`, before line 153
  `settings_dv_call_migrate(&s);`), add, guarded by the version-3 beta.0
  size:
  ```c
  /* a v0.6.0-beta.0 file (864 bytes) meant 1 % by a 0 power byte; keep it */
  if (le(buf + 8, 2) == VERSION && n == 864 && s.tx_max_pct == 0)
      s.tx_max_pct = 1;
  ```
  (`settings_copy_load` at line 219 would want the same.) Alternatively keep
  `app/tx_enable.c:12` as is and do the fix only in `settings.c`, since
  `tx_enable_load` cannot see the file size. No change is needed in
  `drivers/tx_guard.c:373` `tx_guard_max_power_of`.

The committed test `test_max_power_beta0_zero` records the **current**
behaviour (it prints `FINDING: a beta.0 file (tx_max_pct=0) loads Max TX
Power 100%`) and asserts only the invariants that hold regardless of
Bruce's decision (Transmit OFF, power ≤ ceiling, and that a beta.0 file
with a chosen 1 %/25 % keeps it exactly). If the migration above is added,
that print line should become a `CHECK_EQ(tx_guard_max_power(), 1)`.

No other old byte was found that raises a power limit or turns on a
transmit or network feature (see `test_tail_features_default_off` and
`test_pskreporter_off`).

## Tests run (this machine)

With `dosfstools` installed (the host tests need `mkfs.vfat`; it was
missing and is required — a run without it reports many false "mkfs.vfat
made an image" failures):

- `make -C firmware/src test TESTS="upgrade"` → `test_upgrade 202 checks,
  0 failed`.
- `make -C firmware/src test TESTS="memory"` → `test_memory 98 checks, 0
  failed` (was 85 before the added `test_upgrade`).
- `make -C firmware/src test TESTS="settings kmem vmem track themes
  theme_card lang call_log home_cfg dig_cfg dig_cfg2 pkt_cfg cfg_file
  dxc_cfg scanner"` → each `0 failed` (e.g. `test_settings 13359 checks, 0
  failed`); `test_lang_card 163 checks, 1 failed` — pre-existing, see below.
- `firmware/tools/test_tx_paths.py` → `56083 checks, 0 failed` (unchanged:
  no transmit path added).
- `firmware/tools/test_stack_depth.py` → `132 checks, 0 failed`.
- Full `make -C firmware/src test` → `all: 3110399 checks, 10 failed`. All
  10 failures are pre-existing on `origin/cloud/b4-integration` or
  environmental, none in the files I changed (verified: `test_upgrade` and
  `test_memory` are `0 failed` in the full run):
  - `test_menu_nav` (4) and `test_lang_card` (1): confirmed identical on the
    pristine base (`menu_nav` is beta.4 AWARDS/MESSAGES page-number work in
    progress on other branches; `lang_card` is the LANG arena-size check).
  - `test_battery_est`, `test_card_check`, `test_bug_report`: "did not
    build" — they link the Rust `shackbox-modes` host library
    (`sbx_batt_*` …), which is not built in this environment.
  - `test_meter_draw`, `test_layout_mem`: status 86 — the ASan runtime is
    not first in the link order in this toolchain ("ASan runtime does not
    come first"). An environment issue, not a test failure.

## Tests NOT run (and why)

- **ARM build** `python3 firmware/build.py`: no `arm-none-eabi-gcc` in this
  environment. My change is host-test-only (new C test files + the host
  `TESTS` list), so it cannot affect the ARM image, but the build was not
  run and so is not a pass.
- **Full Rust workspace** (`cargo test --workspace --release`), **clippy
  `-D warnings`**, **`cargo fmt --check`**: not run. I changed no Rust and
  no crate, so these reflect the base state and are unaffected by this
  branch; they were not executed here.
- **Simulator all-pages test**: not run (I changed no page or UI).
- Nothing was run on a radio.

## How to test on the radio (for Bruce)

1. Keep a card from a `v0.6.0-beta.0` install (its `\IC-705\SETTINGS.BIN`,
   MEMORY.CSV, themes, logs). Note the shown Max TX Power and Transmit
   state, the memory channels, the theme and language.
2. Load beta.4 on that card. Confirm: Transmit is OFF; the memory channels,
   theme, language, logs and keyer/voice memories are all present and
   correct; the settings (call, grid, filters, APRS, hotspot, etc.) are as
   before. Check Max TX Power against the finding above (expect 100 % unless
   the migration is added).
3. The other way, if wanted: put the beta.4 card back on beta.0 and confirm
   it still starts (the newer tail is ignored; re-saving on beta.0 drops the
   18 beta.4-only settings listed above).
