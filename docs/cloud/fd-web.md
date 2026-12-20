# cloud/fd-web: Field Day web page and its feed (library and browser side)

Built by a cloud session on 2026-12-20 with no radio. PC-tested only.
Not merged into master; the local session reviews and merges, and adds
the firmware endpoint. Item: the Ideas list's "Field Day" ("a running
points and bonus-points tally everyone can see (also on the web page)"),
on top of `crates/fdnet` (cloud/fd-net, merged) and
`contest::fieldday` (power multiplier, bonuses).

## The feed

`GET /fieldday/feed.json` (the path is the page's default; `?feed=`
changes it), written by `fdnet::feed::feed_json` /
`sbx_fdnet_feed_json`. One line of JSON, no whitespace; whitespace added
here. The whole example is `web/test/fieldday_feed.json`.

```text
{"v":1,"utc":1797600000,"me":1,
 "club":{"power_mw":100000,"natural":false,"call":"N0CALL","class":"3A","section":"CT"},
 "score":{"contacts":5,"dupes":1,"voided":1,"points":9,"mult":2,"bonus":200,"total":218,
          "cw":3,"ph":1,"dg":1,"entries":8,"refused":0,"last_qso":1797599400},
 "stations":[{"node":1,"me":true,"entries":5,"contacts":2,"dupes":1,"voided":1,"points":3,"last_qso":1797598000},
             {"node":2,"entries":3,"contacts":3,"dupes":0,"voided":0,"points":6,"last_qso":1797599400,"heard":1797599990},
             {"node":4,"entries":0,"contacts":0,"dupes":0,"voided":0,"points":0,"heard":1797599000}],
 "grid":[{"band":"40m","cw":2,"ph":1,"dg":0,"dupes":0},{"band":"20m","cw":1,"ph":0,"dg":1,"dupes":1}],
 "bonus":[{"kind":1,"name":"Media publicity","count":0,"points":100},
          {"kind":5,"name":"Formal messages handled","count":12,"points":100},
          {"kind":18,"name":"Site responsibilities","count":0,"points":0}],
 "worked":{"from":0,"calls":[["K1ABC","40m PH","20m CW"],["K3ABC","40m CW"],["K2XYZ","40m CW","20m DG"]]}}
```

- `v` format version (1). `utc` when the feed was made (the radio's
  clock, seconds since 1970). `me` this radio's node number.
- `club`: the Field Day setup of the radio serving the page: highest power
  in mW, `natural` (neither mains nor generator), and `call`, `class`
  (e.g. "3A", from transmitters and class letter) and `section`, each
  left out when empty or not letters, digits and `/` (upper-cased).
- `score`, over the whole shared log as this radio holds it: counting
  `contacts`, `dupes`, struck-out (`voided`) contacts, contact `points`
  (phone 1, CW and digital 2) before the power multiplier `mult` (1, 2 or
  5), `bonus` points (caps and classes applied), `total` = points x mult +
  bonus; counting contacts by mode `cw`, `ph`, `dg`; `entries` held
  (contacts and voids), `refused` (lost to a full log: the page shows a
  warning); `last_qso` the latest contact time (left out when none).
- `stations`: each node in the log, in the order this radio first had
  its entries, then nodes only heard (no entries yet), 16 at most. `me`
  only on this radio. `entries` held of that node, its counting
  `contacts`, `dupes`, `voided`, `points`; `last_qso` its latest
  contact; `heard` when a message from it last arrived (given by the
  firmware); each left out when unknown.
- `grid`: each band with any contact entry, in frequency order (names
  `2190m` .. `23cm`), counting contacts by mode and the band's dupes.
- `bonus`: each bonus kind claimed at this radio (kind numbers as
  `sbx_fd_bonus`, the last claim of a kind), the count given, and its
  points for the class (0: the class may not claim it).
- `worked`: the dupe sheet, a page at a time: each call with the band and
  mode slots it has live (not struck out) contacts in, modes `CW`, `PH`,
  `DG`, slots in band order. A call is listed at the entry where its
  first live contact is (arrival order, 0-based); the page holds the
  calls from entry `from` on, and `next` is the entry to ask from for the
  next page (`?from=N` added to the URL), left out on the last page. A
  page always ends on a whole call.

Sizes: everything above `worked` always fits in `SBX_FDNET_FEED_HEAD_MAX`
(8192) bytes (every number at its widest, 16 stations, all 18 bands, all
19 bonus kinds; a real one is about 1-2 kB); one call is at most
`SBX_FDNET_FEED_CALL_MAX` (611) bytes. A buffer of at least
HEAD_MAX + CALL_MAX always carries the board and at least one call;
the feed is whole JSON or nothing (0) at any size. The example is 989
bytes. No escaping is needed (strings are letters, digits, `/`, `.`,
`-` and spaces), but the page escapes everything anyway.

## What was built

- `crates/fdnet/src/feed.rs` (no_std, no allocation; uses
  `contest::fieldday`): `feed_json(log, header, from, out)`, `sums(log)`
  (the same numbers as `Log::tally`, plus by node and by band and mode),
  `BANDS`, `BONUS_NAMES`, `HEAD_MAX`, `CALL_MAX`. Writes straight into the
  caller's buffer (no big stack buffers). Cost: one pass over the log
  with the dupe rule (about n^2 / 2 comparisons, as `tally`) and the dupe
  sheet about the same again; not measured on the ARM.
- `crates/fdnet/src/wire.rs`: `sender(msg)` / `Msg::sender()`, the
  sender of a good message, for the `heard` times.
- `crates/shackbox-ffi`: in `src/fdnet_if.rs` and
  `include/shackbox_fdnet.h`: `struct sbx_fdnet_feed_in` (utc, call,
  transmitters, class letter, section, max mW, natural, bonus claims
  array, heard array), `sbx_fdnet_feed_json` (static log),
  `sbx_fdnet_feed_json_in` (log in lent memory), `sbx_fdnet_sender`;
  `SBX_FDNET_FEED_HEAD_MAX`, `SBX_FDNET_FEED_CALL_MAX`. Integers and
  pointers only (header already in `abi_guard`). New C test
  `c/test_fdfeed.c` in the Makefile.
- `web/fieldday.html`, `web/fieldday.js`, `web/fieldday.css`: the page.
  Polls the feed (`?feed=` URL, `?every=` seconds, default 10), follows
  `next` (at most 64 pages a poll) and shows the result only when every
  page came; a failed or bad poll keeps the last good one and says so.
  Score board (score, QSO points x multiplier, bonus, contacts, CW /
  phone / digital, dupes; a warning if entries were lost to a full log),
  dupe check (call, band, mode; says DUPE or new, lists the slots worked,
  partial matches from two letters; band and mode remembered in local
  storage), stations (QSOs, points, dupes, last QSO, heard N ago, amber
  when not heard for 2 minutes), band x mode grid with totals, bonus
  list. One column on a phone, two or three wider. Pure parts in
  `fieldday.js` (UMD like `hamclock.js`).
- `docs/PROVENANCE.md`: rows for the bonus display names and the
  fixture. The Field Day rules were not fetched again: the bonus names
  are our own short labels for the 19 items `contest::fieldday` already
  takes from the 2026 rules (read 2026-12-17, cited in its row).

## Tests that ran

On this branch (master ebf8f9019 plus these commits), Windows host
unless said:

- `cargo test -p fdnet --release`: 24 passed, 0 failed (feed unit test
  1, `tests/feed.rs` 8, `tests/inplace.rs` 1, `tests/net.rs` 8 with the
  new sender test, `tests/restart.rs` 6).
  `tests/feed.rs`: the documented example byte for byte against
  `web/test/fieldday_feed.json` (rewritten with `FD_FEED_WRITE=1`),
  every field checked by an independent strict JSON parser; `sums`
  against `Log::tally` on 39 random logs (5 nodes, voids, 20-500
  entries) and per node / band / mode adding up to the totals; the dupe
  sheet over pages against one worked out independently (3 random logs
  of 400 entries, buffer sizes from the board alone up to +3000 bytes in
  steps of 37; each that fits a call gives the same sheet); every buffer
  size 0..full gives whole JSON or nothing and never fewer calls in a
  bigger buffer; the widest head (16 nodes, 18 bands x 3 modes, 19
  bonuses, u32::MAX everywhere) under HEAD_MAX and one widest call under
  CALL_MAX; bad call / section / transmitters left out; multiplier 5 / 1
  and the emergency-power cap; an empty log.
- `cargo test -p shackbox-ffi --release -j1 --lib fdnet`: 3 passed, 0
  failed (the header-size test first failed on this Windows checkout,
  which has CR LF endings: it now compares line by line). The tests: the
  feed through the C calls on lent memory: numbers, the last claim and
  heard time win, node 0 and unknown kinds left out, -2 / -4 / 0 /
  SBX_FDNET_BAD_WORK; the sender; the header's sizes equal the
  library's).
- `node web/test/fieldday.test.js`: ok (the Rust-written example read,
  its parts adding up to the score; 11 kinds of bad feed refused; pages
  joined, a page that makes no progress refused; page URLs; the dupe
  check (dupe, new band, other mode, struck-out call not listed, partial
  matches); the HTML's cells for the board, stations (times and "ago"),
  grid with totals, bonus list; feed text escaped).
- Headless Chrome screenshots against the fixture served by a scratch
  node server (not committed): the page in a 360-pixel-wide frame (the
  bonus names wrap; a first try showed the points column cut off, fixed)
  and at 1280x900.
- In WSL (gcc, the library built there with `cargo build --release -p
  shackbox-ffi`): `make test_fdnet test_fdfeed`, both pass
  (`test_fdfeed: ok (feed 696 bytes, board 743)`). The first run failed
  in the test itself (it took the board-alone size from a page that
  still held a call); fixed in the test before committing. The rest of
  the C suite was not run (it needs an Open705 clone for `test_host`;
  nothing else in it changed).
- `cargo clippy -p shackbox-ffi -p fdnet --all-targets`: no warnings.
- NOT run: the full workspace test, workspace clippy and the ARM build
  (`--target armv7a-none-eabihf`). A full run was started and stopped
  when the laptop ran out of memory (the coordinator asked for
  per-crate runs with -j1 only); the merge step runs the full suite. The
  change adds one dependency edge (fdnet -> contest, both no_std and in
  the ARM library already), so the ARM build is expected to be unchanged
  but was not checked.

## What the firmware must do (not built here)

1. Serve `GET /fieldday/feed.json[?from=N]` on the radio's web server,
   and the page (`web/fieldday.html`, `.js`, `.css`, gzipped like the
   other pages) at `/fieldday/`. Answer with
   `sbx_fdnet_feed_json_in(work, &in, from, buf, cap)` (or the static
   `sbx_fdnet_feed_json`) into a buffer of at least
   `SBX_FDNET_FEED_HEAD_MAX + SBX_FDNET_FEED_CALL_MAX` bytes (8.6 kB;
   more means fewer pages); a 0 means the buffer is too small, a
   negative value is a bad setup: answer 500. `Content-Type:
   application/json`, `Cache-Control: no-store`.
2. Fill `struct sbx_fdnet_feed_in` from what the Field Day page already
   holds: `utc` from the radio clock, the station call (SET > My
   Station), transmitters / class / section / max power / natural as
   given to `sbx_fd_set`, the bonus claims as given to `sbx_fd_bonus`
   (kind, count), and the heard list.
3. Heard times: on every datagram passed to `sbx_fdnet_receive`, call
   `sbx_fdnet_sender(msg, len)` and, if it is 1..255, store the time
   for that node (16 slots, the oldest replaced).
4. Cost: building the feed is about n^2 comparisons for n entries (2000
   entries took ~4 ms for `tally` on the PC); do it in the web task, not
   the radio or audio tasks, and not more than once a second (cache the
   last answer for a second; the page polls every 10 s by default).
5. The page is read-only: nothing on it logs, voids or claims, and
   nothing there can key the radio.

## Not done / not tested

- No firmware endpoint (the laptop adds it); never run against a radio;
  the feed's time and size on the ARM are unmeasured.
- Bonus claims are this radio's only: the network messages carry
  contacts and voids, not bonuses, so other radios' claims are not on
  the board (the page shows what was entered at the radio serving it).
  Sharing them would need a new message type in `fdnet::wire`.
- Station names: nodes show as numbers; there is no operator or
  station label in the network messages.
- The page was not tried on a real phone or with a live, changing feed
  (only the static fixture); headless screenshots only.
- No rate, rate graph or per-operator breakdown; no Cabrillo or ADIF
  download from the page.
- The dupe check uses the last poll (up to `every` seconds old); the
  radio's own `sbx_fdnet_is_dupe` stays the authority when logging.
