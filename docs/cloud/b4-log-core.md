# cloud/b4-log-core — the on-card format of ShackBox's one logbook

A library only (crate `logbook`, extended) and its C interface (crate
`shackbox-ffi`, new module `logj_if` and header `shackbox_logj.h`). No
firmware file is touched; no transmit path is added. Not tried on a radio.

This is the record format, journal, index, status lines, "worked before?"
structures, import matching and tidy that the Beta.4 logbook will sit on. It
follows `docs/LOGGING_DESIGN.md` (sections A, B3, C1), and where this order
and that note differed, the order won (see "Decisions", below).

## What it does

`crates/logbook` gains six modules beside the existing small `Qso`/`Log`
(which are unchanged and still pass their tests):

- `record` — the full `Record`: every ADIF 3.1.8 field the logbook keeps,
  the journal's own fields (`id`, `rev`, `deleted`, time source), the
  confirmation bits, and the classifications a mode needs:
  - `mode_class(mode, submode)` — four classes: CW, PHONE (SSB/AM/FM and every
    digital-voice submode), IMAGE (SSTV/FAX/ATV), DATA (the rest). The
    existing three-class `mode_group` is left alone for the contest/POTA dupe
    rule.
  - `lotw_mode`, `lotw_prop`, `lotw_sat_ok` — what the ARRL's Logbook of the
    World makes of a mode and a propagation mode (the table and rules of
    `docs/LOGGING_DESIGN.md` section B3; nothing of TQSL's copied).
- `journal` — `write_record` puts a `Record` on one ADIF line ended `<EOR>`
  CR LF, with `APP_SHACKBOX_ID/REV/TSRC/DEL` and, last, `APP_SHACKBOX_CK`
  (eight hex digits, CRC-32 of the line before the check). `JournalReader`
  reads bytes a chunk at a time (a card sector, a whole file, any size)
  through a caller-lent line buffer, yields each whole record and counts the
  skips; `new` requires a matching check (our journal), `lenient` takes
  another program's no-check records (an import). A torn, badly-checked, or
  over-long record is skipped, never a panic and never a wrong record
  accepted.
- `status` — `StatusLine` writes and parses
  `S|id|rev|service|state|yyyymmdd*HH` (the contest-style XOR seal) for a
  second file `LOG.STA`. Six services (LoTW, QRZ, Club Log, eQSL, HamQTH,
  Wavelog) and six states (WAITING, SENT, DONE, REFUSED, HELD, CONFIRMED).
- `index` — the 16-byte `IndexEntry` (offset, call hash, date, minute, band,
  mode class, flags), a `Builder` that writes a `SBIX` header (count +
  CRC-32 of the entries) then the entries, and `check`, which refuses a
  stale (wrong count), short or corrupt index so it is never trusted.
  `call_hash64`/`call_hash32` are shared with the worked-before structures.
- `worked` — `CallFilter`, a Bloom filter (k=7) over caller-lent bits: an
  instant "never" with no card read, never a false "no"; and `CallTable`,
  the exact table (one `Entry` per call, sorted by hash, with a
  band-by-mode-class bitmap), searched by binary search through a
  "read this sector" callback.
- `merge` — `Record::same_import` (call, band, mode class, 30-minute window);
  `merge_confirmations` (adds only the bits a `Trust` allows, never
  un-confirms); `file_is_lotw` (a LoTW mark is trusted only from a file whose
  `PROGRAMID` is `LoTW`); `Resolver` + `keep`, which work out the winning
  revision of each id (highest; a deletion at the top removes the id) and
  drive a stream tidy.

`crates/shackbox-ffi/src/logj_if.rs` exposes all of this to C over
caller-lent memory (integers and pointers only; no float; nothing keys).

## Screens

None. This is the on-card format and the library behind it; the pages are
Beta.4 firmware work and are not in this order.

## Files

New, in `crates/logbook/src/`: `record.rs`, `journal.rs`, `status.rs`,
`index.rs`, `worked.rs`, `merge.rs` (and additions to `band.rs`, `lib.rs`).
Tests in `crates/logbook/tests/`: `record_fields.rs`, `journal_roundtrip.rs`,
`status_lines.rs`, `index_file.rs`, `worked_before.rs`, `import_and_tidy.rs`.

New, in `crates/shackbox-ffi/`: `src/logj_if.rs`,
`include/shackbox_logj.h`, `c/test_logj.c` (and the registration lines in
`src/lib.rs` and `c/Makefile`).

The on-card files the format is meant for (the firmware will read and write
them in Beta.4; this library only defines their bytes): `LOG.ADI` (the
journal), `LOG.STA` (status lines), `LOG.IDX` (the search index),
`CALLS.IDX` (the sorted call table), all under `\SHACKBOX\LOGS\BOOK` per
`docs/LOGGING_DESIGN.md` C1.1.

## Test results (exact, this machine)

All run in this cloud container; `cargo test -p logbook -p shackbox-ffi
--release` is green.

- `record_fields` 6, `journal_roundtrip` 7, `status_lines` 5, `index_file`
  4, `worked_before` 4, `import_and_tidy` 6 — all 0 failed.
- `logbook` unit + the pre-existing `logbook`/`adif_spec`/`mode_tables`
  tests: 0 failed.
- `shackbox-ffi` tests: 204 checks + the rest, 0 failed.
- C test `c/test_logj.c` via `make test_logj`: "all checks passed".
- Highlights: 50,000 records written and read back equal (fed 512 bytes at a
  time and at 1/7/200/511/513/4096-byte chunks, 0 skipped); a file cut at
  every byte of its last record loses only that record; 10,000 random
  corruptions never panic and never yield a record we did not write; the
  worked-before table equals a plain scan over 5,000 queries; the Bloom
  filter's measured false-positive rate at 25,000 calls in 32 kB is ~0.65 %
  and it never gives a false "no".
- `clippy -p logbook -p shackbox-ffi --release --all-targets -- -D warnings`:
  clean. `cargo fmt --check`: clean.
- `python3 firmware/tools/test_tx_paths.py`: 52203 checks, 0 failed (no
  transmit path added). `python3 firmware/tools/test_stack_depth.py`: 105
  checks, 0 failed.
- `make -C firmware/src sim` then `python3 firmware/tools/test_sim_all_pages.py`:
  1150 checks, 0 failed.

## Bytes and RAM (the report the order asked for)

Record size on the card (the 50,000-record test): **average 425 bytes,
worst 507 bytes** — every realistic single contact is under one 512-byte
sector. A record with an unusual number of award/reference fields all at
once (never a real contact) runs ~900 bytes; `write_record` handles it when
given a bigger buffer, and such a line still parses whole and is skipped
cleanly if torn.

Struct sizes, measured on this 64-bit host (`usize` = 8). On the ARM
(`usize` = 4) `Record` and the in-RAM `IndexEntry` are smaller because each
`Field` keeps a `usize` length; not measured here (no ARM toolchain in the
container).

| Structure | Size | Notes |
|---|---|---|
| `Record` | 856 B (host) | a handful live in RAM at a time (the entry card, an import compare) |
| `IndexEntry` | 20 B in RAM, **16 B on the card** | |
| `worked::Entry` | 16 B | on the card |
| `Slot` (resolver) | 8 B | |
| line buffer | 512 B | one, caller-lent, for the journal reader/writer |

RAM each scaling structure needs for 5,000 / 25,000 / 50,000 contacts
(the on-card tables are searched a sector at a time and are **not** held in
RAM):

| Structure | 5,000 | 25,000 | 50,000 | Where |
|---|---|---|---|---|
| Bloom filter (for <1 % false "maybe") | ~6.5 kB | 32 kB | 64 kB | RAM, caller-lent (~1.3 bytes/call) |
| Resolver table (tidy, 8 B/slot, <80 % load) | ~52 kB | ~256 kB | ~512 kB | RAM in the LOG app during a tidy only |
| Search index `LOG.IDX` (16 B/entry) | 80 kB | 400 kB | 800 kB | **card** |
| Call table `CALLS.IDX` (16 B/entry) | 80 kB | 400 kB | 800 kB | **card** |
| Journal `LOG.ADI` | ~2.1 MB | ~10.6 MB | ~21.3 MB | **card** (≈425 B avg × N) |

So the main program's steady cost is the Bloom filter (32 kB at 25,000, the
design's figure) plus a line buffer and a few records; the big tables stay
on the card, and the resolver's larger table is the LOG app's, only while
tidying.

## Kit calls and settings added

None. This order adds no app, no kit call, and no settings byte (it is the
library and its C interface only). The firmware wiring, the pages, and any
settings are Beta.4 work.

## What was NOT tested

- Nothing ran on a radio.
- No ARM build: `arm-none-eabi-gcc` is not in the container, so
  `python3 firmware/build.py` could not run. The library is `no_std`,
  allocation-free and already builds for ARM as part of the firmware; this
  order changed none of its build-affecting shape, but the ARM compile of
  these new modules has not been done here.
- `make -C firmware/src test` ran but reports 77 failures, **all** of them
  from tools missing in the container: `mkfs.vfat`/`fsck.vfat` (dosfstools
  not installed) for the FAT-image tests (`test_fat`, `test_transfer`,
  `test_log_card`, one `test_replay` case) and the SDL/"did not build" cases
  (`test_meter_draw`, `test_layout_mem`, `test_card_check`,
  `test_bug_report`). None of these touch this order's code (zero
  `firmware/` files changed); they fail the same way on a clean `beta4` in
  this container.
- The LoTW mode table and PROP_MODE rules are a programmer's reading of
  `docs/LOGGING_DESIGN.md` B3 (TQSL's config and the LoTW help pages); they
  have not been checked against a live TQSL upload.
- Hash clashes: the index and the worked-before table key on a 32-bit call
  hash, so a clash (very rare: ~50000²/2³² is small) could give a false
  "worked" or conflate two calls in a search. Neither ever gives a false
  "not worked". Not exercised with a real clashing pair.

## What is not done (Beta.4 firmware, not this order)

- All firmware wiring: writing `LOG.ADI`/`LOG.STA` as contacts are logged,
  building and checking `LOG.IDX`/`CALLS.IDX`, the entry card and the LOG
  app (browse/search/edit/import/export/tidy), the award engine, and any
  upload/network code. These are deliberately out of scope (the order is
  library only).
- The C `sbx_logj_read` reads a whole buffer with a callback; a sector-at-a-
  time streaming read that keeps the reader's state across firmware calls
  can be added when the firmware needs it (the Rust `JournalReader` already
  streams; only the C shape would change).

## Decisions where the order and `docs/LOGGING_DESIGN.md` differed

- "Under 512 bytes" (order point 2, and the design note C1.1) is the
  target and the common case (average 425 B, worst 507 B for a realistic
  contact). A maximally-full record with every award field at once exceeds
  512 B; rather than refuse or truncate it, `write_record` is bounded by the
  buffer the caller gives, and `MAX_RECORD` (512) is documented as the normal
  line/sector size the firmware passes. A torn record is skipped by the
  reader regardless of length, so atomicity does not depend on 512.
- The reader's "accept a no-check third-party record" (order point 2) and
  "never accept a corrupted record" (the corruption test) are reconciled by
  the mode: `JournalReader::new` (our journal) requires the check and skips a
  record that lost it; `JournalReader::lenient` (an import) accepts a
  no-check record. The C interface exposes both through `require_ck`.

## How to test it on the radio (Beta.4, when the firmware wires it)

1. Build the firmware with the logbook wired to write `LOG.ADI` as contacts
   are logged; log a handful of contacts across bands and modes; pull the
   card and confirm the file is valid ADIF any logging program reads, and
   that each line ends `<EOR>` CR LF with an `APP_SHACKBOX_CK`.
2. Power-cut test: log while writing and pull power; on restart confirm the
   reader loses at most the one record being written and the skip count is 1.
3. Edit and delete a contact; run a tidy; confirm the tidied `LOG.ADI` keeps
   only the winning revision and drops the deleted contact, and that a
   logging program still reads it.
4. Build `LOG.IDX` and `CALLS.IDX` on the radio from a 10,000+ contact log;
   confirm a search by call/date/band returns the same contacts as a full
   scan, and that "worked this call before?" matches a scan.
5. Import an ADIF export from the operator's own logger and a LoTW report;
   confirm confirmations merge (card from any file, LoTW only from the LoTW
   file), importing the same file twice changes nothing, and no duplicate
   contacts appear.
6. Measure the real RAM, the index rebuild time for 50,000 records, and
   whether the Bloom filter's false-positive rate on the radio matches the
   host figure.
