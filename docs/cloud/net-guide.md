# cloud/net-guide

Task (self-chosen from the Ideas list after the code plug guide): write a
user chapter for the net finder — `docs/NETS_GUIDE.md`. Docs only; no
firmware, site or CLAUDE.md change. Branch from `origin/b3-int`.

## Built

- `docs/NETS_GUIDE.md`: the user guide for setting up a net list. It
  covers:
  - making `NETS.CSV` in a spreadsheet, with a made-up example;
  - the common columns (Name, Frequency, Mode, Offset, Tone, Days, Time,
    Duration, TimeZone, NetControl, Notes, Follow, Remind);
  - the `Days` syntax by example (daily, weekdays, ranges, nth-weekday);
  - time and time zone (UTC, fixed offset, LOCAL, named zones with
    daylight saving), pointing to NETS.md for the full zone list;
  - following nets and reminders;
  - loading by card / USB, duplicate folding, the 64-net limit;
  - what happens when a row is skipped (line number and reason);
  - the club-list intent, stated as not-yet-built for the Wi-Fi fetch.

## Grounded in the code

Written only from what is built on `b3-int`:

- `crates/netfinder/src/lib.rs` header for the model (Book, Net, Repeat,
  zones; "joining a net only tunes the radio: nothing here transmits, and
  there is no network code");
- `docs/NETS.md` (the format/dev reference) for columns, the Days and
  time-zone grammar, duplicate folding, the 64-net cap, the skip/line
  reporting, and the made-up example.

Status stated honestly up front: the on-radio NETS page and the Wi-Fi
fetch are NOT built yet; the guide describes the file and the schedule
logic that exist, and marks the radio page and club-link fetch as coming.
No placeholder behaviour is presented as working. All example data is
made-up; nothing keys a radio; no network data is used.

## Tested

Docs only; nothing to run. The example rows and the Days / time-zone
spellings were checked against the grammar and the example in
`docs/NETS.md` and the crate's module docs.

## Not done

- Not linked from the site or an index (site/ and CLAUDE.md are off
  limits to this branch).
- The exact on-card path and the on-radio loading flow are left to
  `NETS.md` because the radio page is not built; the guide points there.
