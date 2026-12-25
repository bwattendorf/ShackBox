# cloud/codeplug-export — export a code plug back to other radios

Branch from `b3-int`. Library, tools, web and docs only; no `firmware/`,
`site/` or `CLAUDE.md`. Everything below is PC-tested (Rust host tests and
the Node builder test); nothing ran on a radio or against a real vendor CPS.

## Built

Export a ShackBox book to four other programs' files, plus a report of
what each one cannot hold. CHIRP and AnyTone export already existed on
`b3-int`; this branch adds OpenGD77, the Icom repeater list and the report.

- **OpenGD77 / GD-77 CPS** — `crates/codeplug/src/gd77.rs`
  (`write_channels`, `write_contacts`, `write_tg_lists`, `write_zones`);
  `web/codeplug.js` (`gd77Channels`, `gd77Contacts`, `gd77TgLists`,
  `gd77Zones`). Analog FM/NFM and DMR channels; DMR group/private/all
  contacts; RX group lists as `Contact1..N`; zones as `Channel1..N`. The
  columns are those the OpenGD77 importer reads (RepeaterBook's
  Public-Domain wiki), so a round trip through our own importer refuses
  nothing.
- **Icom D-STAR repeater list** — `crates/codeplug/src/icom.rs` (`write`);
  `web/codeplug.js` (`icomWrite`). Each analog FM/NFM and D-STAR channel
  becomes a repeater entry (group = first zone, RPT1/site call, RPT2
  gateway, DUP+/DUP- and offset, FM/FM-N/DV, a CTCSS TONE/TSQL tone,
  USE(FROM) NO for skip/receive-only, position). Round-trips through our
  own Icom importer with no refusals.
- **Export report** — `crates/codeplug/src/export.rs` (`report`);
  `web/codeplug.js` (`exportReport`). One line per channel each target
  leaves out, plus field losses it cannot keep (a DMR talk group with no
  named contact on AnyTone/OpenGD77; a receive-only state, a DCS tone, or a
  D-STAR reflector link on the Icom repeater list). For the operator, not a
  radio file; the builder offers it as `export-report.txt`.
- The builder's save panel now links the OpenGD77 files, `RPT.csv` and
  `export-report.txt` alongside the existing CHIRP/AnyTone exports.

## Tested

- `cargo test -p codeplug --release`: 17 tests pass, including new
  `gd77_export`, `icom_export` and `export_report_lists_what_each_target_drops`.
  Each export test writes a golden (`own.gd77.txt`, `own.icom.csv`,
  `own.export_report.txt`), re-imports the output through this crate's own
  importer and asserts every reported problem is a note (why >= 40, i.e.
  nothing refused), and checks the written channel count equals the number
  of channels the target holds.
- `node web/test/codeplug.test.js`: 17 tests pass; the JS exporters produce
  the Rust goldens byte for byte (`OpenGD77 export as Rust`, `Icom repeater
  list export as Rust`, `export report as Rust`).
- The page keeps `no inline script, no remote script, nothing fetched`.

## Round-trip note

"Round trips" means import -> export -> import through **this crate's own**
importers and compiler. It is not verified against the real OpenGD77 CPS,
Icom CS-705 or any vendor tool (none was available). Field losses a target
cannot represent (TX OFF, DCS tone and reflector links on the Icom list) are
reported by `export::report` rather than silently changing meaning.

## Not done — Yaesu ADMS import/export

Deferred, with reason. RepeaterBook's wiki does publish ADMS import/export
field pages, but there is **no single "Yaesu ADMS" format**: each version
(ADMS-7 through ADMS-17, and the FTM-6000's own CSV) uses a different,
often column-position-based, layout, and the C4FM/System-Fusion fields
(AMS, DG-ID, DN/VW) differ per model. No real ADMS file was available to
test an importer against, so a generic ADMS reader would be unverified
code against layouts I cannot check — against this repo's rules ("don't
present partial behaviour as working"; "report only checks that ran").

If picked up later: start from the FTM-6000's header-named CSV (cleanly
documented) with a hand-authored fixture derived from RepeaterBook's
published fields page (as the GD-77 and Icom fixtures were made), analog
channels first, then a conservative C4FM -> YSF/FM mapping; refuse the
position-only variants with a clear header error rather than guessing.
Sources read 2026-12-24: `repeaterbook.com/wiki` ADMS pages,
`n1lks.oddbit.com/docs/ftm-6000/csvformat`.

## Files touched

- `crates/codeplug/src/gd77.rs`, `crates/codeplug/src/icom.rs`,
  `crates/codeplug/src/export.rs` (new), `crates/codeplug/src/lib.rs`
  (`pub mod export;`).
- `crates/codeplug/tests/codeplug.rs` (three new tests),
  `crates/codeplug/tests/golden/own.gd77.txt`,
  `crates/codeplug/tests/golden/own.icom.csv`,
  `crates/codeplug/tests/golden/own.export_report.txt` (new goldens).
- `web/codeplug.js` (exporters + save-panel links + api),
  `web/test/codeplug.test.js` (three new tests).
- `docs/CODEPLUG.md`, `docs/PROVENANCE.md`.
