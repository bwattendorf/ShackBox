# cloud/b4-log-entry: the one-touch entry card

Branch `cloud/b4-log-entry`, from `origin/cloud/b4-rc-next`. Beta.4 logging,
part of docs/LOGGING_DESIGN.md C1.3–C1.5. **Not tried on a radio.**

This session built the entry card itself — "one entry card, the same from
every page" — and the FT8 "worked before" read. The per-page LOG keys that
open or fill the card (the FT8 73 offer, the main-screen key, the DV RX
history, the CW helper, the card apps) are specified below under "What is
not done" with the exact wiring each needs; they are not wired yet.

## What it does

`qso_offer(draft)` opens one popup card (480 × 272), the same from every
page, filled in for the operator so a contact is saved with one touch:

- **CALL** (tappable), band, frequency, mode and submode, **UTC and its
  source** (G/N/H/M), **RST sent/received**, **GRID**; a **DUPE** marker
  (amber) when the same call/band/mode-class/UTC-day is already in the log,
  and it still saves. **MORE** holds NAME, STATE (with a "?" when it is a
  guess), county, IOTA, SOTA, SIG and SIG INFO, their park/ref and a
  comment.
- **PATH** steps Direct → Via repeater → Internet → Satellite (then its
  name), preset from what the radio is doing: a repeater shift (duplex) →
  Repeater, Network Terminal on → Internet, else Direct. It becomes ADIF
  `PROP_MODE` (none / RPT / INTERNET / SAT + SAT_NAME).
- **SAVE** builds the `sbx_logj_entry` and hands it to `qso_save` (the one
  whole-radio logbook, app/qso_log.c); the operator's own call comes from
  SET > My Station (`ft8_call`). It keys and tunes nothing.
- With **no clock** (time source M) the time field is tapped to type the
  UTC time (and the date if none is held); the record is marked M.
- The **"needed" line** (the fourth line, green) calls `qso_needed_line`,
  which is a weak stub here (an empty line) until cloud/b4-log-needed lands
  its NEEDED engine; the card then shows "NEW STATE …" etc. with no change
  to the card.
- The **web keyboard**'s Enter is allowed on every field of the card
  (`ui_entry_web_enter_ok`), because saving a log entry sends nothing on
  the air.

`qso_offer_from_radio()` builds the draft from the radio now and, for a DV
mode, takes the call from the last call received (call_log); it is the
entry point a main-screen/DV LOG key would call.

The FT8 page now draws a call **dim** when it has been **worked before** on
this band and mode class, from the logbook's read side
(`qso_worked_ask`/`qso_worked_answer`, app/ft8_ui.c `worked_before`).

A **console command** drives the card for the screen simulator:
`qso offer [CALL]` (open it, filled from the radio), `qso close`,
`qso page` (read it, a line a field).

## Screens (simulator, English)

`firmware/src/sim` + `tools/test_sim_all_pages.py` render the radio's
screen headless. Shots taken this session (in the session scratchpad, not
committed):

- `qso_entry_en.png` — the card for W1AW on 20 m USB, time from UTC (G).
- `qso_entry_dupe_en.png` — K1ABC on 20 m with the DUPE marker.
- `qso_entry_path_en.png` — PATH stepped to Internet.
- `qso_entry_more_en.png` — the MORE card (NAME, ST/County, IOTA/SOTA,
  SIG/SIG INFO, Park/ref, Comment).

**Japanese screens were NOT rendered.** The strings are in
`firmware/src/ui/lang/ja.txt` (QSO_*), carried into the table by
`tools/lang.py gen` and checked by the lang tests, but the simulator needs
a FAT card with the Japanese LANG files to render Japanese, which this
machine could build only after installing mtools/dosfstools; the Japanese
card itself was not assembled. Render the JA card on the bench (`-l`) and
check the text fits.

## Files

New:
- `firmware/src/app/qso_entry_logic.{c,h}` — the pure logic (no LVGL): the
  radio mode → ADIF mode/submode map (the DV kind in the submode), the
  PATH → PROP_MODE map, report defaults, a draft → `sbx_logj_entry`, the
  band and mode-class maps and the duplicate check. The card and the
  simulator use these, so neither needs the logbook library.
- `firmware/src/app/qso_entry.{c,h}` — the LVGL card, `qso_draft_init`,
  `qso_offer`, `qso_offer_from_radio`, the console `say`.
- `firmware/src/app/qso_needed.h` + `qso_needed_stub.c` — the seam to the
  NEEDED engine (weak `qso_needed_line`).
- `firmware/src/tests/test_qso_entry.c` — the host test (92 checks).

Touched (lines):
- `firmware/src/app/ft8_ui.c` — `worked_before` wired to the logbook read
  side (9 lines) + `#include "qso_log.h"` (1).
- `firmware/src/app/ui_cmd.c` — the `qso` console command (~24 lines) +
  include (1) + the command-table row (1).
- `firmware/src/sim/fake_qso.c` — one canned recent contact so DUPE can be
  shot, and stand-ins for `sbx_logj_band_id`/`sbx_logj_mode_class` (the
  simulator does not link the logbook library) (~30 lines, simulator only).
- `firmware/src/Makefile` — the three new files in APP_SRC (the real ARM
  build) and `qso_entry` in TESTS.
- Language files (own "Register QSO ENTRY" commit): en.txt, ja.txt and the
  generated str_id.h, str_en.c, str_en_base.c.

## Settings added

None. The entry card adds no settings byte. (The "log FT8 without asking"
setting is part of the FT8-73 offer, which is not wired this session — see
below — so no reader exists for it yet; a setting nothing reads would be a
bug, so it was not added.)

## Kit calls added

None. Card apps hand a contact back through the existing `kit_out_log`
(apps/kit/kit_launch.h); the base radio already saves it with
`qso_save_adif` (app/apps.c). A card-app LOG key only has to build an ADIF
record and call `kit_out_log` — no new kit call is needed.

## Memory and stack

The real ARM build (arm-none-eabi-gcc on the PATH, `--system-gcc`; the
Rust library built for `armv7a-none-eabihf`) links: **APP.BIN is 2,507,616
bytes** at 0x20100000. The build's `stack_depth` check passed — every
task's margin is positive (the gui task 12,116 bytes left of 32,768, dig
22,248 of 24,576, and so on). The card is a popup built on demand (no
static page buffers); its state is one small `k` struct in `.bss`.
`RAM_MARGIN` and the stack margins are untouched. (The ARM gcc here is the
system 13.2, not the pinned 9-2020-q2, so the exact byte counts are
indicative; the SHARC/DSPPROG part of build.py was not run — it needs the
SHARC toolchain fetch, which this item does not touch.)

## Tests

- `test_qso_entry` (host): 92 checks, 0 failed — the mode/submode map, the
  PATH→PROP map, report defaults, the draft→record build (Direct, a DV
  reflector/Internet, a satellite), the PATH-from-state priority, the band
  and mode-class maps, and the duplicate check (same/other band, class,
  day; case-insensitive call; empty call).
- `test_sim_all_pages`: 1377 checks, 0 failed (the FT8 page, which this
  session edited, still passes).
- Full host suite (`make -C firmware/src test`): **19,203,867 checks, 0
  real failures**, including `test_qso_entry` 92/0, `test_tx_paths`
  66,934/0 and `test_stack_depth` 151/0. (Two ASan tests — `meter_draw`,
  `layout_mem` — and `test_relink` showed up in the suite run: the two
  ASan ones fail only on this sandbox's shared-library ordering and pass
  with `LD_PRELOAD=$(gcc -print-file-name=libasan.so)` — 18 and 33 checks,
  0 failed; `test_relink` passes standalone, 23/0, the suite failure was a
  parallel-run race. None touch this item's files.)
- The ARM build links APP.BIN (above); `test_tx_paths` 66,934/0 and
  `test_stack_depth` 151/0 both pass.
- `cargo test --workspace --release`: this item changed **no Rust**, so it
  reflects the base `cloud/b4-rc-next`. **`cargo clippy -D warnings` and
  `cargo fmt --check` both fail on PRE-EXISTING issues in files this item
  did not touch** — clippy `manual_c_str_literals` in
  `crates/shackbox-ffi/tests/needed_e2e.rs` (lines 81, 100), and four fmt
  diffs (e.g. `crates/shackbox-ffi/src/logj_if.rs`). These are on the base
  branch, not introduced here (this item adds no lines to crates/). Left
  for the owner of that code (the needed/store work).

## What is NOT done (and how to finish it)

The entry card is ready; these per-page LOG triggers are not wired. Each is
small; none was done blind without a radio, to avoid the transmit paths and
the card apps' own binaries.

1. **FT8/FT4 LOG on 73, with "log FT8 without asking".** On the sequencer
   reaching state 6 (73) with a contact in progress (`sbx_ft8q_state`,
   shackbox_ft8q.h), build a draft from the worked call, its grid, both
   reports and the slot-start time, then `qso_offer(&d)` — or, if a new
   SET > Function "log FT8 without asking" byte (OFF by default) is on,
   `qso_save` without the card. The sequencer has no getter for the peer
   call/grid/reports yet, so add one to crates/ft8 (`qso.rs`) and
   crates/shackbox-ffi, or fill the draft from the FT8 page's answered
   decode (ft8_ui `reply()` stores the line it answered). Radio test:
   finish an FT8 QSO on the bench, check the card offers and the saved
   record's call/grid/reports/band/mode(FT8)/time.
2. **Main-screen LOG for SSB/AM/FM/CW and the DV modes.** A key that calls
   `qso_offer_from_radio()` (already built). The clean place is a FUNC tile
   or a soft key — both live in large shared files (radio_ui.c / the FUNC
   list), so it needs a shared-list change. Radio test: on each mode, press
   LOG, type a call, SAVE; for a DV mode, check the last RX call is filled.
3. **DV RX history / call card LOG.** A LOG key on the RX HISTORY rows and
   the call card (app/call_ui.c, call_log) that calls `qso_offer` with the
   row's call, the DV kind as the mode and the preset PATH. call_ui.c is on
   the "avoid" list, so keep the change to a few lines and report it.
4. **CW LOG from the helper/skimmer.** A LOG key on the CW contact helper
   or the skimmer's picked station → `qso_offer` with the call and RST.
5. **Card apps (JS8, PSK, RTTY, Olivia, Hell, FreeDV, SSTV).** A LOG key in
   each app that builds an ADIF record from what the app knows and calls
   `kit_out_log` (the base radio saves it via `qso_save_adif`). Each app has
   its own key layout; a shared helper in apps/kit (build the record with
   `sbx_logj_write`, call `kit_out_log`) would keep each app to a few lines.

Not in this order (built elsewhere): the NEEDED engine (b4-log-needed),
the NEEDED flags and award answers, uploads, the LOG app (b4-log-app).

## Steps to test on the radio

1. Load a bench build with this branch merged. Open the card from the USB
   console: `qso offer K1ABC`, then `qso page`; check the fields and SAVE.
2. Check SAVE writes a record to `\SHACKBOX\LOGS\BOOK\LOG.ADI` (read it, or
   `qso page` before/after), the time source is right (G with a GPS fix, M
   with none), and PATH presets Repeater with a repeater shift and Internet
   in Network Terminal.
3. On the FT8 page, with contacts in the log, check a worked call draws dim
   (needs CALLS.IDX built by the LOG app or an import).
4. Render the Japanese card (`-l` / a Japanese card) and check every label
   fits and no key runs off the screen.
