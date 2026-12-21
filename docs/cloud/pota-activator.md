# cloud/pota-activator: the POTA activator as a library

Branch `cloud/pota-activator` (2026-12-21). Library and C interface only:
nothing in `firmware/`, no network code, nothing transmits, no SOTA.
PC-tested only; **not built into the firmware and not run on a radio.**

## What was built

- `crates/pota` (`no_std`, no allocation, no floats, no panics in
  non-test code; depends on `logbook` for `Field`, the band table and FREQ
  parsing, and on `awards` for its ADIF tokenizer, so neither is copied):
  - `refs`: park references of ADIF's POTARef form and lists of them.
  - `log`: the activation log, POTA's duplicate rule, the count of 10 per
    park per UTC day, multi-park activations (two-fers and more) and park
    to park.
  - `adif`: one upload file per park per UTC day, written record by record
    into a caller's buffer; and those files (or another program's POTA
    ADIF) read back into a log.
  - `parkfile`: a park list on the card, looked up by bisection over byte
    offsets through a read callback and one line buffer.
- `crates/shackbox-ffi/src/pota_if.rs`, `include/shackbox_pota.h`:
  `sbx_pota_*`, the log in caller-lent memory, park file through a
  callback. C test `c/test_pota.c` (in `make test`).

## The rules and where they come from (read 2026-12-21)

POTA's rules page (docs.pota.app/docs/rules.html, "Page last modified:
Nov 12 2026"), POTA's ADIF reference (last modified 2026-07-08) and its
Park-to-Park guide (2022-08-14); ADIF 3.1.6 for POTARef. Details and URLs in
docs/PROVENANCE.md.

| Rule | In the library |
|---|---|
| A valid activation: at least 10 QSOs from one park in one UTC day | `Log::count`, `Log::valid`, `NEEDED` = 10; the count is per `date` (UTC YYYYMMDD) |
| Activities at the same park on the same UTC day count together | the count is per park and day, whatever the site or time |
| Duplicates: same account, CALL, MODE (SUBMODE supersedes MODE), QSO_DATE, BAND, MY_SIG_INFO, SIG_INFO | a contact's upload rows are (park of ours, park of theirs or none); a row with a key already in that park's day is a duplicate: logged, not exported, not counted. **The mode is as logged** (SSB and FM on one band are two; FT4 and FT8 under MFSK are two). This differs from `logbook::Log::count_unique`, which groups CW/phone/data (stricter, contest style); that crate is left as it is |
| A station cannot work itself | `Reject::SelfContact`, comparing base calls (`W1BAW/P`, `VE3/W1BAW`) |
| Multi-park: overlapping area; a separate log per park | a "site" is the set of parks being activated (`set_site`, `sbx_pota_set_parks("US-1234,US-5678")`); each contact counts for every park of its site; export is per park |
| Park to park with an n-fer: one record per their park, each with one SIG_INFO | `Contact::their` (up to 4); export writes one row per park of theirs |

The count toward the 10 takes each (call, band, mode) once per park per
day. A park-to-park contact with a two-fer is two upload rows but one
contact on the air; POTA's page does not say whether both rows count
toward the 10, so the library counts one: it can only under-count, never
show "valid" early. Same for a station worked again after it moved to
another park (a new row for POTA, no new count here). Not handled: the
"location" part of the key for parks on a state line beyond the
`@location` in the reference; the overlap of a multi-park site (the
operator's job); "no QSOs in the future" (the caller's clock).

## File formats

**Upload file** (ADIF, header `ADIF_VER` 3.1.4: the newest fields written,
POTA_REF and MY_POTA_REF, came in 3.1.4): one per park per UTC day, the
contacts in the order logged, duplicate rows left out. Each record:
`STATION_CALLSIGN CALL QSO_DATE TIME_ON BAND FREQ MODE SUBMODE RST_SENT
RST_RCVD MY_SIG=POTA MY_SIG_INFO MY_POTA_REF`, plus `SIG=POTA SIG_INFO
POTA_REF` for park to park. MY_SIG_INFO/SIG_INFO carry the park without its
`@location` (as POTA's own examples), MY_POTA_REF/POTA_REF with it. Empty
fields are left out. A record is under 512 bytes (`RECORD_MAX`, tested
with the longest values). File names stay the firmware's
(`A<yymmdd><k>.ADI`, k = the day's park number from `park_of_day`).
Fields checked against ADIF 3.1.6 and POTA's guide; ADIF 3.1.8 was not
read in this session (cloud/adif-check covers 3.1.8 MODE/SUBMODE; the
caller passes ADIF MODE and SUBMODE already mapped).

**Reading back**: any ADIF; our parks from MY_POTA_REF (a list), else
MY_SIG_INFO when MY_SIG is POTA; theirs from POTA_REF, else SIG_INFO when
SIG is POTA. A record with a bad reference is refused and reading goes on;
text cut short ends the reading. Loading a record sets its parks as the
current site (set yours again after loading).

**Park file** (CSV, the user's own; e.g. `\SHACKBOX\LOGS\POTA\PARKS.CSV`):

```
reference,name,location,grid,latitude,longitude
K-0059,"Made-up Park, East",US-RI,FN41,41.5,-71.25
US-1234,Made-up Park 1234,US-RI,FN41ab,41.75,-71.5
```

- One park a line, `\n` or `\r\n`, RFC 4180 quoting (`"a, b"`, `""`).
- An optional header names the columns in any order; recognised:
  `reference`, `name`, `location`/`locationDesc`, `grid`/`grid6`/`grid4`,
  `latitude`/`lat`, `longitude`/`lon`; others ignored. Without a header:
  the order above. Blank and `#` lines are skipped.
- Sorted in park order: prefix (bytes), then the number as a number, then
  the location (`US-0999` < `US-1001` < `US-10000`). `check` /
  `sbx_pota_park_check` reports the first unsorted, duplicate or bad line
  by number.
- Grid 4 or 6 characters, latitude/longitude decimal degrees (to micro-
  degrees, no float); all may be empty, but a latitude without a longitude
  or a bad grid is an error.
- Lookup: about 2 log2(size) reads (tested: at most 50 reads on a 60 kB
  file). Lines must fit the buffer (`SBX_POTA_LINE_MAX` 256 is enough;
  names are cut to 48 characters).
- **POTA's own park list**: POTA's site offers park lists for download
  (a HAMRS community post, read 2026-12-21, says so but names no URL or
  terms). No terms of use for that download were found. Nothing of it is
  in the repository; whether users may download it and use it on the radio
  is for Bruce to check with POTA. The header mapping above is meant to
  read such a CSV if its columns use those names, but its real column
  names and order were **not** seen, and it may need sorting first.

## Buffer sizes (ARM, `armv7a-none-eabihf`, release build)

- Work area (`sbx_pota_work_size`): **36,107 bytes** (200 contacts, 8 park
  sets, read from the ARM build's code). Lend it from the heap only while
  the page is open. On the PC it is 44 kB (64-bit lengths).
- Static RAM: **0 bytes** (no `.bss`/`.data` symbol of the crate).
- Code: about 21 kB of text for the `pota::` and `sbx_pota_*` functions in
  the unlinked static library (an upper bound; LTO in the firmware link
  drops what is not called).
- Stack: the C functions keep a park line copy of 64 bytes, a `Park`
  (about 100 bytes) and a `Contact` (about 130 bytes); not measured with
  the firmware's stack_depth.py.
- Caller buffers: one park-file line (256 bytes), one ADIF record (512).

## What the firmware POTA page must change to use it

The page (`firmware/src/app/pota.c`, `pota_ui.c`, `pota_card.c`) does its
own POTA logic in C today. To move POTA onto the library (SOTA stays in
C: the library has no SOTA):

1. Link `sbx_pota_*`; take the work area (`sbx_pota_work_size()`) with
   `page_mem_take` when the page opens, `sbx_pota_work_init`, and
   `sbx_pota_work_done` before giving it back. That is about 24 kB more
   than the page's 11.5 kB today: check the heap with big pages open, or
   lower `SBX_POTA_LOG_N` (a rebuild of the library).
2. MY PARK: accept a comma list (two-fer) and call `sbx_pota_set_parks`;
   show each park's count (`sbx_pota_count`) and valid at 10.
3. LOG: fill `struct sbx_pota_qso` with the ADIF MODE and SUBMODE the page
   already maps (`FT4` -> `MFSK`/`FT4`, D-STAR -> `DIGITALVOICE`/`DSTAR`),
   and a THEIR PARK field for park to park (`their_parks`). 1 back = a
   duplicate: say "dupe, not counted". `SBX_POTA_E_SELF` for our own call.
4. Replace `pota_is_dupe`, `pota_count`, `pota_log_add` and, for POTA
   activations, `pota_adif_record` with the library: the page's dupe rule
   today has no SIG_INFO and no SUBMODE in the key.
5. Card files: write each day's park file with `sbx_pota_adif_header` +
   `sbx_pota_adif_next` (one per `sbx_pota_park_of_day`, names
   `A<yymmdd><k>.ADI` as now), or append records as they are logged and
   rewrite at the end of the day (the library leaves duplicates out only
   on a whole-file export). At start or a new UTC day, load the day's
   A-files with `sbx_pota_adif_load`, then set the parks again.
6. Park names: a `PARKS.CSV` in the POTA folder (add to `sd_paths`),
   `sbx_pota_park_find` when a reference is typed (show the name and
   location, or "not in the park list"), `sbx_pota_park_check` once when
   the file changes (show the bad line). A read callback over
   `fat_read` at an offset.
7. Tests: the page's host tests for the new calls, and the simulator
   script; then on the radio.

## Tests that ran (2026-12-21)

- `cargo test -p pota --release`: 31 tests (refs 4, log 12, adif 8,
  park file 7): the 10-count and 9, across UTC midnight,
  dupes by band/mode/day, mode as logged (SSB/FM), submode, park to park,
  two-fer, moving parks, self-contact, refusals, full log, all-zero log;
  ADIF export fields, no dupe rows, round trip through
  `logbook::adif::Reader` and back into a log (same counts, same file),
  comma lists and bad references on reading, small buffers, the longest
  record; park file every park found and others not, read counts, walking
  in order, no header/CRLF/comments/reordered header columns, faults with
  line numbers, read errors, 300 random sorted lists against a linear
  scan, fuzzing of the ADIF reader/loader (20,000 cases) and the park file
  (3,000 files). Two mutations tried (byte order instead of park order; P2P
  rows ignored): both caught.
- `cargo test -p shackbox-ffi`: the header's numbers match the library;
  the abi guard includes `pota_if.rs` and `shackbox_pota.h`.
- `make test_pota` in `crates/shackbox-ffi/c`: all passed.
- `cargo test --workspace --release`: 2,043 passed, 0 failed, 31 ignored
  (324 test binaries).
- `cargo clippy --workspace --all-targets -- -D warnings`: clean.
- `cargo build -p shackbox-ffi --release --target armv7a-none-eabihf`:
  builds; sizes above read from it.
- `make test` in `crates/shackbox-ffi/c` (62 C test programs, `test_pota`
  among them): all passed. `OPEN705` pointed at this repository's
  `firmware/` (no upstream Open705 clone in the cloud container), which
  only `test_host`/`test_wspr`/`test_ft8` use for `modes.h`.
- `cargo fmt` on the new files.

## Not done

- Nothing in the firmware; nothing on a radio.
- SOTA: no SOTA fields, rules or spotting (spotting needs Bruce's approval
  and the SOTA team's; the page's C keeps SOTA's form and count).
- No network code: no spot reading or posting, no log upload.
- POTA's real park list format not seen; its download terms not found.
- The count's choice for park-to-park n-fers (one, not one per row) is our
  conservative reading; POTA's page does not say.
- ADIF 3.1.8 not read directly (3.1.6 and the packaged field list were).
- Prefix search while typing ("US-12" -> list) is only `park_from` +
  `park_next` from the nearest reference; no partial-key match.
