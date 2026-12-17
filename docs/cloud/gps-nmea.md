# cloud/gps-nmea: GPS track logger input (NMEA, fix filter, file split)

Cloud session, 2026-12-17. No radio; everything below ran on a PC.
Not merged: Bruce's local session reviews and merges. Part of the stock
parity item "GPS track logger". The other half (which fixes to keep, GPX
1.1 and CSV text) is on branch `cloud/gps-track` (`crates/track`, also
pushed as `cloud/gpslog` by another cloud session); this branch does not
repeat it. Its `Fix` uses the same units (UTC seconds, 1e-7 degree,
decimetres, cm/s, centidegrees), so fixes pass straight on.

## What was built

- `crates/nmea` (no_std, no allocation, `libm` only):
  - `Assembler`: GPS bytes in, one fix a second out. Reads RMC (time,
    valid flag and NMEA 2.3 mode, position, speed, course, date) and GGA
    (fix quality, satellites, HDOP, altitude) from any talker; every line
    needs a good checksum; `$P...` proprietary and other sentences are
    counted and skipped; lines over 120 bytes dropped. RMC and GGA of the
    same second merge in either order; an RMC alone gives a fix without
    altitude (one sentence later, or at `flush`). Numbers are read as
    scaled integers (no float parsing); `ddmm.mmmm` to 1e-7 degree with
    range checks; two-digit years 80-99 are 19xx, else 20xx.
  - `Filter`: refuses no fix, fewer than 4 satellites or HDOP over 5 (when
    the GPS gives them), a time not after the last accepted, and a jump
    faster than 100 m/s plus 50 m of noise; 5 refused jumps in a row that
    agree with each other are taken as the new place. All settable.
  - `Splitter` and `file_name`: a new file at each UTC day and before a
    file passes a size (default 1 MB with 64 bytes kept for GPX's end
    tags); 8.3 names `TYYMMDDn.GPX` (n = 0-9 then A-Z, 36 a day; after
    that the last file of the day keeps growing); `resume` after a
    restart, `close` counts on to the next name.
- `crates/shackbox-ffi`: `src/nmea_if.rs`, `include/shackbox_nmea.h`
  (`sbx_nmea_*`, `sbx_gpslog_split_*`; a 32-byte `struct sbx_nmea_fix`
  with a fixed layout checked by a test), `c/test_nmea.c`. Integers and
  pointers only (abi_guard covers it); one task.

## Tests that ran (all pass)

- `cargo test --workspace --release` (master 4eaedcc + this branch):
  136 test binaries, 834 passed, 0 failed, 26 ignored (other crates'
  real-recording tests).
- `cargo clippy --workspace --all-targets`: no warnings.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`: ok.
- `make -C crates/shackbox-ffi/c test` (Open705 clone next to the repo):
  every C test passes, `test_nmea` included (made-up 120 s stream fed in
  500-byte pieces into a 4-fix array: 120 fixes, 119 accepted, the one
  2-degree jump refused; times against Python's calendar.timegm; file
  names across midnight).
- `crates/nmea` (3 unit + 14 integration tests): number, coordinate,
  time and date readers (leap day, bad months and days, 60 minutes);
  checksums (case, missing, extra); exact merged fix (time against
  Python's calendar.timegm, 10.0 kn = 514 cm/s); either order, RMC
  alone, mismatched seconds, flush; no fix (status V empty and with a
  position, mode N, GGA quality 0); junk, other and proprietary
  sentences, a line cut off, LF-only; every one of 1738 single-byte
  changes to an RMC+GGA pair gives either nothing or the same numbers;
  2,000,000 random bytes give no fix and no panic; 200,000 mutated
  sentences with recomputed checksums (13,605 still read) never give a
  fix out of range; dates round-trip for 81,000 days; filter: a 2-fix
  5 km jump, poor HDOP and satellites, no fix and a repeated second in a
  drive, re-anchoring after 5 agreeing jumps, never with disagreeing
  ones, the date line; a whole made-up hour (3600 fixes with GSA between,
  89,975 m at 25 m/s); splitter by size and day, the 36-name limit,
  per-day off, resume and close.
- All positions are made up (open ocean near 10 N 40 W).

## Not done / not tested

- No real GPS receiver output (the IC-705's own GPS sentences, timing of
  RMC against GGA, any non-standard fields) was tried; check on the radio.
- Not wired into the firmware: Open705's GPS driver may already parse
  NMEA in C; the firmware session decides whether to use this or feed its
  own fixes into `shackbox_track.h`.
- Other sentences (GLL, VTG, ZDA, GNS) are not read; NMEA 4.1's
  navigational status field is ignored.
- The NMEA 0183 standard itself (sold by the NMEA) was not read: the
  field layout is from receiver manuals and public summaries.
