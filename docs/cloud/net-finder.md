# cloud/net-finder: net list, net calendar and reminders (library)

Built by a cloud session on 2026-12-21 (scheduled task) with no radio, for
the Ideas list item "Net finder and net calendar" (low priority). Library
and C interface only: no firmware, no site, no network code. PC-tested
only. Not merged into master; Bruce's local session reviews and merges.

Every net, call and frequency in the code, tests and docs is MADE UP. No
real net directory (ARRL, NetLogger, NetFinder, section lists, RAC) was
read, downloaded or used: their terms are still unread.

## What was built

- `crates/netfinder` (no_std, no allocation, no floating point; depends
  only on `crates/tz`):
  - `Net`: name, frequency (Hz), mode (15 kinds), repeater offset, CTCSS
    tone, schedule (`Repeat::Daily`, `Weekly(day mask)`, `Monthly { weeks,
    weekday }` with 1st..5th and last, several weeks at once: "1st & 3rd
    Wed"), start time and length, time zone (`TzSel::Utc`, `Fixed(minutes)`,
    `Named(id)`, `Radio` = the radio's own local time, given to each
    query so it follows the RV), net control, notes, follow, reminder
    minutes. Texts are fixed arrays of printable ASCII.
  - `Book<N>`: up to N nets; add (folds the same name + frequency), add
    new, put (edit), remove; `init_at` builds it in place.
  - `zones`: 18 named zones (US/Canada, EU, south-east Australia, NZ and
    no-DST places, by region/city name and short names like ET, PT) on
    top of `tz`'s built-in daylight-saving rules; local wall-clock time to
    UTC with the change-over hours defined (repeated hour: the first;
    skipped hour: read as standard time).
  - `sched`: next start at or after a time, the meeting on at a time,
    `Book::on_now`, `Book::upcoming` (next N meetings of all or only
    followed nets, merged in time order), `Book::events` (reminder and
    "starts now" events of followed nets due between the last poll and
    now) and `Book::next_event_at` (when to wake next).
  - `csv`: a streaming RFC 4180 reader fed in pieces of any size (one
    512-byte record buffer), header columns by name in any order with
    aliases, unknown columns ignored, BOM skipped, empty spreadsheet rows
    skipped, bad rows skipped and reported by line number with a reason
    (8 kept, all counted), a header lacking a required column stops the
    import with one error; export (header + one row at a time) that reads
    back to the same list.
- `crates/shackbox-ffi/src/net_if.rs` + `include/shackbox_netfinder.h`
  (`sbx_net_*`): the list in caller-lent memory (`sbx_net_work_size`
  ~10 kB, `_init`, `_done`, through the existing `work.rs` tag scheme),
  radio zone, import begin/feed/end/stats/error, count/get/put/remove,
  export header/row (`SBX_NET_ROW_MAX` = 352 always fits a row), next
  start, on now, upcoming, events, next event, zone find/name/count.
  Integers, `int64_t` times and pointers only; added to the `abi_guard`
  test (sources and header).
- `crates/shackbox-ffi/c/test_netfinder.c` and its Makefile rule.
- `docs/NETS.md`: the CSV columns and formats.

## What was tested (all on the PC, this branch)

- `cargo test -p netfinder --release`: 41 tests. Among them:
  - a "publish to web as CSV" style sample (header, quoted fields with
    commas, doubled quotes, a line break inside a quoted cell, CRLF, an
    extra column, empty rows at the end), with made-up nets only;
  - the same file fed 1, 2, 3, 7 and 64 bytes at a time gives the same list;
  - bad rows (no name, bad frequency/days/time/zone/mode/tone, too long,
    too many cells, list full, unterminated quote, header missing a
    column) skipped with the right line numbers, errors counted past 8;
  - export reads back to the same list and re-exports to the same bytes;
  - DST change-over weeks: US (2027-03-14, 2027-11-07), EU (2027-03-28),
    Sydney (2027-04-04); nets inside the repeated and skipped hours;
    a daily 21:15 net in every named zone keeps its wall-clock time every
    day of 2026-2028;
  - midnight wrap (a 23:30 UTC 90-minute net is on at 00:30), local
    evening nets that are the next day in UTC, the radio's own zone;
  - monthly 2nd/4th, last, fifth (months without one skipped), leap
    February; every possible monthly and weekly rule meets within the
    search horizon;
  - reminders and starts polled once a minute come exactly once each;
  - 3000 random nets: next start and on-now agree; upcoming is sorted and
    contains each net's first meeting;
  - CSV fuzz: 3000 rounds of random bytes and mutated/truncated samples
    in random piece sizes: no panic, no endless loop, every net that gets
    in is valid, schedules, exports and reads back the same.
- `net_if` unit tests (through the C functions, unaligned lent memory,
  struct round trip and refusals, longest possible row under
  `SBX_NET_ROW_MAX`) and `abi_guard`.
- `test_netfinder.c` (C11, -Wall -Wextra -Werror) against the release
  static library.
- The full checks before pushing: see the end of this file.

## What was NOT done or tested

- Nothing on a radio, no ARM timing or RAM measured (the list is about
  10 kB lent; a schedule query walks at most 400 days per net).
- No NETS page, no JOIN key, no pop-up, no SD card file code
  (`\SHACKBOX\CONFIG\NETS.CSV` is only a suggestion), no web page editor:
  firmware work for the laptop.
- No download of any net list, no custom source URL subscription, no
  "source" and "last updated" per net (the library has no network code;
  the URL list and fetcher belong in the firmware once the directories'
  terms are read and Bruce decides). No iCal.
- Time zones are only those whose DST rule `tz` has built in; others
  must be written in UTC or as a fixed offset. DST dates are the current
  rules (no history).
- Events: at most one reminder and one start per net per poll, so a poll
  gap longer than a day can miss meetings; `prev` must start at the
  power-up time (older meetings would be reported otherwise).
- Joining a net only tunes; nothing here keys or can key the radio.

## Checks run before pushing (2026-12-21, this branch on master 2e501b6)

- `cargo test --workspace --release`: 322 test binaries, 2055 passed,
  0 failed, 31 ignored (the existing real-audio tests).
- `cargo clippy --workspace --release --all-targets -- -D warnings`: clean.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:
  builds.
- `make -C crates/shackbox-ffi/c OPEN705=<Open705 clone> test`: every C
  test passes, `test_netfinder` included.
- `rustfmt` applied to the new files only (master's existing crates are
  not rustfmt-clean, so `cargo fmt --check` on the workspace was not used).
