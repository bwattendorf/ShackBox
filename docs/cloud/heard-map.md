# heard-map: "who heard my call"

Branch `cloud/heard-map`. A query **planner** and answer **parsers** that
turn reception spots from two public sources into points for the map
(`crates/heardmap` + `crates/shackbox-ffi/src/heard_if.rs`,
`include/shackbox_heard.h`). Library only; **no network code** — the
firmware owns the socket, this crate only builds the query string and reads
the answer the firmware gives back.

## The two sources: published terms and rate limits

Terms were read on **2026-12-22**. They are summarised here in our own
words; the firmware must honour them, and anyone changing the queries
should re-read them.

### wspr.live (WSPR spots)

- **Query host:** `db1.wspr.live` (HTTPS :443; HTTP :80 also offered).
  ClickHouse HTTP interface. `GET /?query=<url-encoded SQL>`; the output
  format is the last word of the SQL (`... FORMAT JSONEachRow`). Read-only;
  **POST is not allowed.**
- **Table:** `wspr.rx`. Columns used: `time` (DateTime, UTC), `rx_sign`
  (receiver call), `rx_loc` (receiver Maidenhead grid), `snr` (Int8, dB),
  `band` (Int16 code), `frequency` (UInt64, Hz), `tx_sign` (the station
  that was heard). Our query selects
  `toUnixTimestamp(time) AS t, rx_sign, rx_loc, snr, band, frequency` and
  filters `tx_sign = '<our call>'`.
- **Rate limit** (site changelog, 29 Oct 2023, read at <https://wspr.live/>
  on 2026-12-22): *"A limit of 20 requests per minute has been introduced
  to the query interface,"* adding that *"Higher burst rates are still
  accepted."* The page also asks users to keep queries fast and says it may
  limit access if someone *"heavily degrades performance."*
- **Terms** (<https://wspr.live/>, read 2026-12-22): *"You are not allowed
  to use this service for any commercial or profit oriented use cases,"*
  results must be *"accessable free of charge for everyone,"* and there are
  *"no guarantees on correctness, availability or stability."* ShackBox is a
  free amateur-radio project, which fits the non-commercial condition.
- **Attribution:** the solar/geomagnetic side-data wspr.live hosts (SILSO,
  GFZ Potsdam) carries CC BY / CC BY-NC terms; we do not fetch or ship that
  data, only the spot rows, so no attribution file is needed here. If the
  CLOCK/propagation page ever pulls those series, credit them there.
- **Our spacing:** [`plan::WSPR_MIN_INTERVAL_S`] = 60 s. Well inside 20/min;
  it is a polite default, not the hard limit.

Source page: <https://wspr.live/> (database fields, query API and terms),
with a worked example at <https://wspr.live/python_example.html>.

### PSKReporter (FT8 and other reporting modes)

- **Query host:** `retrieve.pskreporter.info`, `GET /query?...`. The main
  selector for "who heard me" is `senderCallsign=<our call>`. Other params
  we use: `flowStartSeconds=-<seconds>` (look-back, the interface caps it at
  24 h), `rronly=1` (reception reports only), `rptlimit=<n>`, and
  `appcontact=<e-mail or id>` (the site asks heavy users to supply one so
  the author can reach them).
- **Answer:** XML, `<receptionReports>` with `<receptionReport .../>`
  elements. Attributes read: `receiverCallsign`, `receiverLocator` (grid),
  `senderCallsign`, `frequency` (Hz), `flowStartSeconds` (unix seconds),
  `mode`, `sNR`. Attribute order is not assumed and missing ones are
  tolerated.
- **Rate limit** (<https://pskreporter.info/pskdev.html>, read 2026-12-22):
  the page asks that the same data be retrieved **no more than once every
  five minutes**, and suggests querying five minutes after a "de call call"
  transmission, but only if more than five minutes have passed since the
  last retrieval, so all receivers have reported first. The author reserves
  the right to block or rate-limit anyone placing a significant load, and
  may later require frequent users to enable compression and to stop
  repeatedly requesting the same data. No numeric cap beyond the five
  minutes is published.
- **Terms:** the page is a developer note rather than a formal licence; it
  states the five-minute request, asks for `appcontact=`, and notes the
  `/query` URL points to the latest API version. There is no sign-up and no
  stated fee.
- **Our spacing:** [`plan::PSK_MIN_INTERVAL_S`] = 300 s, enforced by the
  planner. **This is the hard floor the firmware must respect: at most one
  PSKReporter query every five minutes.**

Source page: <https://pskreporter.info/pskdev.html>.

Both sources (the wspr.live query interface and the PSKReporter retrieve
interface) and the hand-written sample answers the parsers are tested
against are also listed in `docs/PROVENANCE.md`, as the repo rules require
for every external format and fixture.

Unclear / to confirm on a radio: the exact set of attributes a live
PSKReporter answer carries (the dev page's sample omits `mode` and `sNR`,
but live answers for reception reports include them); the parser treats
both as optional, so a missing one just leaves that field unset.

## What was built

`crates/heardmap` (`no_std`, no allocation, `#![forbid(unsafe_code)]`,
floats only inside the great-circle maths, none across the C ABI):

- `callsign` — accepts only a plain callsign (`A-Z`, `0-9`, `/`, 3..=12,
  at least one letter and one digit), upper-cased. This is what keeps the
  query to our own call and makes SQL injection into the wspr.live `WHERE`
  impossible.
- `grid` — Maidenhead locator (2/4/6/8 characters) to a position in
  microdegrees (cell centre).
- `geo` — great-circle distance (metres) and initial bearing (degrees) via
  haversine, output as integers.
- `query` — builds the request target for each source into a caller-lent
  buffer (`wspr_live`, `pskreporter`), URL-encoded, with `WSPR_HOST` /
  `PSK_HOST` constants.
- `plan` — the `Planner` (per-source last-query time, `due`/`wait_s`), with
  `PSK_MIN_INTERVAL_S = 300` and `WSPR_MIN_INTERVAL_S = 60`.
- `jsonrow` — a bounded reader for one flat `JSONEachRow` object (never
  nests, never loops).
- `wspr` / `psk` — parse each source's answer into caller-lent `Spot`s
  via a `Collector` that places newest-first, drops anything older than a
  settable age, drops spots with an unusable grid, and when the buffer is
  full keeps the newer spots.
- `spot` — the `Spot` record (`#[repr(C)]`, integers only, 64 bytes) and
  the `Collector`.

C interface `sbx_heard_*` (`shackbox_heard.h`): `sbx_heard_wspr_query`,
`sbx_heard_psk_query`, `sbx_heard_wspr_host`/`sbx_heard_psk_host`,
`sbx_heard_psk_min_interval_s`/`sbx_heard_wspr_min_interval_s`,
`sbx_heard_due`/`sbx_heard_wait_s`, `sbx_heard_parse_wspr`/
`sbx_heard_parse_psk`, and the `sbx_heard_spot` struct.

## What was tested (and what was not)

All sample answers are **hand-written** (made-up spots; our own call
W1BAW is allowed per CLAUDE.md; grids and receiver calls are invented).
Nothing was ever sent to either server.

Ran and passed on 2026-12-22:

- `cargo test -p heardmap --release`: 28 unit + 4 fuzz + 3 query-callsign,
  0 failed. Covers grid→point at 4 and 6 chars; distance/bearing against
  independently computed pairs (Boston–New York, London–Paris ~148°,
  antipode); newest-first ordering; age-out; the 5-minute PSKReporter limit
  in the planner; malformed/short/truncated answers handled without panic;
  a fuzz of both parsers (40,000 random + 40,000 structured buffers, plus
  every single-byte change and every truncation of both samples) with no
  panic and no runaway; and that the query never contains any call but ours
  (and is upper-cased).
- `cargo clippy -p heardmap --all-targets --release -- -D warnings`: clean.
- `cargo clippy -p shackbox-ffi --release --lib -- -D warnings`: clean.
- `cargo test -p shackbox-ffi --release abi_guard`: pass (no float in the C
  signatures; `shackbox_heard.h` is in the guard's header list).
- `armv7a-none-eabihf`: `cargo build -p heardmap` and
  `cargo build -p shackbox-ffi` both build. **heardmap adds 0 bytes of
  static RAM** (`.data`/`.bss` totals 0 in its objects): all state is
  caller-lent or on the stack. One `sbx_heard_spot` is 64 bytes, so a
  caller lending room for N spots pays 64·N bytes from its own buffer, plus
  whatever it lends for the query string.
- C test `crates/shackbox-ffi/c/test_heard.c` (`make -C
  crates/shackbox-ffi/c test_heard`): builds `-Wall -Wextra -Werror` and
  passes (query shapes, bad-call/range/buffer errors, the 5-minute pacing,
  parsing both samples newest-first, age-out, and garbage/NULL handled
  without a crash).

NOT run / not done:

- The full `cargo test --workspace --release` and the whole C `make test`
  suite were not run here (the workspace is large and has two pre-existing
  unrelated failures noted in CLAUDE.md); only the crates this branch
  touches were tested.
- Never run against a live wspr.live or PSKReporter server; no real answer
  was parsed, so the exact live field set (especially PSKReporter `mode`/
  `sNR`) is unconfirmed.
- No firmware page: nothing reads these spots onto the LVGL map or draws
  them yet, and nothing opens a socket. The firmware still needs to: open
  HTTPS to the host, send `GET <target>` with `User-Agent: ShackBox` (and
  for PSKReporter an `appcontact`), feed the body to the matching
  `sbx_heard_parse_*`, honour `sbx_heard_due` per source, and plot the
  returned spots (the radar/map code already draws points from lat/lon).
- No site/workbench entry and no CLAUDE.md change (this branch does not
  touch `site/` or `CLAUDE.md`; the laptop adds those at merge).

## cloud-rest (2026-12-24)

Heard Map's settings byte is 873 (OFF by default, 0x5A ON); sharc-rx uses
864..869, so there is no clash. The firmware builds with it. The HTTPS
fetch on the radio is still not wired.
