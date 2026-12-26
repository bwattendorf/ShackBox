# cloud/b4-log-app — the LOG card app

Order: the LOG card app (see / search / correct / import / export / look
after the one logbook BOOK\LOG.ADI), a card app on the kit with its own icon,
in its menu section. Base: `origin/cloud/b4-rc-next`. No radio in this
session; nothing here has been tried on a radio. The simulator builds with
system gcc headless (`make -C firmware/src sim SDL=0`, writes PNGs); the ARM
build and `test_stack_depth` are the laptop's at merge. The host C tests that
need shackbox-modes link `target/release/libshackbox_modes.a`, built here with
`cargo build --release -p shackbox-ffi`.

## Done and pushed

### Part 5 — export logic (`crates/logbook::export`)

Pure, allocation-free, host-tested (`crates/logbook/tests/export.rs`, 16
tests). `Format = Full | Pota | Wwff | Sota | Tqsl`; `write_record`,
`write_header`, `pota_required` (+`PotaField`), `wwff_filename`, `in_range`.
TQSL uses the existing `service_mode`/`lotw_prop`/`lotw_sat_ok`. Driven by
`crate::merge` (Resolver + keep) so an edit exports at its latest revision
and a delete not at all.

### Part 7 — AWARDS and the station page read BOOK\LOG.ADI (RELEASE BLOCKER)

Wired and, after the laptop's review, the six follow-up fixes are in.

`firmware/src/app/qso_resolve.c`/`.h` — winning-non-deleted resolution of the
one logbook (highest `APP_SHACKBOX_REV` of an id wins; a deletion of that id
drops it; an unnumbered record is always kept), the same rule
`crates/logbook::merge` uses. It offers: a buffer pass pair
(`qso_rslv_scan`/`qso_rslv_keep`/`qso_rslv_feed`); a **streaming** pair
(`qso_rslv_scan_stream`/`qso_rslv_feed_stream`) that reads the card twice
through a small window and never holds the log whole; a public record
iterator (`qso_rec_end`) and id reader (`qso_rec_id`); and the cross-file
"count once" signature set (`qso_seen`). Compiled as its own file (in
`APP_SRC` and `AWARDS_PAGE`), not `#include`d. Host-tested
(`tests/test_qso_resolve.c`): new / edited / deleted / doubled / torn-tail /
overflow, a field value that contains `"<EOR>"`, the streaming path with a
partial-record carry, the seen-set, and the iterator/id reader.

- **AWARDS** (`apps/awards/awards_card.c`, `awards_work.c`): the one logbook
  is **streamed** from the card (`do_booklog`), its id table carved from the
  app's own span and sized from the file, so 50,000 contacts resolve right.
  Every log (BOOK, APPLOG, POTA day files, the emergency log) is fed through
  `aw_core_feed_once`, which skips a record whose `(call, band, mode group,
  UTC day)` signature was already fed, so a contact in more than one file
  **counts once**. The export (`EXPORT.ADI`) now carries the one logbook's
  numbered contacts above the marker — BOOK streamed and filtered in C
  (`qso_rec_id`, `id > marker`, winning/non-deleted) — not just APPLOG.
  `log_truncated` (the page's `"+"`) is set only when a log really does not
  fit. `crates/awards` is NOT edited (the dedup and the BOOK export are in
  our own `awards_work.c` / `awards_card.c`; a crate change would only be
  needed for a streaming export inside the crate, which we avoided).
  Host-tested in `tests/test_awards_app.c` (count-once per old file,
  deduping-off). The full bilingual `log_truncated` note replaces the `"+"`
  with the LOG strings in the Register commit.
- **Station page** (`app/stn_card.c` `next_log`/`feed_book_resolved`): the one
  logbook's tail is now resolved — streamed from the card twice and only the
  winning, non-deleted record of each contact fed to `stn_log` — so a deleted
  contact is **not** shown as worked and an edit shows its latest call and
  band. Its id table (`w->book_slot`, `STN_BOOK_IDS` ≈ 12 kB) is in the
  transient `work` heap; `RAM_MARGIN` and stack margins are untouched (the
  laptop's ARM build + `test_stack_depth` should confirm). Tested in
  `tests/test_stn_card.c` (`test_book_revisions`), which compiles and links
  here but needs `mkfs.vfat` to run (the laptop/CI has it); the resolution
  logic itself is covered by `test_qso_resolve`.

The old unwired `app/log_merge.c`/`.h` and `tests/test_log_merge.c` were
removed (consolidated onto `qso_resolve`).

Built headless (SDL=0): `AWARDS-sim` and `shackbox-sim` link clean. `make`'s
`test-*` targets shell out to the ARM CC, so the host tests above were run
with a direct host-gcc line; `test_tx_paths` 0 failed. Not run here: the ARM
build and `test_stack_depth` (no `arm-none-eabi-gcc`), and any test needing
`mkfs.vfat`.

### LOG card app — step 1: browse + registration (DONE, pushed)

The LOG card app exists (`firmware/src/apps/log/`) and opens from MENU >
DIGITAL > LOG, in the "what it counts for" section beside AWARDS, with its
own icon (a bound ledger: `I_LOG`). It shows the one logbook newest first, a
screen at a time, with the winning revision of each contact and never a
deleted one; MAIN scrolls, OLDER/NEWER page, EXIT leaves.

- `apps/log/log_browse.c`/`.h` — the pure core: parse one ADIF record into a
  display row (`sbx_logj_read`), and a file-order window of the winning,
  non-deleted records a resolve pass feeds. Host-tested
  (`tests/test_log_browse.c`, 13 checks): deleted never shown, edit once at
  its latest, newest-first paging.
- `apps/log/log_card.c`/`.h` — the card driver (remote task): streams
  BOOK\LOG.ADI with `qso_rslv_*_stream` (never the whole log in RAM; the id
  table carved from the app's span), counts the winning total, and fills a
  10-row page snapshot for the view. More ids than the table holds marks the
  page "+". Nothing is written here.
- `apps/log/log_ui.c`/`.h`, `log_app.c` — the kit page and app_def.

Register LOG (one commit, added lines): `build.py` APPS (`LOG.BIN`,
`sbx_logj_read`), `sd_paths.h` `SDP_APP_LOG`, `menu_nav.h` `P_LOGBOOK`
(`P_LOG` was taken by the RX-history page) and `MENU_DIGI_N` 62→63,
`menu_nav.c` (what-text, section row, name), `app_tiles.c`, `menu_ui.c`
(`I_LOG` + its drawing + `digi_icon`), `pages.mk` (`PAGE_APPS`, `LOG_PAGE`,
`-Iapps/log`), `apps.txt` (`LOGBK_` prefix → LOG; `LOG_` was taken),
`en.txt`/`ja.txt` (+ `lang.py gen` → `str_id.h`/`str_en.c`), `Makefile`
(`test_log_browse`). Verified: `test_menu_tiles` 0 failed, `test_sd_paths`
0, `test_lang` 0, `test_gui_task` 0, `test_tx_paths` 0, both sims link
(LOG-sim). The ARM build + `test_stack_depth` are the laptop's (no
`arm-none-eabi-gcc` here). Not yet: a browse screenshot with a real log in
the sim (the sim's fake card has no BOOK\LOG.ADI, so browse shows "No
contacts yet"); a real on-radio browse.

### LOG card app — step 2: search (DONE, pushed)

A FIND key on the browse list opens a search view that sets a filter; the
list then shows only matching contacts, with " [search]" on the position
line. APPLY applies and returns to the list; the physical BACK leaves the
search view (not the app). The id table is not rebuilt for a search (the
filter does not change which revision wins), so a search costs no extra card
scan — only a re-count and re-page over the window.

- `apps/log/log_search.c`/`.h` — the pure filter: `struct log_filter` (call
  substring, date range, band id, mode class, park/summit substring,
  not-confirmed, not-sent) and `log_match(entry, filter, sent)`,
  `log_filter_all`, `log_filter_active`. Host-tested
  (`tests/test_log_search.c`, 16 checks): each filter alone and combined,
  case-insensitive call/park/summit.
- `apps/log/log_browse.c`/`.h` — refactored so the driver can reuse the
  windowing: `log_row_from_entry` (one parsed entry → a display row) and
  `log_win_put` (one row → the window) are now public; `log_win_emit` =
  parse + put. `test_log_browse` still 13/0 after the refactor.
- `apps/log/log_card.c` — a filtered emit (`card_emit`): when a search is
  set it parses each winning record, keeps it only if `log_match` accepts
  it, then windows it; plain `log_win_emit` otherwise. `log_search_set`,
  `log_filter_get`, `log_filter_on`.
- `apps/log/log_ui.c` — the search view: BAND (cycle the common amateur
  bands + Any), MODE (Any/CW/PHONE/IMAGE/DATA), CONF (only not-confirmed),
  APPLY. Verified in the sim (`LOG-sim`): the view renders, the keys cycle
  the summary ("BAND: 80M  MODE: PHONE  not confirmed: Y"), APPLY returns to
  the list.
- `apps/pages.mk`: `log_search.c` added to `LOG_PAGE`. `ui/lang/*`: the
  `LOGBK_FIND/BAND/MODE/CONF/APPLY/ANY/SEARCH/UNCONF/FILTER` strings (EN+JA,
  regenerated). `Makefile`: `test_log_search`.

**Deferred in step 2, predicate ready and tested, UI/driver to come:** the
call / park / summit text filters need on-screen text entry (the entry card,
`cloud/b4-log-entry`, owns the keyboard); the date-range filter needs the
clock; "not sent" needs the LOG.STA sent-set carved from the span (the
driver passes `sent = 0` for now, so the UI does not offer "not sent" yet).
These are wired once the entry card lands or a later step adds the sent-set.
Verified: `test_log_search` 16/0, `test_log_browse` 13/0, `test_menu_tiles`
0, `test_sd_paths` 0, `test_lang`/`test_lang_font` 0, `test_gui_task` 0,
`test_tx_paths` 0, both sims link. ARM build + `test_stack_depth` are the
laptop's.

### LOG card app — step 3: look at a contact (DONE, pushed); correct/delete blocked on a kit write call

Tapping a contact row opens a read-only **detail** view: call, date/time
(UTC), frequency and mode, confirmations (card / LoTW / eQSL), and the
contact number and revision. BACK returns to the list; the physical BACK
leaves any sub-view, not the app.

- `apps/log/log_browse.c`/`.h`: `log_row` now carries `rev` (the winning
  record's `APP_SHACKBOX_REV`), set in `log_row_from_entry`, so a future
  delete targets the right revision. `test_log_browse` (now 15 checks)
  asserts the edited contact's winning id/rev.
- `apps/log/log_ui.c`: a third view (`VIEW_DETAIL`); rows are clickable and
  copy the tapped row into the view (immune to a later re-read). Verified in
  the sim that the list, search and detail frames switch correctly (a
  populated detail needs a card, so its screenshot is step 8 / the laptop —
  the cloud sim cannot build a FAT card).
- `ui/lang/*`: `LOGBK_BACK`, `LOGBK_LOOK` (EN+JA, regenerated).

**Correct and delete are NOT built, and cannot be from this branch yet.** A
card app reaches the radio **only through the app kit** (the portability
rule in CLAUDE.md); the kit exposes no log-write call, and `qso_del` /
`qso_save` live in `app/qso_log.c` in the base radio (APP.BIN), not in the
kit. Linking `app/qso_log.c` into `LOG.BIN` would break the kit-only rule
and clash in the simulator (which replaces it with `sim/fake_qso.c`). So:

- **Delete** needs a kit call that appends a `qso_del(id, rev)` deletion
  record (never an in-place rewrite — `qso_del` already appends `REV+1`) and
  reports when it has landed, so the view can re-read. That kit write
  interface is shared base/kit work the writing branches own
  (`cloud/b4-log-entry`, `cloud/b4-log-cert`). Once it exists, the detail
  view gets a DELETE key (two-tap confirm) that calls it, then `log_rescan`.
- **Correct** needs the entry card's on-screen keyboard
  (`cloud/b4-log-entry` owns the entry card and the LOG keys): CORRECT opens
  the entry card pre-filled with the contact, and saving appends `REV+1`
  through the same kit write call.

Everything delete/correct need is already in place on the read side (the
winning id+rev per contact, the detail view, the re-read path). This is the
next step, blocked on the kit write call. Verified for step 3:
`test_log_browse` 15/0, `test_log_search` 16/0, `test_menu_tiles` 0,
`test_sd_paths` 0, `test_lang`/`test_lang_font` 0, `test_gui_task` 0,
`test_tx_paths` 0, both sims link. ARM build + `test_stack_depth` are the
laptop's.

### Correct and delete a contact (order steps 1–2) — DONE, pushed

Both APPEND one record to `BOOK\LOG.ADI`; the file is never rewritten in
place (docs/LOGGING_DESIGN.md C1.1). A correction is the whole record again
at the next revision; a deletion is a record with `APP_SHACKBOX_DEL`. The
highest revision wins, a winning deletion drops the contact. A card app
reaches the card the way browse already does (`sdp_find` + `fat_append`,
as `contest_card.c`), and serialises with `sbx_logj_write`; it does not use
`qso_del`/`qso_save` (those are the base radio's, not on the kit).

- `apps/log/log_edit.c`/`.h` — the pure edit core: load the winning record
  into an editable `struct log_edit` (every field kept), `log_edit_get`/`set`
  per field, `log_edit_record` (serialise at `rev+1`), `log_edit_delete_record`
  (a deletion at `rev+1`), and `log_edit_fdesc` (the 15 editable fields:
  call, date, time, freq, mode, submode, RST s/r, grid, name, state, park,
  summit, WWFF, comment). The other fields ride along unchanged. Host-tested
  (`tests/test_log_edit.c`, 38 checks, against the real `sbx_logj_*`): load →
  correct call/grid/date → read back `rev+1`, changes applied, untouched and
  "my" fields preserved, a valid CK; a deletion is `rev+1` with the DEL flag.
- `apps/log/log_card.c` — two new phases: `PH_FIND` re-reads the winning
  record for an id into the draft (the detail row has only a few fields);
  `PH_WRITE` `fat_append`s the serialised record and re-reads the log. API:
  `log_correct_begin`/`log_edit_draft`/`log_edit_status`/`log_correct_commit`,
  `log_delete`, `log_edit_clear`. `log_busy` is true while a find or write is
  in flight.
- `apps/log/log_ui.c` — the detail view gains CORRECT and DELETE. CORRECT
  opens an edit view: a field list (two pages via MORE), tap a field to type
  it with `ui_entry_open` (the same on-screen keyboard the entry card uses),
  SAVE writes the new revision. DELETE asks "Delete this contact?" with
  YES/NO, then appends the deletion. Both return to the list, which re-reads.
- `sim/fake_qso.c` — a minimal `sbx_logj_write` stub so `LOG-sim` links (the
  simulator keeps no real logbook; the real serialiser is tested by the host
  test). `apps/pages.mk`, `Makefile`, `ui/lang/*` — `log_edit.c`,
  `test_log_edit`, and the `LOGBK_` field/screen strings (EN+JA).

**TX_PWR is not carried on a correction**: a receive-only card app may not
name a `tx` field (`tools/test_tx_paths.py`), so the LOG app cannot touch
the ADIF `TX_PWR` member. Every other field is preserved; the earlier
revision still holds `TX_PWR`. (A library-side edit FFI could carry it, if
ever wanted.)

Tested: `test_log_edit` 38/0, `test_log_browse` 15/0, `test_log_search`
16/0, `test_menu_tiles` 629/0, `test_sd_paths` 242/0, `test_lang` 3525/0,
`test_lang_font` 280/0, `test_gui_task` 18/0, `test_tx_paths` 70444/0;
`LOG-sim` builds and opens, layout `fit` 0 faults. Not run in the cloud: the
ARM build and `test_stack_depth` (no `arm-none-eabi-gcc`); a populated
detail/edit/delete screenshot (the cloud sim cannot build a FAT card, so the
list is empty and the row cannot be tapped) — that is the laptop's / step 7.

### Export (order step 3) — DONE, pushed

Five upload files, each the one logbook's winning non-deleted contacts in a
date range, on `crates/logbook`'s `export` module: full ADIF, POTA, WWFF,
SOTA, and the ADIF the ARRL's TQSL signs. The log is read (streamed), never
changed.

- `crates/shackbox-ffi/src/logj_if.rs` — new FFI over `logbook::export`:
  `sbx_logj_export_header(format)` and `sbx_logj_export_record(rec, n,
  format, my_call, from, to, …)` (parses one record, applies the date range,
  writes the format; returns bytes / 0 out-of-range-or-skipped / -1).
  `include/shackbox_logj.h` declares them and the `SBX_LOGJ_EXPORT_*` codes.
- `apps/log/log_card.c` — `PH_EXPORT`: open a `fat_stream`, write the header,
  stream the resolver's winning records through `export_emit` (format each,
  `fat_stream_add`), then `fat_stream_end` to one file per format in
  `\SHACKBOX\LOGS` (`LOGFULL/POTA/WWFF/SOTA/TQSL.ADI`, `fs/sd_paths.h`). Same
  read-while-write pattern AWARDS already uses. `log_export_begin(fmt, from,
  to)`, `log_export_count()`.
- `apps/log/log_ui.c` — an EXPORT key on the list opens an export view:
  FORMAT cycles the five, two tappable rows set From/To dates (`ui_entry`
  digits, 0 = open), EXPORT writes and the footer shows "Exported N". The key
  row is now five keys, right-aligned.
- `tests/test_log_export.c` (31 checks, against the library): every format
  writes a header and a record and reads the record back; the POTA/WWFF/SOTA
  files carry their reference; the date range leaves a contact out on both
  ends; an unknown format is refused. `sim/fake_qso.c` stubs the two export
  symbols so `LOG-sim` links.

STATION_CALLSIGN for a record with none of its own is filled from the launch
arg `call` when present, else left to the record (as AWARDS does). Tested:
`test_log_export` 31/0, `test_log_edit` 38/0, `test_log_browse` 15/0,
`test_log_search` 16/0, `test_menu_tiles` 629/0, `test_sd_paths` 247/0,
`test_lang` 3525/0, `test_lang_font` 280/0, `test_gui_task` 18/0,
`test_tx_paths` 70444/0; `LOG-sim` builds, the list (5 keys) and export view
render in the sim. Not run in the cloud: the ARM build + `test_stack_depth`;
an export against a real card (the cloud sim has no FAT card) — the laptop's.

### Import (order step 4) — whole-log DONE, pushed; awards-only folded into step 6

Import every ADIF file in `\SHACKBOX\LOGS\IMPORT` (`SDP_IMPORT`), 4 kB at a
time through the resolver's streaming (records cross windows safely). A
contact that matches one already in the log — or a copy earlier in the same
import — is skipped, so the **same file imported twice adds nothing**; a
record with no call is skipped and counted; the rest are appended as new
contacts with the next id. Append-only, so a power cut during import leaves
whole records only and a re-run dedups what already landed.

- `crates/logbook/src/record.rs` — `pub import_stamp(date, time)` (a linear
  seconds count, the measure `within_30_min` uses).
- `crates/shackbox-ffi` — `sbx_logj_import_key(rec, …)` returns a record's
  dedup key (call hash, band, class, stamp), matching `Record::same_import`
  (call, band, mode class, within 30 minutes). `include/shackbox_logj.h`
  declares it.
- `apps/log/log_import.c`/`.h` — the pure dedup: a bounded open-addressed
  hash set (`imp_seen` inserts/queries, 30-minute window). Host-tested
  (`tests/test_log_import.c`, 11 checks against the library): new kept, same
  record a dup, 29 min a dup, 31 min new, a different call new, no-usable-time
  always kept, no-call skipped.
- `apps/log/log_card.c` — `PH_IMPORT`: carve a resolver table + the dedup set
  from the span, fold the existing winning contacts into the set (and take the
  highest id), list the IMPORT folder (`sdp_each`), stream each file through
  `imp_file_emit` (dedup; new → `log_edit_import_record` with the next id →
  `fat_append`). `log_import_begin`, `log_import_count/skipped/bad`.
- `apps/log/log_edit.c` — `log_edit_import_record(d, id, …)` serialises an
  imported contact as a fresh record (new id, revision 0).
- `apps/log/log_ui.c` — the list's fourth key is now **TOOLS**, opening a
  tools menu (EXPORT, IMPORT); IMPORT runs the import and the view shows
  "Added N, skipped M, bad K". `sim/fake_qso.c` stubs `sbx_logj_import_key`.

**Awards-only import** is now built (step 6): the TOOLS > IMPORT key opens a
WHOLE LOG / AWARDS ONLY choice.

Tested: `test_log_import` 11/0, `test_log_edit` 38/0, `test_log_export`
31/0, `test_log_browse` 15/0, `test_log_search` 16/0, `test_menu_tiles`
629/0, `test_sd_paths` 247/0, `test_lang` 3525/0, `test_lang_font` 280/0,
`test_gui_task` 18/0, `test_tx_paths` 70546/0; `LOG-sim` builds, the TOOLS
menu renders. Not run in the cloud: the ARM build + `test_stack_depth`; an
import against a real card with real IMPORT files (the cloud sim has no FAT
card) — the laptop's / step 7. Memory note: for very large logs the dedup
set shares the span with the resolver table, so near 50k contacts the set
can fill and a few duplicates may pass; it degrades gracefully (extra
contacts kept, never lost) and is exact for typical logs.

### Backup, tidy and crash recovery (order step 5) — DONE, pushed

`BOOK\LOG.ADI` is never rewritten in place (docs/LOGGING_DESIGN.md C1.1).

- `apps/log/log_tidy.c`/`.h` — the pure crash-recovery decision: given which
  of `LOG.ADI` / `LOG.BAK` / `LOG.NEW` exist at start-up, the renames/deletes
  that leave `LOG.ADI` whole (no contact lost). Host-tested
  (`tests/test_log_tidy.c`, 31 checks): every file-present mask.
- `apps/log/log_card.c` — `PH_TIDY` streams the winning, non-deleted
  revisions to `LOG.NEW`, checks it reads whole and holds the expected record
  count, then renames `LOG.ADI → LOG.BAK` and `LOG.NEW → LOG.ADI`.
  `log_recover()` (run once at start) carries out `log_tidy.c`'s decision.
  `PH_BACKUP` writes a verbatim dated copy `BOOK\Lyymmdd.ADI`
  (`sdp_book_backup_name`, dated from the newest contact). After a tidy the
  search caches `LOG.IDX`/`CALLS.IDX` are **deleted** so they are never stale.
  `log_backup_begin`, `log_tidy_begin`, `log_tidy_kept`.
- **fat_stream fix (real bug)**: `fat_stream_add`'s parts must be a whole
  number of clusters except the last (fat.h), but `PH_EXPORT` (and the new
  tidy/backup) added record-sized parts. They now batch into a 64 KB buffer
  (`slab_*`). The export path's `fat_stream` misuse was never exercised on a
  real card before — caught by the new card-level test.
- `apps/log/log_import.c` — `imp_seen` now returns `IMP_FULL` when the dedup
  set is full; the import screen shows how many contacts were kept but not
  checked ("N not checked (log too large)").
- `apps/log/log_ui.c` — TOOLS gains BACKUP and TIDY; the result line.

**Index rebuild is invalidation, by design.** The format keeps the header
(count + CRC) first, and `fat.c` has no write-at-offset, so a bounded in-RAM
rebuild of `LOG.IDX`/`CALLS.IDX` is not possible at 50k. Tidy therefore
**deletes** the caches (a missing index means "log not indexed", never a
wrong answer, C1.1); a fresh index is built by the base-radio indexer.

Tested: `test_log_tidy` 31/0, `test_log_cut` 116/0 (the real driver on a real
FAT card: a clean tidy, a power cut built at every step, a fault-injected
tidy, and the awards-only routing — no contact lost), `test_log_import` 16/0,
`test_log_find` 16/0 (repaired — its deps/stubs for the extended driver),
`test_fat` 1473/0. Also run, now that a card can be made (see mkfat.py):
`test_log_card` 167/0, `test_qso_log` 163/0, `test_needed_card` 20200/0,
`test_stn_card` 1039/0, and more. `tx_paths` 70648/0, `sd_paths` 250/0.

### AWARDS / station / needed reflect edits + awards-only import (order step 6) — DONE, pushed

The needed marks (`NEEDED.BIN`) and the station page both read `BOOK\LOG.ADI`
through the winning-non-deleted resolver, so a correction, a deletion and an
imported contact are all reflected once the store rebuilds on the log change.
`test_needed_card` already covered edits (newest revision wins) and deletions
(a deletion counts for nothing); an imported contact is a new logged contact.

**Awards-only import**, across the two binaries the LOG card app and
needed_card are:
- LOG app: awards-only appends the deduped new contacts to `BOOK\AWDLOG.ADI`
  (kept out of the browsable log), dedups against both `LOG.ADI` and
  `AWDLOG.ADI`. `log_import_awards_begin`.
- needed_card (APP.BIN): folds `AWDLOG.ADI` into the marks after the log (a
  new `J_AFOLD` pass; the record's own `LOTW_QSL_RCVD` counts, no `LOG.STA`).
  `NEEDED.BIN`'s header carries the folded `AWDLOG` size (`NB_MAGIC` → NBT2),
  so a change to `AWDLOG.ADI` rebuilds and an unchanged one loads.

Tested: `test_needed_card` 20200/0 (adds the awards-only fold: an AWDLOG
contact becomes worked; a change rebuilds, unchanged loads), `test_log_cut`
116/0 (awards-only routing: AWDLOG.ADI not LOG.ADI; a logged contact is not
re-added; the same file twice adds nothing).

### English/Japanese and simulator pictures (order step 7) — DONE, pushed

`sim/scripts/app_log.txt` drives `LOG-sim` through the LOG views; the
`sim/fit` check (off-screen / over-text / too-wide) ran on every shot in
**both languages** and found four layout faults, all fixed: the SEARCH
footer ran under the first key (→ "Search"/"検索"); "WHOLE LOG"/"AWARDS ONLY"
were wider than a 70 px key (→ "WHOLE"/"AWARDS", "全体"/"アワード"); Japanese
"バックアップ" overran its key (→ "控え"); the empty-log footer ran under the
five-key list row (→ "No contacts"/"交信なし"). All LOG views lay out with 0
fit faults in English and Japanese.

- `sim/sim_app.c` — a card app now loads the card's language
  (`lang_card_load_if`), as the base radio does, so a card-app simulator
  renders Japanese (it did not before). No effect when no card language is
  set.

Not rendered in the cloud sim: the contact **detail**, the field-by-field
**edit**, and the **delete** confirm — they need a populated logbook, and the
simulator's logbook reader is a stub (it links no Rust library). Their
layouts (four-key rows, and the edit list reusing the browse rows) are lower
risk than the five-key tools row, which passed; they need the radio.

### Tooling: `tools/mkfat.py` — DONE, pushed

A small FAT16/FAT32 image maker and basic `fsck`, written from Microsoft's
public FAT specification (no GPL source read), as a stand-in for
`mkfs.vfat`/`fsck.fat` where they are missing (the cloud has neither). It
also builds images with nested folders (`mkdir`/`put`). Validated by
`test_fat` (1473/0 — FAT16/32 format, write/delete/rename/mkdir, read-back
through our own `fat.c`). With it on `PATH`, the card-image host tests run
here (results above). To render the Japanese sim it also stood in for mtools
(`mmd`/`mcopy`): the sim builds its card from the `-c` folder with those.

## Not done / needs the radio

- The **ARM build** and `test_stack_depth` (no `arm-none-eabi-gcc` here) — the
  laptop's at merge; nothing here has run on a radio.
- The three data-dependent LOG screens (detail / edit / delete) could not be
  screenshotted in the cloud sim (its logbook reader is a stub); check them on
  the radio.
- `test_chirp_file` shows 4 pre-existing failures in its import-result
  assertions (unrelated to the LOG app and to mkfat — large files round-trip
  through `fat.c` on mkfat images); reported, not fixed here.
- Awards-only marks refresh when needed_card next reloads (on return to the
  base radio or a recheck), not instantly within one base-radio session.

New settings bytes used: none (921–923 remain unused).

### Radio test steps

Build one card (from `bench-1223`), then with made-up calls (K1ABC …):

1. **Browse** a 50k-record `BOOK\LOG.ADI`: newest-first, a screen at a time,
   memory stays bounded; a damaged file gives a plain message, not a crash.
2. **Correct** a contact (every field) and **delete** one (with the confirm):
   both survive a power-off; `LOG.ADI` is only ever appended to (check with a
   card reader that no earlier bytes changed).
3. **Export** each format (ADIF / POTA / WWFF / SOTA / TQSL) with a date
   range; read each back into a logger.
4. **Import** from `\SHACKBOX\LOGS\IMPORT`: whole-log, then the **same file
   again** (adds nothing); a bad record is skipped and reported; then
   **awards only** (goes to `AWDLOG.ADI`, not the browse list).
5. **Backup** (a dated `Lyymmdd.ADI` appears) and **tidy**: pull the power
   during the tidy (while writing `LOG.NEW`, between the two renames, just
   after) and confirm at the next start that `LOG.ADI` is whole — no contact
   lost — and that `LOG.IDX`/`CALLS.IDX` were rebuilt by the base radio.
6. **AWARDS**, the needed marks and the **station page** show a corrected,
   deleted and imported contact correctly, and the awards-only import updates
   the marks without the contacts appearing in the LOG browse.
7. Walk every LOG screen in **English and Japanese** on the radio and confirm
   nothing overlaps or is cut off (the detail/edit/delete screens especially,
   which the cloud sim could not render).
