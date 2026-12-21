# cloud/fd-rate: Field Day rate meter and log download (library and page)

Built by a cloud session on 2026-12-20 with no radio, on master 3a8156b.
PC-tested only. Not merged; the local session reviews and merges and adds
the firmware endpoint. Task (Bruce, 2026-12-20): extend `crates/fdnet`
and `web/fieldday.*` with (1) a rate meter (QSOs in the last 10 and 60
minutes, per station and overall, in the feed) and (2) Cabrillo and ADIF
download from the web page.

## What was built

1. Rate meter (`crates/fdnet/src/feed.rs`)
   - The feed's `score` and every station carry `rate10` and `rate60`:
     counting contacts (not dupes, not struck out) made in the 600 and 3600
     seconds before the feed's `utc` (the "now" the caller passes in the
     header). A contact time up to `RATE_SKEW` (60 s) after now counts as
     now (another radio's clock a little ahead); further ahead it counts
     nowhere. The subtraction never wraps.
   - `sums_at(log, now)` (rates included), `rate_age`, `rate_in`,
     `RATE_WINDOWS`, `RATE_SKEW`; `sums(log)` unchanged (rates 0).
   - Size guarantees kept: HEAD_MAX (8192) and CALL_MAX (611) unchanged;
     the widest head grows by at most 17 x 2 numbers.
2. Log for download
   - `crates/fdnet/src/export.rs`: `log_json(log, header, from, out)`, the
     second endpoint `/fieldday/log.json?from=N`: club, claimed total
     (first page only), entries held, then each live contact
     `[node, seq, time, kHz, "CW"|"PH"|"DG", call, class, section,
     counts]` from entry `from` on, never half a contact, `next` for the
     following page. `LOG_HEAD_MAX` 320, `QSO_MAX` 75 bytes; whole JSON or 0.
     `write_cabrillo` (ARRL-FD through `contest::cabrillo`) and
     `write_adif` (`logbook::adif`) write the same log as files; they are
     the reference for the page's builders (golden files).
   - `crates/shackbox-ffi`: `sbx_fdnet_log_json` and `sbx_fdnet_log_json_in`
     on the feed's `struct sbx_fdnet_feed_in`; `SBX_FDNET_LOG_HEAD_MAX`,
     `SBX_FDNET_LOG_QSO_MAX` (checked equal to the library's). Integers and
     pointers only (no float across the C interface; the header was
     already in `abi_guard`).
   - `web/fieldday.js`, `.html`, `.css`: the board shows "Last 10 min" and
     "Last hour" tiles, the station table "10 min" and "Hour" columns
     (older feeds without the fields: no tiles, "--"). A "Download the log"
     card fetches every page of `/fieldday/log.json` (`?log=` overrides),
     checks each page (format, order, fields, band) and builds the
     Cabrillo (`<CALL>-fieldday.log`) and ADIF (`<CALL>-fieldday.adi`)
     files in the browser. Pure parts: `parseLogPage`, `newLog`,
     `addLogPage`, `dateTime`, `bandOf`, `cabrillo`, `adif`, `fileBase`.
   - Endpoint doc for the firmware: `docs/FIELDDAY_ENDPOINTS.md` (URL,
     query, JSON shape, limits, cost, the HTTP answer for each return
     value).

## Tests that ran (all in this container, Linux)

- `cargo test --workspace --release --no-fail-fast`: 319 test binaries,
  2009 passed, 0 failed, 31 ignored.
  - `crates/fdnet/tests/feed.rs` (3 new): windows by relation (9 min ago
    in both, 11 min in 60 only, 61 min in neither, exactly 600 / 3600 s
    outside, a dupe and a struck-out contact not counted, 60 s ahead in
    both, 61 s ahead in neither); per-station rates add up to the overall;
    a clock near 0 against times near u32::MAX and the reverse never
    wrap or panic; 20 random logs x 20 clocks (0, u32::MAX, random, near
    the contacts) against a count made straight from each counting
    contact once (so nothing counts twice), 10 min within 60 min within
    contacts; the widest head (16 nodes, every band and mode, every
    bonus) with every rate number widened to 10 digits still under
    HEAD_MAX - 64. The documented example (fixture) rewritten with the new
    fields.
  - `crates/fdnet/tests/export.rs` (4): the example log (two stations,
    every mode group, HF and VHF/UHF, a dupe, a struck-out contact, both
    sides of midnight UTC; made-up calls) paged at a 260-byte buffer (9
    pages) against a list worked out straight from the entries, and the
    pages, Cabrillo and ADIF against the golden files
    `web/test/fieldday_log_pages.txt`, `fieldday.cbr`, `fieldday.adi`;
    the ADIF read back with `logbook::adif::Reader`; every buffer size
    from 0 to full gives whole JSON or nothing, never fewer contacts in a
    bigger buffer, and the joined pages are the same log; the widest head
    and contact within LOG_HEAD_MAX / QSO_MAX; dates against a
    day-by-day count for every year 1970-2105 (New Year, the last day of
    February, 1 March) and fixed points (leap day 2000, u32::MAX).
  - `shackbox-ffi` lib: the log pages through the C calls on lent memory
    (struck-out contact left out, dupe marked 0, total, smallest buffer,
    -2 / -4 / 0 / bad work); header sizes equal the library's; the feed
    test now expects the rate fields.
- `node web/test/fieldday.test.js`: ok. New: rates read and add up, the
  tiles and the station row cells, an older feed without rates; the log
  pages joined from the golden pages and the Cabrillo and ADIF built in
  JS equal the Rust golden files byte for byte (also from a single page);
  out-of-order, first-page-not-0 and no-progress pages refused; 13 kinds
  of bad page refused; dates; no station call. The existing station-row
  check now expects the two new columns.
- Headless Chromium (Playwright) against a scratch node server serving the
  fixtures (not committed): the page at 360 x 1400 and 1280 x 1000, no
  script errors, no horizontal page scroll; both download buttons give
  files byte-identical to the golden `.cbr` and `.adi`.
- `cargo clippy --workspace --all-targets --release -- -D warnings`: clean.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:
  builds.
- `make test` in `crates/shackbox-ffi/c` (with a fresh Open705 clone):
  all pass, including `test_fdnet` and `test_fdfeed` (new checks: the
  log page on lent memory, the smallest buffer, too small, bad work).

## RAM and code (ARM, measured from the library's symbols)

- No new static RAM; the log stays in the caller's lent memory (42159 B,
  unchanged). Stack: `log_json` and the writers use only small locals
  (under 100 bytes of arrays); no buffers on the stack.
- Code (llvm-nm sizes): `log_json` 868 B, `live_at` 292, `claimed_score`
  68, the two C entry points 96 and 100, `sums_inner` 1000 (was `sums`),
  `rate_in`/`rate_age` about 190 with helpers. `write_cabrillo` and
  `write_adif` are not called from the C interface, so the firmware
  link drops them.

## What the firmware still needs

1. Route `GET /fieldday/log.json[?from=N]` next to the feed:
   `sbx_fdnet_log_json_in(work, &in, from, buf, cap)` with the same
   `sbx_fdnet_feed_in` as the feed; answers per the table in
   docs/FIELDDAY_ENDPOINTS.md (`from` parsed in the firmware, 400 on
   anything but a whole number). A 4 kB buffer is plenty (415 bytes is the
   minimum that always works).
2. Serve the updated `web/fieldday.html`, `.js`, `.css`.
3. Nothing else for the rate meter: it comes in the feed from the same
   call, at the `utc` the firmware already passes (keep the radio clock
   right; GPS time).
4. On the radio: time both endpoints with a full log (the first log page
   and the feed are each about n^2 / 2 comparisons), and check a download
   in a phone browser.

## Not done / not tested

- Never run on a radio or against a live feed; no real phone browser (only
  headless Chromium).
- The log keeps only the mode group: phone is written SSB (FM contacts
  too), digital DATA. DATA is likely not an ADIF mode enumeration value
  (not checked against the ADIF spec text), so a logging program may flag
  it. Carrying the real mode needs a wire format change (`fdnet::wire`).
- Cabrillo header: CONTEST, CALLSIGN, LOCATION, CATEGORY-POWER,
  CLAIMED-SCORE, CREATED-BY only. ARRL's Field Day Cabrillo category
  lines (operator, station, transmitter) were not checked against ARRL's
  current Field Day submission instructions and are left out; the class
  is in every QSO line's exchange. No transmitter number on QSO lines.
- Contacts' class and section come from the log as entered; no section
  list check.
- The export commit's message gives QSO_MAX as 89; the real value is 75
  (correct in the code, header and docs; noted in the next commit).
