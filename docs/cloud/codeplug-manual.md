# cloud/codeplug-manual

Task: write the user chapter for the ShackBox code plug —
`docs/CODEPLUG_GUIDE.md`. Docs only; no firmware, site or CLAUDE.md
change. Branch from `origin/b3-int`.

## Built

- `docs/CODEPLUG_GUIDE.md`: the user guide for building a code plug. It
  covers:
  - the quick browser path (`codeplug.html`): which exports to drop
    (AnyTone, OpenGD77/GD-77, Icom repeater and memory CSV, CHIRP,
    RadioID.net user lists), build, read the report, save `CODEPLUG.BIN`
    and the five CSV files;
  - what a code plug holds (channels, destinations, people, groups and
    zones; sites as the shared `SITE` column);
  - the five files by example, with made-up data (`CHANNELS.CSV`,
    `DESTINATIONS.CSV`, `RXGROUPS.CSV`, `ZONES.CSV`, `PEOPLE.CSV`);
  - one worked channel for each mode: FM/NFM, DV (D-STAR), DMR, YSF,
    P25, NXDN, M17;
  - people (callsign book, supersedes `IDS.BIN` when present) and talk
    groups / destinations;
  - putting `CODEPLUG.BIN` on the card (`\SHACKBOX\CONFIG\CODEPLUG.BIN`,
    CSV kept in `\SHACKBOX\CONFIG\CODEPLUG\`);
  - the refusal, kept-but-changed, and receive-only messages as a table,
    with what each means / what to fix;
  - where the data comes from and its terms (RadioID.net, RepeaterBook,
    DVRef, vendor CPS exports).

## Grounded in the code

Written only from what is actually built on `b3-int`, read before
writing:

- `docs/CODEPLUG.md` (the dev reference) for the model, columns, limits
  and card file;
- `crates/codeplug/src/lib.rs` for the exact refusal reason strings (the
  `WHYS` table) and `crates/codeplug/src/reader.rs` for the whole-file
  refusals (`not a code plug file`, `code plug from a newer builder`,
  `code plug damaged`), quoted verbatim;
- `crates/codeplug/tests/golden/own.csv` for realistic made-up example
  rows (Q1RPT, Q1AAA, REF999, etc.);
- `web/codeplug.html` and `web/codeplug.js` for the builder's steps and
  the download-link save step (CODEPLUG.BIN + the five CSV + CHIRP /
  AnyTone exports).

No vendor product was signed into or measured; all example data is
made-up; no personal email or real database contents are used.

## Tested

Docs only; nothing to run. The CSV examples were checked field-for-field
against the column rules in `docs/CODEPLUG.md` and against the golden
fixture, and the refusal messages against the `WHYS` and reader tables in
the source.

## Not done

- Not linked from the site or an index (site/ and CLAUDE.md are off
  limits to this branch).
- The on-radio code plug pages are not built yet (firmware), so the
  guide describes building and the card file, not an on-radio editor; it
  says so where relevant.
