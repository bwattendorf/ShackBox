# cloud/b4-log-needed — "is this station needed?" flags

The one answer, shown the same way on every list, for every station the
radio decodes, spots or hears: needed, worked, or not counting, with the
reason — and the text the "Awards I am working on" page writes
(`AWARDS.TXT`). Built on branch `cloud/b4-log-needed` from
`origin/cloud/b4-rc-next`, after `crates/needed` and
`firmware/src/app/qso_log.h` had landed there.

**No radio. Nothing here was tried on a radio.** The flag engine, its text
and the file formats are built and tested on a PC against the library's
host build; the on-screen marks on each list and the on-radio pages are
not wired (see "What is not done").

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

## What is NOT done (left for the beta.4 wiring step, needs a radio)

The order asks for the flag on each list, the "Awards I am working on" page,
and the alert tone. This session built and tested the **engine and its
text**; the **call sites and the on-screen pages are not wired**, to avoid
breaking the shared UI files (`ft8_ui.c`, `pota_ui.c`, the DV heard/history
rows, `call_ui.c`) that other beta.4 branches are editing and that cannot be
verified without a radio or a wired simulator page. Specifically still to do:

1. **The list call sites.** Call `needed_flag`/`needed_render` from the
   FT8/FT4 decode list (entity from the call, grid from the message), the CW
   skimmer's calls (`apps/cwskim`), the POTA/SOTA spot lists (`pota_ui.c`),
   the D-STAR/DMR/C4FM last-heard and RX-history rows (`heard`/`stn_heard`),
   and the entry card (`qso_needed_line`). Each is a few lines: compute the
   result, draw the bar + letter at the row's left, and on a row touch show
   `needed_detail_text`. The avoid-list files this touches
   (`call_ui.c`, `call_log*`, `dr.c`) were **not edited** here.
2. **The card glue** (`needed_card.c`, driven by the remote task): load
   `BOOK\NEEDED.BIN`; if missing or stale, re-index by streaming `LOG.ADI`
   through `needed_index_add_adif` and save; add the `BOOK\NEEDED.BIN` name
   to `fs/sd_paths.h`. The module's byte-level load/save/index API is done
   and tested; only the FAT reading loop is left.
3. **The "Awards I am working on" page** (on-screen): each award on/off with
   its variants, "worked is enough" vs "must be confirmed", the home
   location for the distance rules, the priority order; writing `AWARDS.TXT`.
   The model (`needed_awards_load/save`, `needed_award_*`,
   `needed_set_home/here`) is done and tested; the LVGL page and its menu
   entry are not drawn.
4. **The SET toggles** for "needed flags" on/off and the alert sound (free
   SETTINGS_MAP.md bytes), and `needed_set_now` fed from the radio clock.
5. **The alert tone** played through the speaker from `needed_sound` (the
   decision is done and tested; the sidetone call is not wired).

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

## Commits on this branch

On `cloud/b4-log-needed`, in order (all authored and committed as
`local <local@localhost>`):
1. `needed flags: the award-rules glue every list asks` — the module and
   its host test.
2. `Register NEEDED` — the `APP_SRC` / `TESTS` shared-list lines.
3. `Register NEEDED in the simulator and firmware include` — `SIM_NOT`, the
   sim fake and the include header copy.
4. this report and the manual section.

See `git log` for the exact hashes; the report's test numbers are from
commit 3's tree.
