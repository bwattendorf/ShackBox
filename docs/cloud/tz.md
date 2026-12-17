# cloud/tz: automatic UTC offset (time zone from the GPS position)

**Superseded by `cloud/tz-clean`; do not merge this branch.** Its
history carries C test binaries (about 13 MB each) committed by
mistake; the clean branch has the same work as one commit on the
current master, tested there.

Built by a cloud session on 2026-12-17 with no radio. The branch was
claimed this morning and still empty after more than two hours, so this
session took it over (as CLAUDE.md allows). PC-tested only. Not merged
into master; Bruce's local session reviews and merges. Nothing in the
firmware yet: the SET > Time Set screen would call it with the GPS
position and the GPS time.

Noticed on the way: CLAUDE.md says to change the manual offset to -04:00
"on 2027-03-08"; US daylight-saving time in 2027 starts on Sunday 14
March (8 March 2027 is a Monday). The test `offsets_through_the_year`
checks this.

## What was built

- `crates/tz` (no_std, no allocation, no floats, no dependencies):
  - `file::Table`: opens and checks a TZ.BIN (header, sizes, whole-file
    CRC-32, read through a `Source` such as the SD card), then looks up a
    position (microdegrees) to a `Zone` (standard offset, rule), reading
    8 bytes of row index and that row's runs (at most a few hundred
    bytes); every run is checked, damage gives an error, not a zone.
  - `rules`: civil dates (Hinnant's public-domain method), nth and last
    Sunday, the change-over instants for the US/Canada, EU, south-east
    Australia and New Zealand rules, and `offset_at(zone, unix)` (minutes,
    in summer time, rule known).
  - `data/TZ.BIN`: the table, 188306 bytes (docs/TZ_FORMAT.md).
- `tools/tzbake/tzbake.py`: makes TZ.BIN from Natural Earth (public
  domain) GeoJSON; standard library only; deterministic.
- `crates/shackbox-ffi`: `src/tz_if.rs`, `include/shackbox_tz.h`
  (`sbx_tz_open/lookup/offset`, size and read callbacks like the map
  files; `int64_t` UNIX time; no floats; both files in the `abi_guard`
  test), `c/test_tz.c` in the C Makefile.

## Tests that ran (all pass)

- `cargo test --workspace --release` (master f85936d plus this branch):
  128 test binaries, 769 passed, 0 failed, 21 ignored.
- `cargo clippy --workspace --all-targets`: no warnings.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:
  builds (`sbx_tz_*` in the library).
- `make -C crates/shackbox-ffi/c test` (with a clone of Open705): all C
  host tests pass; `test_tz` reads TZ.BIN through the callbacks, checks
  Providence (EST, EDT on 1 July 2027), Phoenix (MST, no DST) and
  Sydney, a bad zone refused, and a copy with one byte changed refused.

`crates/tz/tests/tz.rs`:

- 33 places in North America and 29 elsewhere (including the US zone
  lines through Florida, Indiana, Kentucky, Tennessee, Texas, the
  Dakotas, Idaho; Arizona and Hawaii without DST; Saskatchewan, Yukon,
  Newfoundland's half hour; Russia's eleven zones; Nepal's +5:45; the
  Australian states): standard offset and rule exactly as generally
  known. These places were used while choosing the tool's fixes.
- 41 more places checked after the table was finished (none looked at
  while tuning): all right.
- Open sea, the poles and the date line answer sanely.
- Civil-date round trips, weekdays, nth and last Sundays.
- The 2024 change-over instants of all four rules (US Eastern and
  Pacific, EU, Sydney, Auckland) as published.
- Offsets through the year: today EST, the second before and of the 14
  March 2027 change, 8 March 2027 still EST, the November change,
  Arizona all year, Sydney summer and winter, Auckland at New Year, an
  unknown rule marked unknown.
- Damage: a byte changed at about 1000 places across the file, and cuts
  at eight lengths, all refused; a short read during a lookup is an
  error. Every one of the 1800 rows reads at both ends and the middle.

## What was NOT tested or done

- No radio, no GPS, no firmware wiring (the SET > Time Set screen, a
  setting to turn the automatic offset on, keeping the manual offset).
- The table's limits (about 10 km cells; changes newer than the polygons
  not fixed by the tool, such as Mexico's border cities, Chihuahua,
  Greenland) and that the rule lists are from memory: see
  docs/TZ_FORMAT.md. Daylight-saving rules other than the four built in
  are reported as unknown, not computed.
- The baking tool has no automated test of its own (the inputs are not
  in the repository); its output is checked through the crate's tests and
  by baking twice to the same bytes.
