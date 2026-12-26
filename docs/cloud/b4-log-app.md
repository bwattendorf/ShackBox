# cloud/b4-log-app — the LOG card app

Order: the LOG card app (see / search / correct / import / export / look
after the one logbook BOOK\LOG.ADI), a card app on the kit with its own icon,
in its menu section. Base: `origin/cloud/b4-rc-next`. No radio in this
session; nothing here has been tried on a radio. The simulator builds with
system gcc headless (`make -C firmware/src sim SDL=0`, writes PNGs); the ARM
build and `test_stack_depth` are the laptop's at merge.

A second cloud session briefly ran this same order on this same branch and
pushed an unwired resolver core (`app/log_merge.c`); the user then had it
stop and this session take over. See "Duplicate resolver" below.

## Done and pushed

### Part 5 — export logic (`crates/logbook::export`)

Pure, allocation-free, host-tested (`crates/logbook/tests/export.rs`, 16
tests). `Format = Full | Pota | Wwff | Sota | Tqsl`; `write_record`,
`write_header`, `pota_required` (+`PotaField`), `wwff_filename`, `in_range`.
TQSL uses the existing `service_mode`/`lotw_prop`/`lotw_sat_ok`. Driven by
`crate::merge` (Resolver + keep) so an edit exports at its latest revision
and a delete not at all. `cargo test -p logbook` (debug+release), clippy
`-D warnings`, fmt, and `cargo check --workspace` all clean.

### Part 7 — AWARDS and the station page read BOOK\LOG.ADI (RELEASE BLOCKER)

New `firmware/src/app/qso_resolve.c`/`.h`: winning-non-deleted resolution of
the one logbook in a buffer the caller already holds (the highest
APP_SHACKBOX_REV of an id wins; a deletion of that id drops it; an unnumbered
record is always kept), over a small id table the caller lends — two passes,
no second buffer. Host-tested (`tests/test_qso_resolve.c`, all checks pass):
new / edited / deleted / doubled / torn-tail / table-overflow.

- **AWARDS** (`apps/awards/awards_card.c`): new `PH_BOOKLOG` phase reads
  `BOOK\LOG.ADI` into the log buffer and feeds only the winning, non-deleted
  records (id table lent from the scratch), before the old `APPLOG.ADI` reuse.
  A contact in two files counts once (the engine's worked-set / POTA dupe
  rules). Too big for the buffer, or more ids than the table holds, sets
  `aw_snap.log_truncated`; `awards_ui.c` shows a `"+"` after the counted
  number (the full bilingual note lands with the LOG strings in the Register
  commit). `crates/awards` is NOT edited.
- **Station page** (`app/stn_card.c` `next_log`): `BOOK\LOG.ADI` is read first
  (from `SDP_BOOK`); `stn_log`'s date-minute dedup counts a contact once
  across files, and only the tail is read (`w->past.cut` marks "more"). The
  streaming station reader does not itself suppress a just-deleted contact
  still in the tail (a deletion record carries no date to key on); AWARDS does
  the full resolution. A later improvement is to teach `stn_log` id/rev/del
  (a small change to `app/stn_look.c`) or buffer the BOOK tail and feed it
  through `qso_resolve`.

Built headless (SDL=0): `AWARDS-sim` and `shackbox-sim` both link clean.
Not run here: the ARM build and `test_stack_depth` (no `arm-none-eabi-gcc`).

### Duplicate resolver — to consolidate

Two resolvers now exist with the same job:

- `app/qso_resolve.c` (this session) — **wired** into AWARDS and the station
  page, operates on the ADIF buffer, host-tested (`test_qso_resolve`).
- `app/log_merge.c` (the other session) — a resolver over `(id, rev, deleted)`
  events, host-tested (`test_log_merge`), but **nothing calls it**.

Recommend deleting `app/log_merge.c`/`.h` and `tests/test_log_merge.c` (and
their `TESTS += log_merge` line) when consolidating, since `qso_resolve` is
the one in use. Left in place here to avoid deleting the other session's
just-pushed work without the user's go-ahead.

## Not done — the LOG card app (parts 1–4, 6, 8, and the Register commit)

The on-radio LOG card app (`firmware/src/apps/log/`) is **not built**. It is
a large multi-screen LVGL app that must be screenshot-verified in English and
Japanese; it is the next work. Everything needed to build it efficiently is
below.

### Kit card-app shape (copy AWARDS)

`app_def` with `.shell = &kit_page_shell`, `.page = &page` (a `struct
kit_page` with `build`/`update`/`closed`/`main_dial`/`multi`/`push`/`back`),
and the card driver hooks `.card_ready` / `.card_poll` / `.card_busy` /
`.leaving`. Mirror `apps/awards/awards_app.c` + `awards_card.c` +
`awards_ui.c` (a card driver phase machine polled from `card_poll`, a snapshot
the UI reads). Card access is `sdp_find`/`fat_reader`/`fat_read_at` as in
`awards_card.c`. Lent RAM via `app_kit_spans` (see `start_mem` there).

### Registration checklist (one "Register LOG" commit — added lines only)

- `firmware/build.py` APPS tuple: `("LOG.BIN", None, "the LOG app")` — `None`
  for the library symbol, like `PSK.BIN` (browse uses no shackbox-modes call).
- `fs/sd_paths.h`: `#define SDP_APP_LOG "LOG.BIN"`.
- `app/menu_nav.h`: add `P_LOG` to the page-id enum (near `P_BEACONS`).
- `app/app_tiles.c`: `{ P_LOG, SDP_APP_LOG, STR_NAV_DIGI_LOG },`.
- `app/menu_nav.c`: the what-text row `{ STR_NAV_DIGI_LOG,
  STR_NAV_DIGI_LOG_WHAT, P_LOG }`, the name `[P_LOG] = "LOG"`, and put `P_LOG`
  in the right MENU-2 section row (with `P_AWARDS` — logging tools).
- `apps/pages.mk`: add `LOG` to `PAGE_APPS`, a `LOG_PAGE :=` list
  (`apps/log/log_app.c apps/log/log_card.c apps/log/log_ui.c app/qso_resolve.c`
  — note: do NOT `#include qso_resolve.c` in the LOG app if it is listed here;
  pick one), a `LOG_STACK` line if the card driver gets its own task, and
  `-Iapps/log` in `PAGE_INC`.
- `ui/lang/en.txt` and `ui/lang/ja.txt`: `NAV_DIGI_LOG`, `NAV_DIGI_LOG_WHAT`,
  and every `LOG_*` screen string (English and Japanese), then run
  `python3 firmware/tools/lang.py gen` to regenerate `ui/str_en.c` /
  `ui/str_id.h` (do NOT hand-edit those — they are generated).
- The per-app **icon** (order, 2026-12-25: a distinct icon, its own section,
  a test fails for no/shared icon). Find the icon registry the icon/section
  test checks (search the tools for that test) and add LOG's own glyph; group
  LOG under the logging/tools section.
- Add the AWARDS `log_truncated` bilingual note string here too (replacing the
  `"+"` placeholder in `awards_ui.c`).

### The screens (parts 1–6)

1. **Browse** (part 2): newest-first, a screen at a time, 50,000 contacts,
   never the whole log in RAM. `LOG.IDX` (`BOOK_IDX_FILE`, 16-byte entries,
   `logbook::index` format) is the LOG app's own cache to **write** (qso_log
   reads it). Gotcha: an `IndexEntry` stores offset/call_hash/date/minute/band/
   class/flags but **NOT id or rev**, so it cannot resolve edits by itself —
   to show only winning revisions, read each candidate record (by its offset)
   for its id/rev and skip ids already shown while walking newest→oldest, with
   a bounded "seen ids" set. Columns: date, time, call, band, mode, path mark,
   upload/confirmation letters (the entry flags give conf; upload state is from
   `LOG.STA`). If `LOG.IDX` is missing/stale (`sbx_logj_index_check`), rebuild
   it (part 6) first.
2. **Search** (part 3 of the order's list): by call, date range, band, mode,
   not-confirmed, not-sent, park, summit — over the index plus `LOG.STA`.
3. **Edit / delete**: through the main program's writer — `qso_save`
   (a new revision) and `qso_del` (a deletion record) in `app/qso_log.c`; never
   rewrite the file in place. The smallest kit/app call for it, with a test.
4. **Export screens**: on top of `crates/logbook::export`. This needs that
   module reachable from C — add FFI (`sbx_logj_export_*` in
   `crates/shackbox-ffi`, a Register-commit shared list) wrapping
   `export::write_record`/`write_header`/`pota_required`/`wwff_filename`, or
   re-drive it. Formats and rules already done in the crate.
5. **Import** from `\SHACKBOX\LOGS\IMPORT` (4 kB at a time): "whole log" and
   "awards only"; skip+report a bad record by line; the same file twice adds
   nothing (match rule = `cloud/b4-log-core`'s). Offer old `APPLOG.ADI`, POTA
   day files, CONTEST exports once.
6. **Backup / tidy / rebuild**: dated copy; tidy via `LOG.NEW`→check→rename
   (`merge::Resolver`+`keep`, same as export); rebuild `LOG.IDX`, `CALLS.IDX`,
   and the "needed" store.

### Radio test steps (when the app exists)

Log made-up contacts (K1ABC …) across POTA/SOTA/WWFF/plain incl. an edit and a
delete; browse newest-first on a 50k-record card (memory stays bounded); search
each field; edit and delete survive a restart; import twice (no dupes); export
each format and read it back; tidy with a simulated cut at each step; damaged
files give a plain message; AWARDS and the station page show the BOOK contacts
and the "too big" note.
