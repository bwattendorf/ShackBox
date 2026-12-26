# cloud/b4-log-app — the LOG card app

Order: the LOG card app (see/search/correct/import/export/look after the one
logbook), a card app on the kit with its own icon, in its menu section.
Base: `origin/cloud/b4-rc-next`. No radio in this session; nothing here has
been tried on a radio.

## What this session built

The **export logic** for the LOG app's part 5, as a pure, allocation-free,
host-tested library module. This is the data heart of the app's export: the
on-radio LOG page, once built, loops over the tidied records and calls into
this to write each upload file.

### Files

- `crates/logbook/src/export.rs` (new) — the export module.
- `crates/logbook/src/lib.rs` — one line: `pub mod export;`.
- `crates/logbook/tests/export.rs` (new) — 16 tests.
- `docs/MANUAL.md` — a paragraph in "The one logbook on the card" listing
  the export formats (flagged PC-only, no LOG page yet).

### What `export` does

`Format` = `Full | Pota | Wwff | Sota | Tqsl`. `write_record(rec, format,
my_call, out)` writes one ADIF record (ending `<EOR>` + newline) into a
caller-lent buffer and returns `Written::Bytes(n)`, `Written::Skipped` (not
for this format), or `Written::TooSmall` (nothing written — never a part
record, never a panic; the writer mirrors `journal.rs`'s bounded writer).

- **Full** — plain ADIF 3.1.8, every field the contact holds.
  `write_header(Format::Full, out)` writes an ADIF 3.1.8 header.
- **POTA** — the fields a POTA upload needs. `pota_required(rec, my_call)`
  returns the first missing field (`PotaField`) so the app refuses the whole
  export with a plain reason; the app groups by `(my_pota_ref, date)` and
  writes one file per park and UTC day.
- **WWFF** — the WWFF `MY_SIG`/`SIG` references. `wwff_filename(call, ref,
  day, out)` builds the ideal `<call>@<reference><yyyymmdd>.adi` name.
- **SOTA** — `MY_SOTA_REF` and `SOTA_REF`.
- **TQSL** — only what LoTW takes: `service_mode()` None → the contact is
  left out; `lotw_prop()` ExcludeContact (RPT/INTERNET/ECH/IRL) → left out,
  Drop (LOS/GWAVE) → the `PROP_MODE` field dropped; `lotw_sat_ok()` false →
  `PROP_MODE`/`SAT_NAME` dropped, so `SAT` is kept only with its name.

Edits and deletes: export is driven by `crate::merge` (`Resolver` + `keep`),
so an edited contact exports at its winning revision and a deleted one not
at all. A test ties the two together.

`in_range(date, from, to)` is the inclusive date-range test (a 0 bound is
open) for the date-range exports.

### Exact test results (this session, on the host)

- `cargo test -p logbook --test export` — **16 passed, 0 failed** (debug).
- `cargo test -p logbook --release` — the whole crate (export included)
  **passed, 0 failed**.
- `cargo clippy -p logbook --all-targets -- -D warnings` — clean.
- `cargo fmt -p logbook -- --check` — clean (only the new files; an
  unrelated pre-existing fmt drift in `tests/record_fields.rs` was left
  untouched).
- `cargo check --workspace` — **compiles, exit 0** (my addition breaks
  nothing; the module is a leaf nothing else yet calls).

### Memory / stack

Pure library, allocation-free, no `.bss` of its own: it writes into a buffer
the caller lends (the LOG app's own card-sector / record buffer). Adds no
firmware RAM or stack use in this session (no C app built yet). Not measured
on a radio.

### Kit calls / settings added

None. No app-kit call, no settings byte, no FFI, no firmware C, no change to
any shared/registered list (`build.py` APPS, `pages.mk`, `app_tiles.c`,
`menu_nav.c`, icons, page numbers, language files, simulator page list,
`sd_paths`, `card_folders.txt`, the root `Cargo.toml` members, or
`shackbox-ffi`). So there is nothing to put in a "Register LOG" commit yet.

## What is NOT done (and why)

The on-radio LOG **card app itself is not built** this session. The order's
parts 1–4, 6, 7, 8 (browse through the index, search, edit/delete via the
writer, streaming ADIF import, backup/tidy/rebuild caches, the AWARDS and
station-page read-also edits, the LVGL screens in English and Japanese, the
icon and menu-section wiring, the simulator screenshots) are not started.

Reasons, honestly:

- **No radio and no ARM toolchain** here (`arm-none-eabi-gcc` is absent), so
  `python3 firmware/build.py` (the real radio build) cannot run, and an
  LVGL card app cannot be iterated on with screenshots and verified. Only
  system gcc (host/simulator C tests) and cargo are available.
- **Sibling branches not yet merged.** The order says `cloud/b4-log-entry`
  and `cloud/b4-log-needed` run from the same base and "expect one to be
  merged first"; the app builds on their pieces (the entry writer path and
  the "needed" store). Racing ahead to build the C app on top of unmerged
  sibling work would conflict and likely break.
- Building ~2000 lines of unverifiable LVGL C and claiming it works would
  break the project rule against presenting partial behaviour as working.

So this session delivered the one large, self-contained, fully host-tested,
non-duplicating piece the app needs — the export formatting — and stopped
there rather than half-build the UI.

### Checks the "Finish" list asks for that did NOT run here

A check that did not run is not a pass:

- `make -C firmware/src test` (host C tests) — **not run** (no firmware C was
  touched; unaffected by this change).
- `python3 firmware/build.py` (ARM build with all apps) — **cannot run**
  here (no ARM toolchain; `--system-gcc` still needs the pinned build set
  up).
- the simulator's all-pages test — **not run** (no new page added).
- `test_tx_paths`, `test_stack_depth` — **not run** (no transmit path and no
  task/stack touched; both unaffected).
- `cargo test --workspace --release` — the first-compile exceeded the 2 min
  shell limit; instead the `logbook` crate was tested in release (passed)
  and `cargo check --workspace` confirmed the whole workspace compiles.

## Steps to test on the radio (for the export piece, once the LOG app exists)

There is no radio-testable piece yet — the export logic has no on-radio
caller. When the LOG app's export screen is built on top of this:

1. Log a few made-up contacts (K1ABC etc.) across POTA, SOTA, WWFF and plain
   modes, including an edit and a delete of one.
2. Export each format; copy the files off the card.
3. Read each back in a desktop logger (and for TQSL, run it through the
   ARRL's TQSL) and confirm: the edited contact appears once at its latest
   values, the deleted one is absent, POTA refuses with a named field when
   one is missing, the WWFF file's intended name matches, SOTA carries both
   summit refs, and TQSL leaves out repeater/internet contacts and unpaired
   SAT while keeping SAT-with-name.

## Next, to finish the order

Build the LOG card app (`firmware/src/apps/log/`) on the kit, copying the
shape of `firmware/src/apps/navtex`: browse through `LOG.IDX` a screen at a
time (never the whole log in RAM — the index is read a sector at a time and
each entry is `logbook::index::IndexEntry`, 16 bytes), search, edit/delete
through the main program's `qso_save`/`qso_del`, streaming import from
`\SHACKBOX\LOGS\IMPORT`, this export module for part 5, and
backup/tidy/rebuild (tidy uses the same `Resolver` + `keep` this export
does). Then the AWARDS app and station page must also read `BOOK\LOG.ADI`
(order part 7), counting each contact once across the old files. Register the
app's shared-list lines (icon, section, page number, language, simulator,
FFI) in one "Register LOG" commit. Each with failing-first tests and
simulator screenshots in English and Japanese.

## Later session — step 1 (part 7) resolution core

Step 1 of the order (AWARDS `awards_card.c` and the station page
`stn_card.c`/`next_log` read `BOOK\LOG.ADI`: newest revision only, a deleted
contact does not count, a copy in an old file counts once, a too-big log is
said on the page) was started by building its decision core first, as a
pure, host-tested C module — the awards engine (`crates/awards`, which must
not be edited) streams raw ADIF and does NOT resolve a contact's revisions,
deletions or duplicates, so that resolution has to live in the C driver.

### Files (this session)

- `firmware/src/app/log_merge.c` / `.h` (new) — the resolver. It works on
  `(id, rev, deleted)` events (which a driver pulls from each ADIF record
  with `sbx_logj_read`), over memory the caller lends:
  - two passes: `lm_note` over every record of every file (learn each id's
    winning revision and whether it is a deletion), then `lm_keep` per record
    (1 if this is the record to count — the winning revision, not a deletion,
    not already taken, so a copy counts once);
  - an unnumbered record (`id == 0`) is its own contact, kept unless it is a
    deletion;
  - a deletion wins at an equal revision; a later non-deletion revision
    revives a contact;
  - `lm_overflow` is set when more ids are met than the lent buffer holds, so
    the reader can say "too big to count in full" instead of a wrong total;
  - `lm_seen(id)` lets a reader skip an id already met in an earlier file.
- `firmware/src/Makefile` — one `TESTS += log_merge` block (host test).
- `firmware/src/tests/test_log_merge.c` (new) — 30 checks, failing-first.

### Exact test result (this session, host gcc)

```
test_log_merge   30 checks, 0 failed
```

Pure C, no FFI, no card, no radio; allocation-free over a lent buffer. Not
run on a radio; made-up ids only.

### NOT done this session, and why

- **The driver wiring is not done.** `awards_card.c` still reads the old
  `APPLOG.ADI` (plus POTA/emergency logs) and `stn_card.c`'s `next_log`
  still reads the old per-app files; neither reads `BOOK\LOG.ADI` yet, and
  the "too big" line is not on either page.
- **It could not be verified here.** Wiring the drivers needs
  `sbx_logj_read` (the Rust modes FFI). This cloud box has no built
  `libshackbox_modes.a` (host or ARM) and no `arm-none-eabi-gcc` staged, and
  the simulator links neither that lib nor a `sbx_logj_read` fake, so a
  wired `awards_card.c`/`stn_card.c` can be neither host-tested
  (`test_awards_app` needs the lib), sim-built, nor ARM-built here. Pushing
  that wiring unverified would risk the branch. The laptop (with the modes
  lib and a radio) is where the wiring and its tests belong.
- Steps 2–7 (the LOG card app, edit/delete, export screens, import, backup/
  tidy/rebuild, English/Japanese + icon + Register LOG + simulator pictures)
  are not started.

Next step: wire `log_merge` into `awards_card.c` (read `BOOK\LOG.ADI`, two
passes, dedup the old files by `lm_seen`, feed only `lm_keep` winners to
`aw_core_feed`, a `too_big` flag from `lm_overflow` on `aw_snap` and an
`awards_ui` line) and into `stn_card.c`'s `next_log` (newest non-deleted
record per call), with failing-first tests against the real modes lib — on
the laptop.
