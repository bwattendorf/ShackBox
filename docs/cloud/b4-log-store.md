# cloud/b4-log-store — the one logbook file and the one function that writes it

Branch `cloud/b4-log-store`, based on `origin/cloud/b4-log-base` (the first
wave: `b4-log-core`, `b4-log-rules`, `b4-log-tq8`). **Not tried on a radio.**

This is the firmware side of ShackBox's one whole-radio logbook
(`docs/LOGGING_DESIGN.md` C1), on the library and C interface the first wave
landed (`crates/logbook`, `crates/shackbox-ffi` `shackbox_logj.h`). It adds
the on-card file, the single writer, the rule for a contact's time, and the
read side other pages ask; and it feeds that logbook from the card apps,
CONTEST and POTA. Screens (the entry card and the LOG app) are a different
order (`cloud/b4-log-entry`) and are not here.

## What it does

- **The folders** `\SHACKBOX\LOGS\BOOK` (the logbook) and
  `\SHACKBOX\LOGS\IMPORT` (ADIF the operator drops in for the LOG app),
  registered the way POTA's are: two new `sdp_kind`s (`SDP_BOOK`,
  `SDP_IMPORT`, children of `SDP_LOGS`), made at every start where missing;
  `tools/card_folders.txt` and `shackbox_setup.py` list them in order.

- **`app/qso_log.c/.h` — the one writer.** `qso_save(entry)` is the only
  writer of `BOOK\LOG.ADI`. It gives each contact the next id
  (`APP_SHACKBOX_ID`, a number that only rises), builds the ADIF line with
  `sbx_logj_write` and queues it; the remote task appends it with
  `fat_append`, a line at a time, so a pulled card or a power cut loses at
  most the record being written (a cut line is skipped on the next read and
  the next write starts a line of its own). `QSO_PEND` (16) records wait at
  most; a full queue is an error the caller is told (`qso_log_status`),
  never a silent loss. At start the last id is found from the file's **tail**
  (the last 8 kB), never by reading every record. `qso_del(id, rev)` writes
  a deletion record (same id, next rev); `qso_status(...)` writes upload and
  confirmation lines to `BOOK\LOG.STA` the same way. `qso_save_adif(adif, n)`
  saves a contact given as one ADIF record (the card apps' route).

  The **read side** never blocks the GUI: `qso_recent(i, ...)` gives the
  newest `QSO_RECENT_N` (8) contacts from a tail cache the remote task keeps;
  `qso_worked_ask`/`qso_worked_answer` answer "worked this call before on
  this band and mode class?" by a binary search over `CALLS.IDX` (the sorted
  call table) that the remote task runs one sector a poll
  (`sbx_logj_calltable_hash`/`_worked`, `sbx_logj_band_id`). A `CALLS.IDX`
  that is missing (or too small) answers `QSO_WB_UNKNOWN` ("not known"); a
  call not in it is `QSO_WB_NEVER`. Nothing here is on the audio path; nothing
  keys or tunes.

- **`app/qso_time.c/.h` — the time rule** (`qso_time_now`): GPS when current
  (`G`), else network time (`N`), else the last good time of this power-on
  carried on by the tick for 12 h at most (`H`), else none for the operator
  to type (`M`). A contact is never refused for want of a clock and never
  stamped with a made-up time. The pure rule (`qso_time_pick`) is split out
  for the host test. `contest_ui.c` and `pota_ui.c` now call `qso_time_now`
  in place of their own `utc_now`; they still log only with a current GPS
  time (`G`), exactly as before.

- **`app/qso_ntp.c/.h` — the `N` source** by SNTP (`crates/sntp`,
  `shackbox_sntp.h`). **OFF by default**; it asks a server only when the
  operator has named one in their own file and turned it on, **at most once
  an hour**, and **never a public pool written into the code**. With SNTP off
  (or no server) no packet is built. A reply is taken only when
  `sbx_sntp_check` passes and (when GPS is up) it is within a day of GPS. The
  real UDP exchange on the Wi-Fi chip (`qso_ntp_poll`) needs a radio and is a
  **documented seam** (no socket wired): until that is done on the radio
  `qso_net_time` returns 0 and the time rule falls through to `H`/`M`, as if
  SNTP were off.

- **The sources feed the one logbook** (`docs/LOGGING_DESIGN.md` C1.4):
  `apps.c` routes each card app's log record through `qso_save_adif`
  (`APPLOG.ADI` is no longer written; an old one is left for the LOG app to
  import). CONTEST and POTA keep their own files and rules and **also** hand
  each contact to `qso_save` — POTA with its park/summit references, CONTEST
  with the exchange in the report fields; CONTEST remembers the logbook id
  (`contest_qso.log_id`, RAM only, not in `CONTEST.TXT`) so deleting the last
  contact marks the logbook's copy deleted (`qso_del`).

- **main.c** calls `qso_log_poll` and `qso_ntp_poll` in `card_poll`. The
  simulator has no card logbook or network, so `sim/fake_qso.c` stands in for
  both (as `sim/fake_weather.c` does for the weather library).

## Screens

None in this order. The entry card and the LOG app (browse, search, edit,
import, export, tidy) are `cloud/b4-log-entry`. The CONTEST and POTA pages
are unchanged on screen (only the time source and the extra logbook copy
changed behind them); the simulator all-pages test renders them unchanged.

## Files

New firmware: `app/qso_log.c/.h`, `app/qso_time.c/.h`, `app/qso_ntp.c/.h`,
`sim/fake_qso.c`, `tests/test_qso_log.c`, `tests/test_qso_time.c`,
`tests/test_qso_ntp.c`; copies of `shackbox_logj.h` and `shackbox_sntp.h`
into `firmware/src/include`.

On-card files (under `\SHACKBOX\LOGS\BOOK`, or `\IC-705\BOOK` where the new
folder could not be made): `LOG.ADI` (the journal, this order writes it),
`LOG.STA` (status lines, this order writes them), `CALLS.IDX` (the sorted
call table, read here for worked-before; the LOG app builds it in beta.4),
`LOG.IDX` (the search index, the LOG app's). `\SHACKBOX\LOGS\IMPORT` holds
ADIF the operator drops in for the LOG app.

Changed: `fs/sd_paths.*`, `tools/card_folders.txt`,
`tools/shackbox_setup.py`, `tests/test_sd_layout.c`,
`tools/test_shackbox_setup.py` (the two folders, in the "Register LOGBOOK"
commit); `crates/shackbox-ffi` (`shackbox_logj.h`, `logj_if.rs`,
`c/test_logj.c`: `sbx_logj_band_id`, `sbx_logj_calltable_hash`,
`sbx_logj_calltable_worked`); `app/apps.c`, `app/contest.h`,
`app/contest_ui.c`, `app/pota_ui.c`, `app/main.c`; `Makefile`, `sim/sim.mk`;
`tests/test_apps.c`, `tests/test_launch_tx.c` (follow the APPLOG change).

## Test results (exact, this container)

The container has no `arm-none-eabi-gcc`, no `dosfstools` (`mkfs.vfat`,
`fsck.vfat`) and no SDL2. To run the FAT-image and page tests here I used a
**local, uncommitted** `mkfs.vfat` stand-in (a small Python FAT16/FAT32
formatter; it produces a functionally valid image `fat.c` mounts — validated
by `test_fat`, whose only failures are the missing `fsck.vfat`) and a
**local, uncommitted** `sim/fake_sb.c` (see "What was not tested"). The host
Rust library was built with `cargo build -p shackbox-ffi --release`.

- `tests/test_qso_log.c` (FAT image): **163 checks, 0 failed** — 1,000 saves
  read back as 1,000 whole records with ids 1..1000 once each, 0 skipped; a
  power cut injected at each write step leaves a readable file and loses at
  most the record being written; the id continues after a restart; a full
  queue reports and clears on the next good save; status lines to `LOG.STA`;
  the recent list (newest first, oldest aged out); worked-before over a
  hand-built `CALLS.IDX` (WORKED / NOT this class / NEVER / UNKNOWN when the
  table is absent).
- `tests/test_qso_time.c`: **31 checks, 0 failed** — G, N, H and M sources;
  G wins over N; H carried on by the tick up to the 12 h edge, M past it; a
  held read does not move the base.
- `tests/test_qso_ntp.c` (canned SNTP replies): **24 checks, 0 failed** —
  off by default and no packet built, no packet with no server; due once an
  hour after an ask; a good reply held and aged out after
  `QSO_NTP_FRESH_MS`; a reply that does not echo the request, a zero
  transmit time, and a server more than a day off GPS all refused.
- `crates/shackbox-ffi` `c/test_logj.c` ("all checks passed"), including the
  three new functions.
- `cargo test -p logbook --release`: 0 failed.
- `contest 42599/0`, `contest_card 2656/0`, `pota 324/0`, `pota_card 344/0`,
  `apps 243/0`, `launch_tx 21/0`, `sd_layout` (0 non-`fsck` failures),
  `test_shackbox_setup 199/0`, `test_sd_paths 221/0`.
- `make -C firmware/src sim SDL=0` builds; `python3 tools/test_sim_all_pages.py`:
  **1281 checks, 0 failed**.
- `python3 tools/test_tx_paths.py`: **56407 checks, 0 failed** (no transmit
  path added). `python3 tools/test_stack_depth.py`: **132 checks, 0 failed**.
- `cargo fmt --check`: 4 diffs, **all pre-existing on the base** (first
  wave): `logbook/tests/record_fields.rs`, `shackbox-ffi/src/lib.rs` (×2,
  `tq8_if` ordering), `shackbox-ffi/src/logj_if.rs:14` (an import line I did
  not touch). My new code is fmt-clean.

## Memory and stack

Measured on the host (`size`), mostly fixed byte buffers so the ARM figure
is essentially the same:

- `qso_log.o`: **text 5,469 B, data 8 B, .bss 23,200 B** (~23 kB). The .bss
  is the tail read buffer (8.5 kB), the 8-record recent list (4 kB), the
  16-record pending queue (~8.3 kB), the 64-answer worked-before cache
  (~1.3 kB) and a line buffer. **No heap.** It is always present (the
  logbook is written from every page, not only while one page is open), but
  that is well within APP.BIN's ~1.4 MB free; `RAM_MARGIN` is not touched.
- `qso_time.o`: text 948 B, .bss 12 B (the hold). `qso_ntp.o`: text 749 B,
  ~0.1 kB .bss (the live SNTP state). No heap.
- Remote-task stack: the deepest added frames each hold one 512-byte line or
  sector buffer (`scan_tail`, `fill_recent`, `wb_step`, `qso_recent`), not
  nested, so ~0.5–0.6 kB more on the remote task; `test_stack_depth` (132
  checks, 0 failed) confirms every task still fits.

## Kit calls and settings added

No app kit calls (this is base-radio firmware, not a card app). No settings
bytes in `SETTINGS.BIN`: the SNTP server and on/off are meant to live in the
operator's own file on the card (the file reader is the seam below). Three
FFI functions were added to `crates/shackbox-ffi` (listed above).

## What was NOT tested

- **Nothing ran on a radio.** Every result above is the host/simulator.
- **No ARM build** (`python3 firmware/build.py`): `arm-none-eabi-gcc` is not
  in the container. Every new file compiles clean for the host with
  `-Wall -Wextra -Werror`; the ARM compile has not been done here.
- The **FAT-image tests ran against a local Python `mkfs.vfat` stand-in**,
  not real `dosfstools`. The image is functionally valid for `fat.c` (proven
  by `test_fat`, whose only failures are the missing `fsck.vfat`), but it is
  not byte-identical to `mkfs.vfat`; run these on a machine with
  `dosfstools` (CI, Bruce's) to confirm.
- `fsck.vfat` is absent, so the `fsck()` consistency checks other FAT tests
  make did not run here (they do on CI).
- The **SNTP UDP exchange is not wired to a socket** (`qso_ntp_poll` is a
  seam): the policy and packet build/parse are tested with canned replies,
  but no datagram has gone to a server, and `qso_net_time` returns 0 until
  the Wi-Fi task drives it on a radio.
- **CALLS.IDX staleness vs the live log is not cross-checked here**: a
  present, non-empty table is trusted. The LOG app (beta.4) owns building and
  rebuilding `CALLS.IDX`; a table left stale by a crash would be trusted
  until it rebuilds. The worked-before answer is correct for a fresh table.
- `cargo test -p shackbox-ffi --release` did not finish in the container's
  10-minute per-command limit (the crate's full integration-test build is
  very large); the three new functions are covered by `c/test_logj.c`. The
  full `cargo test --workspace --release` likewise did not complete; no crate
  other than `shackbox-ffi` was changed, and that only added three pure
  wrapper functions.
- A **pre-existing sim link gap** (not this order): `aprs_tx.c` (from the
  `cloud/b4-aprs-tx` merge) calls `sbx_sb_update`/`sbx_sb_reset` with no sim
  fake, so `make sim` does not link on a clean base. I used a local,
  uncommitted `sim/fake_sb.c` only to run the all-pages test for this branch;
  the real fix belongs to that branch's owner.

## What is not done (later orders)

- The entry card and the LOG app (browse, search, edit, import, export,
  tidy, rebuild the caches), and the "awards I am working on" / needed flags
  — `cloud/b4-log-entry` and `cloud/b4-awards`.
- One-touch logging from FT8/CW/SSB/DV and the DX cluster / map / spots
  (the entry order wires those into `qso_save`).
- The SNTP socket on the radio, and the SNTP server file reader/SET row.
- A `CONTEST_ID` field in the shared record (the FFI entry has none yet, so
  the contest exchange goes in the report fields and the comment); extending
  it is `crates/logbook`'s / the awards order's to do.

## Where this order and `docs/LOGGING_DESIGN.md` differ (this order wins)

- C1.1 lists a Bloom filter (in `NEEDED.BIN`) for an instant "never" before
  a card read. `NEEDED.BIN` is the awards order's file (`cloud/b4-awards`),
  so this order answers worked-before from `CALLS.IDX` alone (a few sector
  reads via the remote task). The RAM Bloom filter is left to the awards
  cache; the answer here is still correct, just without that shortcut.
- The order says to hand CONTEST contacts to `qso_save` "with CONTEST_ID";
  the shared record from the first wave has no CONTEST_ID field, so the
  exchange is kept in the report fields (and noted). This is reported, not
  worked around by changing the record format.

## How to test it on the radio (beta.4)

1. Build with the logbook wired (it is: `card_poll` calls `qso_log_poll`).
   Log a few contacts from CONTEST and POTA; pull the card and confirm
   `\SHACKBOX\LOGS\BOOK\LOG.ADI` is valid ADIF any logger reads, each line
   ending `<EOR>` CR LF with an `APP_SHACKBOX_ID`/`CK`, and that POTA's and
   CONTEST's own files still have their contacts too.
2. Power-cut: log while writing and pull power; on restart confirm the log
   loses at most the one record being written and the id continues (no
   reuse, no gap that matters).
3. Start a card app (e.g. JT9) that logs a contact; confirm it lands in
   `LOG.ADI` and that `APPLOG.ADI` is no longer written.
4. Delete the last CONTEST contact; confirm a deletion record for its id
   appears in `LOG.ADI`.
5. With no GPS fix, confirm a contact is still logged with the time source
   `H` (held) or, once the clock is truly unknown, that the page asks for
   the time (`M`); confirm it is marked "check time" and not uploaded by
   itself (the upload side is beta.4).
6. Build `CALLS.IDX` with the LOG app (beta.4) and confirm "worked before?"
   on a page matches a full scan; with no `CALLS.IDX`, confirm it says "not
   known".
7. Measure the real RAM and the remote-task stack on the radio.
