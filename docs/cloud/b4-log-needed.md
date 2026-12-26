# cloud/b4-log-needed — "is this station needed?" flags

The one answer, shown the same way on every list, for every station the
radio decodes, spots or hears: needed, worked, or not counting, with the
reason — and the text the "Awards I am working on" page writes
(`AWARDS.TXT`). Built on branch `cloud/b4-log-needed` from
`origin/cloud/b4-rc-next`, after `crates/needed` and
`firmware/src/app/qso_log.h` had landed there.

**No radio. Nothing here was tried on a radio.** The flag engine, its text,
the file formats, the card owner that builds/loads BOOK\NEEDED.BIN, the
on-screen marks, the SET toggles, the "Awards I flag" page and the alert
sound are built and tested on a PC against the library's host build and
shown in the simulator; the radio build and the on-air behaviour are the
laptop's and Bruce's (see "What is not done").

## Reviewed and corrected on the laptop (2026-12-26)

This section is how it is now; where the sessions below say otherwise, they
are out of date.

- **Two tasks, one store.** `needed.c` has a mutex over each use of the live
  store. The screen waits 3 ms at most, then shows no mark that once and
  draws again (`needed_gen()`). A rebuild fills a second store; the two are
  swapped. The last 32 rows' marks are remembered.
- **The log** (`needed_card.c`) is read through an 8 kB window, one a poll of
  the remote task, any size. What the log's writer appends
  (`qso_log_status().written`) is read back and folded in within a poll or
  two, whoever logged it. An edit or a deletion: one rebuild once the log is
  quiet for 30 s (5 min at most after the first).
- **NEEDED.BIN** (version 2) holds how many bytes of `LOG.ADI` it covers and
  a check value of the last 64 of them. The newest contact number no longer
  decides: an edit or a deletion does not raise it. It is not written between
  an edit and its rebuild.
- **A card error or no heap**: no marks, the reason in the log, again after
  10 s, then longer (10 min at most). A list or the table of edited contacts
  that is full is said in the log.
- **RX HISTORY**: `call_path.c` decides direct, repeater or network for the
  mark and for LOG, from what was noted in the entry when the call came.
- **The sound** goes through `morse_play_greet`; the best new decode of a
  slot sounds, never those there when the page opens.
- **Memory**: about 38 kB while on; while the whole log is read, 20 kB more
  and a second store of 38 kB (without room for that the marks are blank
  until it is done). Nothing but the mutex when off.

- **Entity, zone, continent** (`dxcc.c`, `dxcc_tab.c` made by
  `firmware/tools/mkdxcc.py` from the Country Files' `cty.csv`, MIT, without
  its whole calls: 11.5 kB of flash). One look-up for the station heard and
  for a logged contact without `DXCC`. An unsure entity: `E?` at most; in the
  log it counts as worked for the likely entity (and the USA for an American
  call), never as confirmed. A contact in an entity of several zones, zone not
  known: all of them count as worked. So "new" is said too seldom, not falsely.
- **State** (`needed_who.c`): the saved online record through `stn_ask()`
  (one question a call a minute, only for calls it could help), or the POTA
  spot's `locationDesc` when the park is in one state.
- **LOG.STA**: read before the log in a rebuild; 2 bits a contact number
  (32 kB at most, for 131,072 contacts; nothing without a confirmation in
  it). The last line of a contact and service stands. A new confirmation asks
  for one rebuild like an edit; other lines do not. `NEEDED.BIN` has 20 bytes
  after the store: how far into LOG.STA, its check value, and the entity
  table it was built with; a `NEEDED.BIN` without them is rebuilt.

**Open:** no marks in the card apps (CW skimmer). An IOTA number is never
known for a station heard. A confirmation is not tied to the contact's
revision. The entity table is as old as the firmware: `mkdxcc.py` with a new
`cty.csv` makes a new one, and the store is then rebuilt by itself.

## Session 3 (continuation, 2026-12-25): the marks, settings, page and sound

`origin/cloud/b4-log-entry` was merged first (it adds LOG keys to the same
lists). Then, each its own commit, pushed after each step:

- **`needed_mark()`** (needed.c/.h): the one-line row prefix — the engine's
  letter (`E`, `Eb`, `S`, `S?`, `?`, `-`) and a space. The letter already
  tells every flag apart in grey-scale, so a list row only prepends it.
  `test_needed` +8 (166/0).
- **The marks on the lists** (each the letter before the call):
  - FT8/FT4 decode list (`ft8_ui.c`) — simulator picture confirms
    `E 5B4XYZ`, `S? G4ABC`, `Eb VE3ABC`, `? K1ABC`, etc.
  - POTA/SOTA spots (`pota_ui.c`) — the spot's park/summit reference.
  - DV RX HISTORY (`call_ui.c`, avoid-list: one mark block + a small
    ADIF-mode helper) — simulator picture confirms `S? LU1JKL`, `Eb VE3GHI`,
    `? K1ABC`.
  - The entry card's line came in with the merge (`qso_needed.c` →
    `needed_line`).
  The sim's `fake_needed.c` renders a deterministic cosmetic flag per call
  so the pictures show the marks; the radio links the real engine.
- **SET > Function > Needed Marks / Needed Sound** (both OFF by default),
  settings bytes 901/902 (`NEEDED_SAVED_ON` 0x5A). The card owner reads the
  switch each recheck and turns the engine on (lends the heap, loads
  BOOK\AWARDS.TXT for the on-mask, all awards when it is missing) or off,
  and sets the UTC. `test_settings` bytes + round-trip, `test_settings_bytes`
  217/0. Simulator picture confirms both rows OFF.
- **The "Awards I Flag" page** (SET > Function > Awards to Flag, `P_AWARDSEL`,
  an IS_LIST page of the 32 awards, each ON/OFF, a tap flips it). On leave
  the remote task writes BOOK\AWARDS.TXT and tells the engine. `test_menu_nav`
  registers the page (9157/0). Simulator pictures confirm the list and a
  toggle (DXCC CW off).
- **The alert sound** on a new FT8/FT4 decode: the newest decode goes to
  `needed_sound()` (silent while transmitting, a call at most once in ten
  minutes, never a guess); a di-dah for a new one, a dit for new-on-
  band/mode, through `morse_play` (the receive-side side tone, never a
  transmit path — `test_tx_paths` 68067/0). OFF by default; the tones are
  Bruce's to tune at the bench.
- **English and Japanese** for every new SET row and the page title; the
  award names come localized from the engine. `test_lang` 3503/0. (Japanese
  pixel pictures need a card's LANG.TXT, which this cloud container cannot
  make — no mkfs.fat; the JA strings are in ja.txt and verified by
  test_lang. The EN pictures show the layout.)

Checks after the work (host tests that need `mkfs.vfat` can't run in this
container — a pre-existing limit, not a regression): test_needed 166/0,
test_needed_card 13/0, test_menu_nav 9157/0, test_settings_bytes 217/0,
test_lang 3503/0, test_gui_task 18/0, test_tx_paths 68067/0,
test_stack_depth 151/0; `make sim` clean.

### Not done this session, with the reason

- **The CW skimmer mark, and the "words on touch" via the station page.**
  Both are blocked by the same app-platform barrier, not by time: a card
  app (`apps/cwskim`) is a separate image that links only the app kit, and
  the station page (`stn_ui.c`) is in `KIT_STATION_SRC` — compiled into the
  card apps too — while the needed engine and its store live in APP.BIN's
  heap and need the logbook. There is no synchronous app→base query that
  returns a string, so neither can call `needed_flag`/`needed_mark` without
  new app-platform plumbing (a beta.4 app-kit feature). The entry card
  already shows the needed line (the words) at log time; the mark letters
  are the at-a-glance signal on the lists. For the FT8/POTA/RX-history
  holds, the station page is the natural detail surface but is shared with
  the card apps, so it stays for the app-kit work.
- **The alert sound on the other lists** (POTA/SOTA, DV heard): wired on
  FT8/FT4 only this session; the same `needed_sound()` call fits each list's
  new-row path when added.
- **Japanese pixel screenshots**: not producible in this container (no
  mkfs.fat to make a card for LANG.TXT); the JA strings are present and
  checked by test_lang.
- **A streaming rebuild** for a logbook larger than the heap can lend
  (still left "not indexed" with a logged reason).


## Session 2 (continuation, 2026-12-25): the card owner

The branch was synced with `origin/cloud/b4-rc-next` (the engine had been
merged there; `qso_needed_line` became `needed_line`, and the base added
`app/qso_resolve.c`, which this work reuses). Then **step 1 of the "What is
NOT done" list was built: the card owner (`app/needed_card.c`)** — see "The
card owner" below. It is driven from `main.c card_poll`, host-tested
(`test_needed_card`, 15 checks), and the simulator, `test_gui_task`,
`test_tx_paths` and `test_stack_depth` all stay green.

The remaining steps from the order (the marks on each list, the "Awards I
am working on" page, the SET on/off and sound toggles, the alert tone) are
deep edits to large shared UI files that the sibling branch `cloud/b4-log-
entry` is editing at the same time (it adds LOG keys to the very same
lists), plus a new page's icon/section/page-number/language registration
and contested settings bytes — none of it verifiable on a radio from this
cloud session. Rather than push a dozen blind, unverifiable edits into
shared pages other branches are merging, they are left with the ready,
tested entry points below and the exact wiring in "What is NOT done", for
the laptop/radio session where they can be seen. The engine, its text, the
file formats and the card owner are the finished, tested foundation.

## The card owner (needed_card.c)

`app/needed_card.c`, called from `main.c card_poll` beside `qso_log_poll`:
- loads `BOOK\NEEDED.BIN` and accepts it only when it was built through the
  logbook's current newest contact id (else it is stale);
- when missing or stale, rebuilds from `BOOK\LOG.ADI` through
  `qso_resolve` (the newest revision of each contact wins; a deleted
  contact counts for nothing — the same rule `crates/logbook::merge` uses),
  folding the winning records into the store, and saves `NEEDED.BIN`;
- lends the log buffer and the id table from the heap (nothing big on the
  remote task's 8 kB stack) and frees them after; a log too large for the
  heap to lend is left "not indexed" with a logged reason, never a partial
  misleading index (**the streaming rebuild is the one remaining TODO
  here**; today it indexes a log that fits a lent heap buffer, which covers
  a realistic beta log but not the 50k–100k-contact goal).
`needed_card_recheck()` asks for a load/rebuild at the next poll (to be
called when the flags are turned on in SET, and after a contact is logged).

## What it does

`firmware/src/app/needed.c` / `needed.h` is the radio glue over
shackbox-modes' award-rules engine (`crates/needed`, the `sbx_needed_*`
interface in `crates/shackbox-ffi/include/shackbox_needed.h`):

- **One store, in heap, only while on.** `needed_set_on(1, mask)` lends the
  store (29,559 bytes measured) from the FreeRTOS heap; `needed_set_on(0,…)`
  gives it back, so **off costs no heap** (only ~0.4 kB of fixed module
  `.bss`: the sound ring and a few scalars). It never lowers `RAM_MARGIN`.
- **One call every list makes:** `needed_flag(call, band, mode, submode,
  path, extra, &out)`. `path` is direct / repeater / hotspot / satellite;
  `extra` carries the grid, state (sure or a guess with candidates), park,
  summit, IOTA, DXCC entity and a wanted flag. It fills a `needed_result`:
  the one flag, how many more awards also flag the station, the "maybe"
  count for a guessed state, the top reason, and the **letter + shape +
  colour** to draw.
- **A mark that reads in grey-scale.** Never colour alone: a letter
  (`E` entity, `Z` zone/continent, `S` state, `G` grid, `I` island,
  `X` prefix, `P`/`T` park/summit, `W` wanted, with `b`/`m` for
  new-on-band/mode, `?` worked-not-confirmed, `S?` a guessed state,
  `-` does-not-count), a bar shape (solid = new, hollow = new-on-band/mode
  or a guess, dotted = worked-not-confirmed, none), and a theme colour
  (orange / sky / yellow / grey — no red against green).
- **Path handling:** a station through a repeater (`PROP_MODE RPT`) or a
  hotspot/reflector/internet link shows `-` on every award with
  "via a repeater" / "via a hotspot or link".
- **Words for a touched row** (`needed_detail_text`) and the entry card's
  one line (`qso_needed_line`), in **English and Japanese**, keyed off the
  engine's stable reason/status numbers — our own wording, copied from
  nothing. Includes the order's specific sentences (DV counts as Phone,
  60 m counts for nothing, satellite only for the Satellite award, …).
- **The alert sound** (`needed_sound`): a two-tone for a brand new one, a
  tick for new-on-band/mode; **off by default**, never while transmitting,
  never twice for one call within ten minutes, never for a guess.
- **`AWARDS.TXT`** read into the on-mask (`needed_awards_load`) and written
  back from a mask (`needed_awards_save`), round-tripping the family/variant
  keywords the engine's own parser uses; `needed_award_key/name/checked`
  back the "Awards I am working on" page (each award on/off with its
  variants, and whether its rules were checked against the sponsor).
- **The store on the card:** `needed_store_load(bytes, len, log_id)` loads
  `BOOK\NEEDED.BIN` and **refuses a store built for an older log** (shown as
  "log not indexed" until a re-index); `needed_index_begin/add_adif/done`
  re-index by streaming the logbook; `needed_after_save` folds a new contact
  as it is logged. Entity resolution reuses the shared awards prefix table
  (`CTY.CSV`): **needed adds no second prefix table** (see below).

## Screens

No on-screen view was added in this session (see "What is not done"). The
simulator's all-pages tour renders every existing page unchanged with the
module present (flags faked off): `test_sim_all_pages` 1377 checks, 0
failed. The marks, the "Awards I am working on" page and the alert tone are
the beta.4 wiring step.

## Files

New:
- `firmware/src/app/needed.h`, `firmware/src/app/needed.c` — the module.
- `firmware/src/tests/test_needed.c` — the host test.
- `firmware/src/include/shackbox_needed.h` — the committed copy of the FFI
  header (byte-identical to `crates/shackbox-ffi/include`), as every other
  `shackbox_*.h` the firmware build uses.
- `firmware/src/sim/fake_needed.c` — the simulator's stand-in (flags off),
  as `sim/fake_qso.c` fakes the on-card logbook.

Shared lists (added lines only):
- `Register NEEDED` commit: `firmware/src/Makefile` `APP_SRC += app/needed.c`
  and `TESTS += needed` with `TEST_SRC_needed`.
- `Register NEEDED in the simulator and firmware include` commit:
  `sim/sim.mk` `SIM_NOT += app/needed.c`, the sim fake, and the include copy.
  (A second registration commit only because the sim/include need surfaced
  after the first one; the branch is never force-pushed.)

## Kit calls / settings added

- **No app-kit call was added.** `needed.c` is a plain firmware module the
  pages call directly; it does not run as a card app.
- **No new settings bytes were taken** from `firmware/docs/SETTINGS_MAP.md`.
  The awards choice and the on/off are files on the card (`AWARDS.TXT` in
  `\SHACKBOX\CONFIG`, read by `needed_awards_load`), not settings bytes, so
  no byte renumbering collides with the other beta.4 branches. When the
  on/off and sound toggles are wired to SET in beta.4, they will claim free
  bytes from SETTINGS_MAP.md then and be listed there.
- **No `sd_paths` / `card_folders.txt` change yet.** The store reuses the
  existing `SDP_BOOK` folder; `BOOK\NEEDED.BIN` needs one new name constant
  in `fs/sd_paths.h` when the card glue (`needed_card.c`) is wired — left for
  the wiring step so the shared-list change lands with its only user.

## Deviation from the order (item 2, the prefix table)

The order's item 2 asks for "one packed prefix table file on the card (made
by a small tool from cty.csv), about 45 kB loaded. No second prefix table in
the firmware." The firmware already loads the operator's `CTY.CSV` for the
AWARDS app (`crates/awards`), so to honour "no second prefix table" I did
**not** add a tool or a second table: `needed_flag` takes the entity in
`extra.dxcc` (the caller fills it from the shared awards table), and nothing
in `needed` resolves prefixes itself. Per the order's rule "where it and this
order differ, this order wins; say so" — this is the one place I read item 2
conservatively to avoid duplicating prefix infrastructure owned by the
AWARDS branch. If a standalone packed table is still wanted, it should be the
AWARDS app's `CTY.CSV` loader, shared.

## Exact test results (this session, on this host)

- `test_needed` (via `make -C firmware/src test TESTS=needed`): **158 checks,
  0 failed.** Covers: a prepared log folded in; a new entity → `E`/solid; a
  new state on Phone simplex → `S`/solid and via a repeater → `-` (reason
  via-repeater) and via a hotspot → `-` (reason via-link); FT8 on 60 m → `-`
  (reason 60 m); the grey-scale test (new-entity, new-state, does-not-count
  and a guessed state all have distinct letter+shape pairs, and a guess is
  never a solid "new" bar); a store built for log 100 refused as of log 50
  ("not indexed") and accepted as of 100; the heap freed on off and re-index
  after on; the sound rules (new → two-tone once, silent again within ten
  minutes, sounds after; new-band/mode → tick; a guess, worked-not-confirmed,
  off, and transmitting → silent); a detail line per on-award in English and
  Japanese; the entry-card line; and `AWARDS.TXT` round-tripping the mask and
  a damaged file never failing. Both English and Japanese reason/status/award
  strings are checked present and non-empty.
- `firmware/tools/test_tx_paths.py`: **66,736 checks, 0 failed** — needed.c
  adds no transmit path.
- `firmware/tools/test_stack_depth.py`: **151 checks, 0 failed.**
- `make -C firmware/src sim` (full APP + simulator, PC gcc): **builds clean**
  (`needed.c` compiles with `-Wall -Wextra`, no warnings; `build/sim/
  shackbox-sim` links).
- `python3 firmware/tools/test_sim_all_pages.py`: **1377 checks, 0 failed**
  (every page still renders with the module present).
- `cargo test -p needed --release`: **7 passed, 0 failed.**
- `cargo build --release -p shackbox-ffi` (the host lib the tests link):
  **ok.**

## Memory and stack

- Store (flags ON): **29,559 bytes** from the heap (freed when OFF).
  `BOOK\NEEDED.BIN` ≤ **29,438 bytes**. Target was under 120 kB → met with
  wide margin. `RAM_MARGIN` untouched.
- Fixed module `.bss` (always resident): ~0.4 kB (the 16-entry sound ring
  plus a handful of scalars). OFF costs only this.
- Stack: `needed_flag` and the folding use a scratch contact plus its
  strings on the stack (`struct adif_bufs`, ~0.2 kB) — no recursion, no
  allocation on the hot path. `test_stack_depth.py` passes.
- Timing: `needed_flag` ~**0.8 µs/call** on this x86 host with five awards
  on (the Cortex-A9 will be slower but still far below a list refresh).

## Checks that did NOT run (not a pass)

- **`python3 firmware/build.py` (the real ARM radio build): NOT RUN.** It
  fetches Arm's GNU Arm Embedded Toolchain from arm.com, which this cloud
  environment's network does not allow (only package registries and GitHub),
  and no `arm-none-eabi-gcc` is on the PATH. `needed.c` was instead compiled
  with the host gcc under the firmware's include/define set (and in the full
  simulator APP build) with no warnings, but the ARM link, its RAM figures
  and `--gc-sections` were not exercised. Must be built on a machine with
  the toolchain before the radio test.
- **`cargo test --workspace --release`, `clippy -D warnings`, `cargo fmt
  --check`: run only for the `needed` crate / the FFI build, not the whole
  workspace.** This session changed **no Rust** (only C, the Makefile, the
  sim and docs), so the workspace Rust results are unaffected; the full
  workspace suite was not re-run here.
- **The full `make -C firmware/src test` host suite**: the new `test_needed`
  passes; `test_tx_paths` and `test_stack_depth` pass. The rest of the suite
  reports pre-existing failures in this cloud container because `mkfs.vfat`
  is not installed (every FAT / card-image test fails identically on the
  pristine `origin/cloud/b4-rc-next`, verified by stashing this change).
  Those failures are unrelated to this branch.

## What is NOT done (and exactly how to wire it)

DONE and tested so far: the engine and its text (session 1) and **the card
owner, step 1 below (session 2)**. Still to wire — all deep edits to shared
UI files the sibling `cloud/b4-log-entry` is editing at the same time, and
none verifiable on a radio from this cloud session, so left with ready,
tested entry points:

1. **The card glue — DONE** (`app/needed_card.c`, called from `main.c
   card_poll`; `BOOK_NEEDED_FILE` added to `fs/sd_paths.h`). Loads/rebuilds
   `BOOK\NEEDED.BIN` (newest revision, deleted left out, via `qso_resolve`).
   Remaining sub-TODO: the **streaming rebuild** for a log larger than the
   heap can lend in one buffer (today such a log is left "not indexed" with
   a logged reason — correct, but it caps the full index at a heap-sized
   log). `needed_card_recheck()` must be called when SET turns the flags on
   and after a contact is logged.
2. **The list call sites** (keep each edit small; `b4-log-entry` edits the
   same lists). For each row call `needed_flag(call, band, mode, submode,
   path, &extra, &out)` and, if `out.on` and `out.letter[0]`, draw the bar
   (`out.shape`) and `out.letter` at the row's left in `out.colour`; on a
   row touch show `needed_detail_text(...)`. Use `qso_resolve`/the station
   look-up to fill `extra` (entity from the call, grid from the message):
   - FT8/FT4 decode list — `app/ft8_ui.c` (`path` DIRECT; grid from the
     message's grid; `extra.dxcc` from the call via the awards table).
   - CW skimmer — `apps/cwskim` (the card app; `path` DIRECT).
   - POTA/SOTA spot lists — `app/pota_ui.c` (`extra.park`/`.summit` set).
   - D-STAR/DMR/C4FM last-heard and RX history — `app/stn_heard.c` /
     `heard`: `path` = REPEATER or HOTSPOT **as it is now** (so every row
     shows `-` "via a repeater"/"via a hotspot" — the engine already does
     this), DIRECT only on simplex.
   - The entry card line already asks the engine, through the base's
     `app/qso_needed.c` → `needed_line` (renamed from `qso_needed_line`).
   Avoid-list files (`call_ui.c`, `call_log*`, `dr.c`) still **not edited**.
3. **The "Awards I am working on" page**: each award on/off with its
   variants, "worked is enough" vs "must be confirmed", the home location
   for the distance rules, the priority order; it writes `AWARDS.TXT` in
   `\SHACKBOX\CONFIG` (read on the card into the on-mask by
   `needed_awards_load`, written by `needed_awards_save`; `needed_award_key
   /name/checked` back the rows). It needs its own distinct icon and its
   tile in its menu section (Bruce's beta.4 rule; the icon/section test),
   a page number, and EN/JA names — the multi-file registration. The model
   (`needed_awards_*`, `needed_set_home/here`) is done and tested; the LVGL
   page is not drawn. `needed_card.c` should also load `AWARDS.TXT` into the
   mask (default a sensible set when the file is absent) and pass it to
   `needed_set_on`.
4. **The SET toggles** "Needed marks" and "Needed sound" in `app/menu_ui.c`
   under SET > Function, both OFF by default, two free bytes carved from
   `struct settings.pad900[24]` (`fs`/`rtos/settings.h`; the high end, as
   `sleep`/`setup_done` did), with `test_settings` cases. At start and on a
   change: `needed_set_on(on, mask)`, `needed_card_recheck()`, and
   `needed_set_now(date, time)` from the radio clock.
5. **The alert tone** through the speaker from `needed_sound(on, flag,
   call, tx_active, now_ms)` when a new row appears (the decision — two-tone
   / tick, never while transmitting, never twice in ten minutes, never for a
   guess — is done and tested; only the sidetone call is unwired).
6. **English and Japanese + simulator pictures** of each changed page. The
   engine's reason/status/flag text is already EN+JA in `needed.c`; the page
   titles and SET rows need their str_id EN/JA entries, and each changed
   page needs a simulator screenshot checked for fit in both languages.

## Steps to test it on the radio (when wired)

1. Build the card with the ARM toolchain (`python3 firmware/build.py`); load
   APP.BIN over USB.
2. Put an `AWARDS.TXT` and a `CTY.CSV` in `\SHACKBOX\CONFIG`, and an
   `LOG.ADI` with a few made-up contacts in `\SHACKBOX\LOGS\BOOK`.
3. Turn **needed flags** on. Confirm `NEEDED.BIN` is built (watch for "log
   not indexed" clearing), and that turning it off frees the ~29 kB (`info`
   heap before/after).
4. On the FT8 page, confirm a decode from a worked+confirmed station shows no
   mark; a new entity shows `E`/solid; a station on 60 m shows `-`.
5. On a DV page, confirm a station through a repeater shows `-` with
   "via a repeater", and a simplex station a real flag.
6. Touch a row and read the per-award words; switch the radio to Japanese and
   read them again.
7. With the alert sound on, confirm a new one gives a two-tone once, nothing
   on the same call again soon, nothing while transmitting.

## Test results (session 2, after the card owner + the base merge)

- `test_needed`: 158 checks, 0 failed.
- `test_needed_card`: 15 checks, 0 failed (the fake-card rebuild/load/stale
  cases above).
- `make sim` builds clean (`needed_card.c` compiles in the APP build; the
  simulator links with `fake_needed.c` off and `fake_qso.c`'s
  `qso_log_status`).
- `test_sim_all_pages`: 1377 checks, 0 failed (every page still renders).
- `test_gui_task`: 18 checks, 0 failed (only the gui task draws; the card
  owner runs on the remote task).
- `test_tx_paths`: 68,067 / 0; `test_stack_depth`: 151 / 0.
- The ARM build (`firmware/build.py`) still did NOT run (no toolchain in
  this cloud); `main.c`'s two-line hook (include + `needed_card_poll()`) is
  validated only by eye and the sim's exclusion of `main.c`, not compiled
  here for ARM.

## Commits on this branch

On `cloud/b4-log-needed`, in order (all authored and committed as
`local <local@localhost>`):
1. `needed flags: the award-rules glue every list asks` — the module + host test.
2. `Register NEEDED` — `APP_SRC` / `TESTS` lines.
3. `Register NEEDED in the simulator and firmware include` — `SIM_NOT`, the
   sim fake, the include header copy.
4. report + manual section.
5. (session 2) merge of `origin/cloud/b4-rc-next`.
6. `needed flags: the card owner builds and loads BOOK\NEEDED.BIN` —
   `needed_card.c/.h`, `test_needed_card.c`, the `main.c card_poll` hook.
7. `Register NEEDED card owner` — `APP_SRC`, `TESTS`, `BOOK_NEEDED_FILE`.
8. this report update.

See `git log` for the exact hashes.
