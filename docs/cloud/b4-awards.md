# cloud/b4-awards: the AWARDS card app (beta.4)

A cloud session, no radio. Built on `origin/beta4`, pushed to
`cloud/b4-awards`. Nothing here keys, tunes or transmits, reaches the
network, or writes the log; it reads the radio's own ADIF logs and counts.
Not merged: Bruce merges.

Item 2 of docs/cloud/BETA4_APPS.md: **AWARDS** (awards, logsync) — DXCC,
WAS, VUCC, POTA and SOTA from the radio's OWN log, worked and confirmed,
by band and mode, and what is still needed; an ADIF export of the
contacts since last time, crash-safe. Read-only on the log. No SOTA (or
any) service, no data that needs a permission.

## What it does

`AWARDS.BIN` is a card app on the kit's page (apps/kit/kit_page.h), in
MENU > DIGITAL under the operator's tools. It:

- Reads the radio's own ADIF logs off the card, read-only: the main log
  `\SHACKBOX\LOGS\APPLOG.ADI` (the contacts the card apps hand back,
  numbered), every `A*.ADI` / `H*.ADI` in `\SHACKBOX\LOGS\POTA` (POTA/SOTA
  activator and hunter), and `\SHACKBOX\LOGS\EMLOG.ADI` (the emergency net
  log). Each file is read in whole records; an over-long file is trimmed
  to the last complete record. A missing, empty or damaged file is
  skipped, never a crash.
- Streams every record through the library's award tracker
  (`shackbox_awards.h`, `crates/awards`), and shows, for the slot picked:
  DXCC entities (current toward 100, deleted apart), WAS states (toward
  50), VUCC grids (6 m and up and satellite, counted across the band
  slots), POTA parks hunted and valid activations, SOTA summits chased and
  valid activations — each worked and confirmed, by Mixed / CW / Phone /
  Data where the award is band/mode-aware (DXCC, WAS).
- Shows DXCC and WAS "still needed" lists; DXCC needs no prefix table (the
  shipped ADIF entity enumeration gives the names), WAS lists the states
  not yet worked.
- Optionally loads an operator-supplied AD1C Country Files `cty.csv` from
  `\SHACKBOX\CONFIG\CTY.CSV` as the prefix table (to name needed DXCC
  entities and place calls that carry no `DXCC` field). The file is MIT
  (country-files.com); it is not shipped, the user supplies it. It is
  loaded only if it fits in the lent RAM beside the log.
- Writes an **ADIF export** of the numbered contacts above a stored
  marker to `\SHACKBOX\LOGS\EXPORT.ADI` (replacing it), then saves the new
  marker to `\SHACKBOX\LOGS\AWARDS.CFG` (`MARK=<n>`). Crash-safe: the file
  is streamed to a new cluster chain and named only when whole
  (`fat_stream_*`); the marker is written after. A power cut before the
  marker is saved re-exports the same contacts next time (idempotent).
  Only `APPLOG.ADI`'s numbered contacts are exported. Nothing is sent and
  nothing is signed — the user uploads `EXPORT.ADI` from a PC.

The console command `awards` (and `awards rescan`) prints the state,
counts and export status; receive only.

## Screens

Three views in the one page:

- **Summary** (MAIN picks the award): a row each for DXCC, WAS, VUCC, POTA
  parks, POTA activations, SOTA summits, SOTA activations, with
  worked/goal and confirmed; a footer with the slot, the counted total and
  the W/C mode; and the prefix-table state. Keys: **W/C**, **SLOT**,
  **DETAIL**, **SYNC**.
- **Detail** (per award): the count by Mixed/CW/Phone/Data (DXCC: current
  and deleted too), and the "still needed" list, paged by MAIN. Keys:
  **W/C**, **SLOT**, **BACK**.
- **Sync**: the marker (last exported number), how many are new, and
  **EXPORT**; a status line while it writes and after. Keys: **BACK**,
  **EXPORT**.

MULTI steps the slot. EXIT closes a view, then the app (back to ShackBox
where it was). A screenshot of the page in the simulator (no card, so it
shows "log: no card" and the title and EXIT key, degrading cleanly) was
taken; with a card holding a log it shows the rows above.

## Files

New, in `firmware/src/apps/awards/`:

- `awards_work.h` / `awards_work.c` — the engine core (host-testable):
  owns the tracker in lent memory and the kept copy of the main log's
  text, wraps `shackbox_awards.h` and `shackbox_logsync.h` (counts, needed
  lists, the ADIF export).
- `awards_card.c` — the card driver (firmware only): lends the engine RAM
  from a kit span, reads the logs, loads the optional table, writes the
  export and marker; a small state machine stepped by the card task's
  poll, one file a step.
- `awards_ui.c` / `awards_ui.h` — the page (gui task): the three views,
  the dials and keys.
- `awards_app.c` — the `app_def`, the console command.

Headers copied into `firmware/src/include/`: `shackbox_awards.h`,
`shackbox_logsync.h` (from `crates/shackbox-ffi/include`).

Simulator stub: `firmware/src/sim/fake_awards.c` (canned counts; the sim
links no Rust library).

Host test: `firmware/src/tests/test_awards_app.c`.

Registration (one place each): `sd_paths.h` (SDP_APP_AWARDS, CTY_FILE,
AWARDS_EXPORT, AWARDS_MARK), `menu_nav.h` (P_AWARDS, MENU_DIGI_N 45),
`menu_nav.c` (the mode row and its tile in the operator's-tools section,
its name), `app_tiles.c` (the tile), `menu_ui.c` (the I_AWARD icon — a
medal — in the enum, `draw_digi_icon` and `digi_icon`), `build.py` (APPS),
`apps/pages.mk` (AWARDS_PAGE, AWARDS_CALLS, the include), the language
files (`en.txt`, `ja.txt`, `apps.txt`; `str_id.h`/`str_en*.c` regenerated
by `tools/lang.py gen`), and the Makefile (the `awards_app` host test).

## Card files (new names, in sd_paths.h)

- `\SHACKBOX\CONFIG\CTY.CSV` — the optional AD1C prefix table, read only.
- `\SHACKBOX\LOGS\EXPORT.ADI` — the ADIF export, rewritten each export.
- `\SHACKBOX\LOGS\AWARDS.CFG` — `MARK=<n>`, the last exported number.

No new settings bytes (SETTINGS_MAP.md unchanged): the app keeps its one
piece of state in its own `AWARDS.CFG`.

## Kit calls and memory

- Kit calls used: `app_kit_spans` (existing) for the working RAM; the kit
  page shell; the card task's `card_ready` / `card_poll` / `card_busy` /
  `leaving`. **No new kit call was added.**
- Memory: the app takes the largest kit span (hundreds of kB of BOOT.BIN's
  spare, lent once) and partitions it: the tracker (`RadioAwards`, about
  34 kB), a 32 kB scratch (streaming the other logs and the export
  output), the optional prefix table, then the kept main log. It needs the
  span to be at least `work + 32 kB + 64 kB`; a smaller one shows "not
  enough memory" and no counts. No static RAM to speak of beyond the
  snapshot struct; the stack use is the gui task's (counted by
  `stack_depth.py` through `AWARDS_CALLS`).
- The simulator lends a fixed 640 kB pool (`sim/sim_app.c`
  `app_kit_spans`), added because no page app needed `app_kit_spans`
  before.

## Exact test results (all on a PC; nothing on a radio)

Run in this container:

- **`test_awards_app` (the engine, with the library's PC build):**
  `53 checks, 0 failed`. It feeds made-up ADIF contacts (K1ABC and the
  like) and checks the DXCC (by mixed/CW/phone/data, current vs deleted,
  worked vs confirmed), WAS, VUCC and POTA/SOTA counts; a relayed contact
  that counts for nothing; the WAS and DXCC "needed" lists; the ADIF
  export (records above a marker, below the marker left out, an unnumbered
  contact never exported, chunking a small buffer to drain the log in
  pieces to exactly the right total); POTA's 10-contact and SOTA's
  4-contact activations; and a `cty.csv` prefix table resolving a call
  with no DXCC field. Also run under **AddressSanitizer + UBSan**:
  `53 checks, 0 failed`, no reports.
- **`test_menu_nav`:** `6711 checks, 0 failed` (after updating the DIGITAL
  mode count to 45 and adding P_AWARDS's name; the test's hardcoded count
  was kept in step, not weakened).
- **`test_app_tiles`:** `542 checks, 0 failed`. **`test_apps`:**
  `273 checks, 0 failed`. **`test_app_cmd`:** `30 checks, 0 failed`.
  **`test_launch`** (ASan/UBSan): `60433 checks, 0 failed`.
- **Python gate tests:** `test_menu_tiles` 461/0 (the new tile has its own
  icon and section), `test_sd_paths` 195/0, `test_build_apps` 67/0,
  `tools/lang.py gen --check` 1/0, `test_lang_font.py` 280/0 (en/ja have
  the same keys; the glyph budget is fine), `test_ui_open` 15/0,
  `test_apps_page` 6/0.
- **The AWARDS simulator builds and links** (`make -f sim/sim.mk SDL=0
  build/sim/AWARDS-sim`): clean, no missing symbols, the binary runs
  headless without a crash or a sanitizer report and renders the page
  (screenshot taken; no card in this container, so it shows the no-card
  state).
- **`cargo fmt --check`:** clean. **`cargo build --release -p
  shackbox-ffi`:** builds (the awards/logsync symbols are in the library).
  No Rust crate was changed.

## Checks that did NOT run here

- **The ARM firmware build** (`python3 firmware/build.py`): `arm-none-eabi-gcc`
  is not in this container, so the ARM build and the on-target size/RAM/stack
  checks did not run. The app compiles clean with the host and simulator
  C flags; the ARM build should be run before merge.
- **The full simulator all-pages test / `test_sim_apps.py`**: these build a
  FAT card image with `mkfs.fat` and `mtools`, which are not installed here,
  so the sim could not mount a card and these tests did not run. The AWARDS
  sim itself builds, links and runs (no-card path) cleanly.
- **`make -C firmware/src test` (the whole host suite)** was not run to
  completion here (linking the 159 MB PC library for each lib-using test is
  slow); the tests that this change touches were built and run individually
  (above). `cargo test --workspace --release` and `cargo clippy` were not
  re-run in full (no Rust was changed; `cargo build -p shackbox-ffi` and
  `cargo fmt --check` passed).
- **Anything on a radio.** Not tried on a radio.

## Not done / notes

- VUCC is shown as a grid total and in its own detail line; the per-band
  VUCC grid lists and the band goals are in the library but not surfaced
  as their own view (the task named VUCC "progress", which the total and
  the detail give).
- The export is `APPLOG.ADI`-only, because only those contacts carry the
  `APP_SHACKBOX_ID` numbers the resumable export needs. POTA/SOTA and
  emergency logs are counted but not re-exported (they are already ADIF on
  the card).
- No LoTW/Club Log/QRZ/eQSL upload and no PC-companion sync: the library
  has those payloads, but they are network features and out of scope for
  this item (read-only, no network). The export file is the hand-off.
- The prefix table is optional and not shipped (licence allows it; Bruce
  decides whether to ship a `cty.csv` on the card).

## How to test it on the radio

1. Build for the radio (`python3 firmware/build.py`) and load the card
   from the build, including `\IC-705\APPS\AWARDS.BIN`.
2. On the radio, make sure there is a log: operate a little so
   `\SHACKBOX\LOGS\APPLOG.ADI` has contacts (FT8/CW/KEYER handbacks), or
   copy an ADIF log you trust to that path with a card reader. Optionally
   put a POTA/SOTA log in `\SHACKBOX\LOGS\POTA` and an `EMLOG.ADI` in
   `\SHACKBOX\LOGS`.
3. MENU > DIGITAL > (the operator's tools page) > **AWARDS**. The page
   should read the logs within a second or two and show the DXCC, WAS,
   VUCC, POTA and SOTA rows. Check the counts against what you expect from
   the log.
4. Press **W/C** (worked vs confirmed), **SLOT** / MULTI (Mixed, CW,
   Phone, Data — DXCC and WAS counts change), **DETAIL** on DXCC (current
   vs deleted, the by-mode breakdown, the needed list — page it with
   MAIN), **BACK**.
5. Optionally copy an AD1C `cty.csv` to `\SHACKBOX\CONFIG\CTY.CSV`,
   re-open the page (or `awards rescan` on the console), and check the
   prefix table line shows the entity count and the DXCC needed list now
   shows names.
6. **SYNC** > **EXPORT**: it should write `\SHACKBOX\LOGS\EXPORT.ADI` and
   save `AWARDS.CFG`. Read `EXPORT.ADI` with a card reader and confirm it
   holds the new contacts as ADIF. EXPORT again right away: "nothing new
   to export". Log another contact, re-open, EXPORT: only the new one is
   written. Pull the card during the write (optional) and confirm the old
   `EXPORT.ADI` or a whole new one is there, never a half file, and the
   marker never runs ahead of a written file.
7. Confirm the log files themselves are unchanged (read-only), that the
   app never keys the radio, and that EXIT returns to ShackBox where it
   was.

## Branch

`cloud/b4-awards`, from `origin/beta4`. Last commit: see the branch tip
(reported with the push).
