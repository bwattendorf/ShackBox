# cloud/qsl-match: matching LoTW / QRZ confirmation downloads to the log

Cloud session, no radio; everything below ran on a PC. Branch
`cloud/qsl-match`, based on `cloud/awards` (so the award-progress and sync
types are present). **Not merged: Bruce merges.** Nothing here keys a
radio, touches the network, or holds a credential. The operator downloads
the confirmation export themselves (from LoTW's or QRZ's website); this
code only reads the file.

## What this pass adds

The `cloud/awards` branch already read confirmation downloads
(`crates/awards/src/sync/confirm.rs` and `.../lotw.rs`), matched by call,
band, mode family and a 30-minute window, and the tracker
(`crates/awards/src/tracker.rs`) already kept worked and confirmed counts
apart. This pass closes two gaps the task called out and documents the
rules:

1. **SAT_NAME is now part of the match** (`sync::lotw::matches` /
   `sync::lotw::sat_ok`, shared by the LoTW and the QRZ/ADIF path).
   A satellite contact (`PROP_MODE` SAT, or a non-empty `SAT_NAME`) is
   matched only to a contact through the **same named satellite**
   (`SAT_NAME`, case-insensitive). A satellite confirmation never confirms
   a terrestrial contact, nor the other way round, and one bird is never
   taken for another. A satellite contact with no `SAT_NAME` on both sides
   is not matched (which bird is unknown, so a wrong one is not confirmed).
   Terrestrial contacts (neither side a satellite) are unaffected.
   Before this, a satellite confirmation could confirm the nearest same
   call/band/mode contact, which might be a different satellite or a
   terrestrial QSO.

2. **Confirmations that matched nothing are reported, not just counted.**
   `sync::confirm::apply_report` and `sync::lotw::apply_report` take a
   callback called once with each confirmation that matched no contact of
   the log, so the caller can list them ("3 confirmations matched
   nothing: ..."). The existing `apply` functions are thin wrappers (a
   no-op callback), so their behaviour and the existing tests are
   unchanged.

The C interface now carries the satellite fields so the firmware's own
matcher applies the rule: `sbx_lotw_qsl` gained `prop[8]` and `sat[16]`,
and `sbx_logsync_lotw_match` gained a `sat` argument (the log contact's
`SAT_NAME`; null/empty for a terrestrial contact). **This changes the
`sbx_lotw_qsl` struct layout and the `sbx_logsync_lotw_match` signature in
`include/shackbox_logsync.h`** — any firmware caller needs the new
argument (pass null for a terrestrial contact).

## The two kinds of confirmation download

Both are ADIF; the same reader (`crates/awards/src/adif.rs`) reads both.
What differs is how a confirmation is spelled:

- **A LoTW report** (`lotwreport.adi`, with `qso_qsl=yes&qso_qsldetail=yes`):
  `QSL_RCVD` Y means LoTW itself confirmed the contact. Read it with
  `sync::lotw::apply` / `apply_report`, which marks the match `QSL_LOTW`
  and fills empty `DXCC`/`CQZ`/`ITUZ`/`STATE`/`IOTA`/`CONT`/`GRIDSQUARE`
  from the detail fields. The header's `APP_LoTW_LASTQSL` is returned so
  the next query can ask only for newer confirmations. A login-error HTML
  page (no `<EOH>`) is refused with `LotwError::NotAReport`.

- **A QRZ Logbook export** (or Club Log, or any logger's ADIF): a QRZ
  "confirmed" download carries `QSL_RCVD` (a QRZ card), `LOTW_QSL_RCVD` and
  `EQSL_QSL_RCVD`. Read it with `sync::confirm::apply` / `apply_report`,
  passing the kinds the operator trusts from that source (for a QRZ
  download, `QSL_CARD | QSL_LOTW | QSL_EQSL`). Only those bits are taken;
  bits are added to the log contact, never removed; empty detail fields
  are filled.

## The match rule, exactly

A confirmation `c` matches a log contact `l` when all hold:

- `c.CALL == l.CALL` (upper case).
- `c.BAND == l.BAND` (case-insensitive; the ADIF band name).
- mode family equal: `logbook::mode_group(c.MODE) == mode_group(l.MODE)`,
  so FT8 and FT4 (both data) match, but SSB (phone) does not match CW.
- within the window: `|minutes(c) - minutes(l)| <= 30`
  (`sync::lotw::WINDOW_MINUTES`, LoTW's own matching window; whole UTC
  minutes from `QSO_DATE` + `TIME_ON`, seconds dropped).
- the satellite rule above (`sat_ok`).

Of the contacts that match, the nearest in time is taken. Fields read for
matching and enrichment: `CALL`, `QSO_DATE`, `TIME_ON`, `BAND` (or `FREQ`),
`MODE`/`SUBMODE`, `PROP_MODE`, `SAT_NAME`, `DXCC`, `CQZ`, `ITUZ`, `STATE`,
`CONT`, `IOTA`, `GRIDSQUARE`, `VUCC_GRIDS`, and the QSL fields
(`QSL_RCVD`/`LOTW_QSL_RCVD`/`EQSL_QSL_RCVD`, Y or V). Vendor-specific
`APP_LoTW_*` (including the `_Inferred` zones) and `APP_QRZLOG_*` fields are
read but ignored (not documented as stable); the authoritative standard
fields are used.

## Worked vs confirmed

`crates/awards/src/tracker.rs` already keeps worked and confirmed sets
apart per award and per slot (mixed, mode, band):
`Awards::count(award, slot, confirmed)` with `confirmed = false` gives the
worked count and `true` the confirmed count, for `DXCC`, `WAS`, `WAZ`,
`VUCC`, `IOTA`, `POTA` and `SOTA`. So the flow is: add the whole log to the
tracker, import the confirmation download (which sets the QSL bits on the
matched contacts), then add the log again (or `clear` and re-add) so the
confirmed counts reflect the new bits. A contact counts as confirmed when
its QSL bits include one the award accepts (`set_accept`; by default a
paper card or LoTW, eQSL not accepted by the ARRL awards). The C side is
`sbx_awards_count(w, award, slot, confirmed)`.

## What was tested (PC only)

- `crates/awards/tests/qsl_match.rs` (new, 7 tests):
  - a clean LoTW report confirmation marks the contact and fills its
    detail fields;
  - a near miss 31 minutes away is not matched, 29 minutes is
    (`WINDOW_MINUTES == 30`);
  - a mode-family match (FT4 confirmation confirms an FT8 contact; an SSB
    confirmation does not);
  - a satellite confirmation confirms only the same-`SAT_NAME` contact,
    not another bird and not a terrestrial contact, and a satellite
    confirmation for an unworked bird matches nothing and is reported;
  - a QRZ-style export: each kind (`QSL_RCVD`/`LOTW_QSL_RCVD`/
    `EQSL_QSL_RCVD`) marked, an unlogged contact reported through the
    callback, and `apply` reporting the same counts as `apply_report`;
  - worked-vs-confirmed counts: after importing confirmations the DXCC and
    WAS confirmed counts rise while the worked counts stay;
  - a fuzz of the reader: every truncation and 5000 random corruptions of
    a report (with a satellite record) through both `confirm` and `lotw`:
    no panic, no endless loop, confirmations never outnumber records,
    `unmatched` equals the callback count, and a confirmation bit is only
    ever added.
- The existing `crates/awards/tests/confirm_tqsl.rs` and `tests/sync.rs`
  still pass (the matcher change is a refinement for satellite contacts
  only; those tests have no satellite contacts in their match data).
- `crates/shackbox-ffi/c/test_awards.c` extended: the satellite struct
  fields and a satellite match/no-match/terrestrial check through
  `sbx_logsync_lotw_match`.
- Checks that ran clean: `cargo test -p awards -p logbook --release`;
  `cargo test -p shackbox-ffi --release` (incl. `abi_guard` and the
  header-layout tests); `cargo clippy --workspace --all-targets --release
  -- -D warnings`; the `armv7a-none-eabihf` build of `shackbox-ffi`; and
  the C test (`make -C crates/shackbox-ffi/c test_awards`, "all passed").
  `cargo test --workspace --release` did not finish inside the time
  budget (100+ test binaries green, 0 failures before it was cut off);
  the whole workspace has two pre-existing, unrelated failures noted in
  CLAUDE.md (`crates/ais` and `update --test memory`), not touched here.

## What was NOT done

- No real LoTW report or QRZ export was read: the fixtures are made up in
  the documented shapes (made-up calls, W1BAW allowed, the test grid FN42;
  no real grid). The band/mode conventions a real LoTW satellite
  confirmation uses (which band it records for a cross-band satellite QSO)
  are not verified against a real download; the match requires the band to
  agree, as LoTW's own matching does.
- The firmware side (reading a download on the radio, driving its own log
  through `sbx_logsync_lotw_match` with the new `sat` argument, and an
  awards/log-sync page) is not built here — library and C interface only.
- Nothing is on a radio.
