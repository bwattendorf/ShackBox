# cloud/awards: award tracking and log-sync formats

Two cloud sessions, no radio; everything below ran on a PC. Not merged:
Bruce merges. Nothing here keys a radio, touches the network, or holds a
credential. Formats, rules and the companion protocol: `docs/LOGSYNC.md`;
sources: `docs/PROVENANCE.md`.

## Second pass (2026-12-21): what was added

Task (Bruce, 2026-12-21): awards from the logbook with a DXCC entity table
from a published source, WAS, VUCC, POTA/SOTA, progress per band and mode,
C interface in caller-lent memory; sync formats only (LoTW/QRZ/Club Log
files and ADIF), no network code, no credentials. The first pass
(2026-12-18, below) had built most of the tracker; this pass adds:

- **The DXCC entity list ships** (`crates/awards/src/entities.rs`): all
  402 ADIF DXCC codes with name and Deleted flag, from the ADIF 3.1.8
  enumeration (adif.org/318, released 2026-10-12; identical to 3.1.7's;
  adif.org states no licence, ADIF is an open data-exchange standard).
  340 current, 62 deleted: the ARRL's counts. On the ARM the table is
  4824 bytes of `.rodata` (measured with llvm-nm) plus 4528 bytes of name
  text; no `.bss` or `.data` in `awards`, `awards_if` or `logsync_if`.
- **DXCC as the award counts it**: `dxcc_current` (current entities only),
  `dxcc_deleted` (apart), `dxcc_needed_current` (from the shipped list, no
  prefix table needed), `dxcc_has`; `Candidate::dxcc` so a spot that names
  its entity gets the "new one?" check without a lookup.
- **Country Files `cty.csv` as the prefix table** (`load_cty_csv`):
  AD1C's Country Files are **MIT-licensed** (country-files.com/copyright
  and `copyright.txt` in every zip, read 2026-12-21). The first pass had
  found no licence and shipped no table. The file is still not committed
  (tests use text written in its layout, an `#[ignore]`d test reads a real
  copy via `SBX_CTY_CSV`), but MIT allows shipping it on the card with its
  `copyright.txt`: **Bruce decides**. Whole calls (`=CALL`) can be left out
  to halve the index (CTY-3639: 8920 keys with, 4819 without; about
  112 kB or 63 kB on the ARM, plus the 108 kB text). WAE-only lines (`*`)
  carry their DXCC parent's code. On CTY-3639 every code is in the ADIF
  list and every current entity has a line; W1BAW, VE3, G, JA, KH6, KL7
  resolve as expected.
- **Confirmation import from any ADIF download** (`sync::confirm`):
  Club Log / QRZ exports, another logger's file, a saved LoTW report;
  `QSL_RCVD`/`LOTW_QSL_RCVD`/`EQSL_QSL_RCVD` Y or V, filtered by the kinds
  the caller trusts from that source; nearest match by call, band, kind of
  mode within 30 minutes; bits only ever added; empty details filled.
- **ADIF for TQSL** (`adif::write_tqsl_record`, `adif::tqsl_ready`,
  `export::export_tqsl` from memory and `export_tqsl_adif` from the log
  file): only the fields LoTW uses (CALL, QSO_DATE, TIME_ON, BAND, FREQ,
  MODE/SUBMODE per ADIF 3.1.8, PROP_MODE, SAT_NAME, STATION_CALLSIGN);
  contacts TQSL could not sign (bad call, date before 1945-11-01 or bad
  time, no band, no mode, satellite without SAT_NAME) are left out and
  counted with the first one's number. TQSL on the PC signs (`.tq8`) with
  the operator's own certificate; **nothing here signs or fakes signing**.
- **`SAT_NAME`** (`AwardQso::sat`) read and written.
- **cloud/adif-check is merged into this branch** (d0a14f9: ADIF 3.1.8
  MODE/SUBMODE in `crates/logbook`), because LoTW needs FT4 as MFSK/FT4
  and so on. Merge cloud/adif-check first (or with this branch); it was
  clean against master.
- **C interface** (`shackbox_awards.h`, `shackbox_logsync.h`):
  `sbx_awards_cty_size`/`_cty_load`, `sbx_awards_dxcc_status`/`_name`/
  `_count`/`_needed`, `sbx_awards_new_dxcc`, `sbx_logsync_confirm_read`
  (callback with the SBX_QSL_* bits), `sbx_logsync_export_tqsl`
  (`sbx_logsync_tqsl` result). Integers and pointers only; caller-lent
  memory; covered by `abi_guard` (same source files) and `c/test_awards.c`.

### Buffer sizes (ARM, unchanged where not said)

- Tracker `RadioAwards` (`sbx_awards_work_size`): about 34 kB, as before.
- Prefix index: 16 bytes an entity + 12 a key (`sbx_awards_table_size` /
  `sbx_awards_cty_size`); the text stays in the caller's buffer.
- `AwardQso` grew by `SAT_NAME` (16 bytes + length).
- TQSL export: a 512-byte record scratch on the stack; output buffer the
  caller's (a record is under 250 bytes).

### Tests that ran in this pass

See "Checks" below for the workspace numbers. New in
`crates/awards`: `tests/entities.rs` (4: list shape and counts, spot
checks incl. deleted Abu Ail / Aldabra / Bajo Nuevo, current vs deleted
vs unknown codes worked and confirmed, needed list, new one by code),
`tests/cty.rs` (7 + 1 ignored: counts, lookups incl. zone overrides,
longest prefix, whole calls with and without, WAE line, maritime,
portable forms; 13 bad lines with line and kind; too-small arrays; CR LF;
10000 random corruptions without a panic; the real file),
`tests/confirm_tqsl.rs` (9: SAT_NAME round trip, every TQSL problem,
TQSL record fields and absence of others, read back through awards and
through `logbook`, export skipping and resuming, file-text export equal
to memory export at 5 markers x 4 buffer sizes x header, confirmations by
kind/accept mask/nearest/across midnight/not removed/headerless, into the
tracker's confirmed DXCC and WAS, every cut and 5000 corruptions).
`c/test_awards.c` gained the new C calls (cty table at odd offsets, DXCC
list and counts, confirm callback, TQSL export with a skip).

### What the firmware pages must do (not built here)

- Load the prefix table from the card at the awards page's open
  (`SHACKBOX\CONFIG\CTY.CSV` or the own format), memory from the heap
  while the page is open; show the load error's line and kind.
- Stream the log file through `sbx_awards_add_adif`; show per award:
  worked/confirmed, goal (`sbx_awards_goal`), by slot (mixed, CW, phone,
  data, each band, SAT); DXCC as `sbx_awards_dxcc_count` current, deleted
  shown apart; the needed lists.
- Settings: which confirmations each award accepts; which kinds to trust
  from an imported file (default: LoTW bits only from a LoTW report).
- Mark "new one" on decodes, spots and the scanner (`sbx_awards_new_one`,
  `sbx_awards_new_dxcc`).
- Sync page: write the TQSL file to the card or hand it to the PC
  companion, keep the marker only after the PC confirms TQSL has it; import
  confirmation files the operator drops on the card. No network code in
  this pass; uploads stay behind an operator switch, OFF by default.

### Not done in this pass

- Deleted entities by date: ADIF has no deletion date, so a contact
  logged with a deleted code is credited as deleted whenever it was made.
- A shipped `cty.csv` (licence allows it; Bruce decides), and the
  firmware updating it.
- The VUCC thresholds and WAS rule were not re-read this pass (sources as
  recorded on 2026-12-18 in PROVENANCE).
- SOTA points (need summit values), POTA hunter-by-band awards, WAS
  endorsements by specific digital mode, WAZ/IOTA confirmation policies.
- Club Log's own confirmation download format was not seen: the import
  reads standard ADIF QSL fields only.
- Pre-existing, noticed not changed: `export` (and the new TQSL export,
  to match it) reports 0 bytes when no record fits, even with a header.

## Checks (second pass, 2026-12-21, all on the PC)

- `cargo test --workspace --release`: 2041 passed, 0 failed, 32 ignored
  (the real-audio surveys and the real `cty.csv` test). Run before the
  last commit, which only moved the new C functions above the test module
  for clippy; after it, `cargo test -p awards -p shackbox-ffi -p logbook
  --release`: 254 passed, 0 failed, 2 ignored.
- `cargo test -p awards --test cty -- --ignored` with `SBX_CTY_CSV` set to
  CTY-3639's `cty.csv` (not committed): passes (346 entities; 8920 keys
  with whole calls, 4819 without).
- `cargo clippy --workspace --all-targets -- -D warnings`: clean.
- `cargo build -p shackbox-ffi --release --target armv7a-none-eabihf`:
  builds; sizes above.
- `make -C crates/shackbox-ffi/c test` (Open705 develop cloned for
  `modes.h`): all 61 C tests pass, `test_awards` included.
- Not run: anything on a radio or in the simulator; TQSL itself on the
  produced file (no TQSL in this container: the file follows ADIF 3.1.8
  and the fields TQSL documents, but TQSL has not read one).

## First pass (2026-12-18)

### What was built

- New crate `crates/awards` (no_std, no allocation, no floats; uses
  `logbook`'s `Qso` and fields):
  - `AwardQso`: a contact plus the award fields (contact number, DXCC,
    zones, continent, state, IOTA, POTA and SOTA refs both ways, VUCC grids,
    propagation mode, card / LoTW / eQSL confirmations). `adif`: a tag
    tokenizer, a reader and a writer for all of them (`APP_SHACKBOX_ID`
    carries the contact number; `SIG`/`SIG_INFO` read as POTA when
    `POTA_REF` is absent).
  - `call`: callsign checking and portable forms (`/P` and other "how"
    suffixes, `VE3/W1XYZ`, `W1XYZ/KH6`, `W1XYZ/6`, `/MM` and `/AM`).
  - `table`: a prefix table read at run time from the operator's text file
    (format of our own, documented) into caller-lent arrays; longest
    prefix, whole-call entries, zone overrides, line-numbered errors.
    **No third-party table ships**: no redistribution terms could be found
    for the community country files, so only a small test table is in the
    tests.
  - `tracker::Awards`: DXCC, WAS, WAZ, VUCC, IOTA, POTA hunter and
    activator, SOTA chaser and activator; worked and confirmed by mixed /
    CW / phone / data / each band (satellite its own slot); accepted
    confirmations per award (default card or LoTW); relayed contacts
    (RPT, INTERNET, ECH, IRL) count for nothing; "still needed" for DXCC
    (from the table), WAS and WAZ; VUCC grid lists and goals; activation
    progress; a "new one?" check for a decode or spot (new entity, on the
    band, on the mode, zone, state, grid, IOTA, park, summit) that counts
    nothing. Fixed sizes; anything that does not fit is reported
    (`overflow`). About 34 kB on the ARM as `RadioAwards`; all-zero bytes
    are a valid empty tracker.
  - `sync::export`: ADIF of the contacts above a sync marker, in number
    order, whole records, resumable (from contacts in memory in any order,
    or straight from the log file's text).
  - `sync::lotw`: reading a LoTW QSL report (refusing a login error page),
    matching (call, band, kind of mode, 30 minutes, nearest) and marking
    contacts LoTW-confirmed, filling their empty details; the report query
    string.
  - `sync::upload`: Club Log real-time, QRZ Logbook insert and eQSL
    (unverified format) request bodies, their replies, URL encoding, a
    redactor that masks every secret, the User-Agent.
  - `sync::sha256` (SHA-256, HMAC-SHA-256) and `sync::proto`: the PC
    companion frames (kinds, authenticated frames, replay check), pairing
    with a one-time code, session keys, and the payloads.
- C interface: `shackbox_awards.h` (`sbx_awards_*`, everything in
  caller-lent memory, no static state) and `shackbox_logsync.h`
  (`sbx_logsync_*`, pure functions, receive state in a caller struct).
  Integers and pointers only; both are in `abi_guard`.
- `docs/LOGSYNC.md`: table format, the award rules as applied, what each
  service takes, the export and the companion protocol draft.

### Tests that ran (all pass)

- `cargo test --workspace --release`: 1117 passed, 0 failed, 26 ignored
  (the existing real-audio surveys). `cargo clippy --workspace
  --all-targets`: no warnings. `cargo build -p shackbox-ffi --release
  --target armv7a-none-eabihf`: builds. `make -C crates/shackbox-ffi/c
  test` (with Open705 develop cloned for `modes.h`): all 41 C host tests
  pass, including the new `test_awards`.
- `crates/awards` (51 tests):
  - `tests/lookup.rs` (9): longest prefix, whole calls, zone overrides,
    every portable form above, maritime, not-an-entity, invalid calls by
    kind, call parts, table names and counts, every table error with its
    line, first-of-a-repeat wins, 3000 random tables and calls without a
    panic.
  - `tests/tracker.rs` (14): DXCC by band and mode with card / LoTW /
    eQSL and the DXCC field over the table; accept settings and clear;
    DXCC needed list; WAS (US entities only, DC/provinces/bad codes not
    counted, field without table); WAZ (field over table, overrides);
    VUCC (4-character grids, HF and 2-character grids ignored, corner
    stations, satellite slot, goals); grid numbers round-trip; relayed and
    bad contacts; IOTA (including an over-long value refused); POTA hunter
    lists and activator (dupe rule by kind of mode, other band counts, the
    10th contact, next UTC day, two-fers); SOTA chaser and activator (a
    portable form is the same station); the "new one?" bits without
    counting; overflow; a zeroed tracker behaves as an empty one.
  - `tests/adif.rs` (7): full round trip, all-or-nothing records, other
    programs' spellings, POTA_REF over SIG_INFO, every truncation, lengths
    counting bytes, 5000 corrupted records without a panic.
  - `tests/sync.rs` (21): export across many calls (each once, in order,
    from shuffled memory), resend after a dropped link, errors, export from
    file text byte-for-byte; LoTW matching (FT4/FT8 same kind, across
    midnight, 31 minutes too far, wrong band, unconfirmed records),
    idempotent re-apply, nearest of two, login page refused, query string;
    URL encoding of every byte; Club Log / QRZ / eQSL bodies and replies;
    the redactor never leaves the secret (plain or encoded) in four kinds
    of body; SHA-256 against FIPS 180-4 vectors (including a million "a"
    and odd feed sizes), HMAC against RFC 4231 cases 1, 2, 6; frames
    round-trip, every flipped bit and every cut caught, wrong or missing
    key refused, unauthenticated kinds limited to the handshake; a full
    pairing, later session and sync of 20 contacts in pieces with
    acknowledgements and a CONFIRM; replay refused; payload parsers refuse
    wrong lengths; 20000 random frames without a panic; day numbers
    against Python's datetime.
- `shackbox-ffi`: a Rust test of the C functions in unaligned memory, and
  `c/test_awards.c` (the header's structs from C: tracker and table at odd
  offsets, lookups, adds from structs and ADIF, counts, needed lists, new
  one, export resumed, LoTW report through the callback and match, Club
  Log / QRZ / eQSL bodies redacted, pairing keys and a frame each way with
  a replay refused, a bad `work` refused after `done`).

### Not done (first pass)

- Anything in the firmware: the award pages and maps, the operator-type
  view, the settings page for sync and pairing, loading the table and log
  from the card, the "new one" flag on decode/spot/scanner screens.
- Any network code: uploads, the LoTW download, discovery of the PC.
- LoTW signing (TQSL with the operator's certificate; planned on the PC
  companion, never on the radio). The PC companion program itself.
- A prefix table to ship (second pass: the Country Files are MIT and
  `cty.csv` is read directly; shipping it is Bruce's call).
- eQSL's format checked against eQSL; reply parsing for eQSL; Club Log's
  API key (must be requested by the developer and kept out of this public
  repo); HRDLog, HamQTH, POTA and SOTA services.
- Encryption of companion frames, and a password-authenticated key
  exchange for pairing (the 6-digit code can be brute-forced from a
  recorded pairing exchange: see `docs/LOGSYNC.md`).
- Award rules not modelled: DXCC challenge (deleted entities: done in the
  second pass, without dates), WAS
  endorsements by specific digital mode, WAZ's own confirmation policy,
  IOTA's credit system, SOTA points (need summit values), POTA hunter
  awards by band.
- Nothing on a radio.
