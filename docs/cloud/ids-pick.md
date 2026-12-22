# cloud/ids-pick: a DMR/P25 contact picker over IDS.BIN

Built by a cloud session on 2026-12-22 with no radio. PC-tested only. Not
merged into master; Bruce's local session reviews and merges. Nothing in
`firmware/src`, `site/` or CLAUDE.md was touched (library and the C
interface only). Nothing transmits; no network code.

## The problem

The firmware already reads `\IC-705\IDS.BIN` (OpenDMR's "ODID" format, built
on the PC from RadioID's user list) to look **one ID up** and show its
callsign, operator name and place (`firmware/src/app/ids.c`, a port of
OpenDMR's MIT `dmr_ids.c`). A picker needs the other direction: search the
same file by ID prefix, callsign prefix or name, and show results a page at
a time. That is what this crate adds.

The ODID layout was re-derived from the firmware reader and the documented
header; no other-vendor source was read. OpenDMR's `dmr_ids.c` is MIT (it is
not one of the 21 non-commercial OpenDMR files in `firmware/docs/LICENSES.md`),
so porting its reader is allowed. Added to `docs/PROVENANCE.md`.

## What was built

### `crates/ids` (no_std, no allocation, no panics, `#![forbid(unsafe_code)]`)

- `Reader<S: Source>` opens and validates a file exactly as the firmware
  does: magic `ODID`, version 1, non-zero records/blocks, `countries < 255`,
  body size within the file, `blocks <= size/4096`, every bit-field class
  width `<= 24`. (The header CRC is **not** verified — the firmware does not
  verify it either, so the reader accepts exactly the files the firmware
  accepts.) `Source` is the same `len`/`read` callback shape the other
  file readers in the workspace use; `&[u8]` implements it for an in-RAM
  file and tests.
- `search(Query, page, &mut Page)` fills the caller's `Page` (up to
  `PAGE == 8` results) with one 0-based page of matches, **sorted by ID
  ascending** (the file's natural, stable order), plus `more` (is there a
  further page) and `skipped` (matches skipped to reach this page).
- Three searches, all case-insensitive over ASCII:
  - `Query::Id("312")` — IDs whose **decimal text** starts with the digits.
  - `Query::Call("W1")` — callsigns that **start with** the text.
  - `Query::Name("smith")` — operators whose name **contains** the text.
  An empty, over-long (> 7 digits for ID) or non-UTF-8 query matches nothing;
  an ID query with a leading zero matches nothing (no DMR ID has one).

### Speed: the ID search uses the on-file block index

The only index in the file is the block index (the first ID of each 4 KB
block). An **ID-prefix** search turns the decimal prefix into the few
contiguous ID ranges it covers (one per decimal length, e.g. `31` → `[31,32)`,
`[310,320)`, … `[3100000,3200000)`), binary-searches the block index for the
start of each, and scans only those blocks. A test on a 16000-entry file
(≈500 blocks) confirms the ID search reads about 60 file sectors while a
full scan reads hundreds — it does not touch the whole file.

A **callsign** or **name** search has no on-file index, so it necessarily
streams every record in ID order and tests the one field it needs (resolving
the other fields only for the records that match). On a 300k-entry file that
is a one-pass scan of the database; it is the honest cost of those two
searches given the format has no call/name index. All three are bounded and
sorted.

### Memory: caller-lent only, no in-RAM structure

Nothing is built in RAM and the crate has **zero static RAM** (`.bss`/`.data`
= 0 on `armv7a-none-eabihf`). The only working memory is:

- the `Reader` — about **600 bytes** (one 512-byte file-cache sector + the
  decoded header + the `Source`), and
- the caller's `Page` — about **1744 bytes** (8 × a 216-byte `Info`).

The bit-reader window is 32 bytes on the stack during a block decode. No
allocation, no large buffer sized to the database.

### Robustness

Every file read is bounds-checked against the header sizes and every decode
loop is bounded, so a truncated, corrupt or hostile file yields fewer (or no)
results, never a panic or a runaway loop. Fuzz tests flip random bytes and
truncate the file at many points and run all three searches.

### C interface — `crates/shackbox-ffi/src/ids_if.rs`, `include/shackbox_ids.h`

`sbx_ids_*`, the same `size`/`read` callback shape as `sbx_mapfile_*`:

- `sbx_ids_open(src)` — validate the file; `0` or a negative code.
- `sbx_ids_search(src, kind, text, text_len, page, out)` — fill
  `struct sbx_ids_page` with one page (`SBX_IDS_BY_ID` / `_CALL` / `_NAME`);
  returns the result count (0..8) or a negative code. Each call opens the
  file afresh, so there is no handle to keep; `text` need not be
  NUL-terminated.

## Tests (all passing)

- `cargo test -p ids` — 4 unit + 11 integration tests. A test-only ODID
  encoder (`tests/common/mod.rs`, made-up data: invented IDs, callsigns —
  W1BAW allowed — names and places) builds a 1000-entry file; the searches,
  paging and sort are checked against an oracle:
  - ID / callsign / name search match the oracle across every page;
  - paging boundaries: page 0, the last (partial) page, one past the end,
    far past the end; `count`, `more`, `skipped`;
  - stable ascending-ID order for all three kinds;
  - empty and rejected queries return nothing;
  - carried callsign (`FIELD_CALL == 0`) and carried place within a block,
    plus the "other places" table and a second country;
  - the ID search reads far fewer sectors than a full scan (index is used);
  - open rejects short/magic/version/header-field errors;
  - truncation at many points and 400 random corruptions never panic.
- `cargo test -p shackbox-ffi` (lib) — `ids_if` round-trips through the C
  ABI shapes.
- `crates/shackbox-ffi/c/test_ids.c` — the C interface, building a tiny
  valid ODID file in C and searching it through `shackbox_ids.h`.

## Checks run

- `cargo test -p ids` and `cargo test -p ids -p shackbox-ffi --release`: pass.
- `cargo clippy --workspace --all-targets -- -D warnings`: clean.
- `cargo build -p ids --target armv7a-none-eabihf --release` and the same
  for `shackbox-ffi`: build; `ids` adds 0 bytes of static RAM.
- `make -C crates/shackbox-ffi/c test_ids` → `ids ok`.
- `cargo test --workspace --release` was **not** run to completion here
  (compiling every crate's release test binary exceeded the time budget);
  the workspace clippy over all targets did compile the whole workspace.

## Not done / notes

- No radio: nothing was run on hardware; the format was matched to the
  firmware reader, not to a real RadioID-built `IDS.BIN`.
- Callsign/name search is a full one-pass scan (no on-file index exists for
  them); only the ID search uses the block index.
- Name search is a substring match; callsign and ID are prefix matches.
- The reader does not verify the header CRC (matching the firmware).
- A record whose callsign or name cannot be resolved from the file's lists
  is skipped (as the firmware treats such a record as absent).
