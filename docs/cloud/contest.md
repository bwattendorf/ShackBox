# cloud/contest: contest engine, Field Day, Cabrillo

Cloud session, 2026-12-17. No radio; everything below ran on a PC.
Not merged: Bruce's local session reviews and merges after the freeze.
Nothing here keys a radio.

## What was built

- New crate `crates/contest` (no_std, no allocation, on top of `logbook`):
  - `Rules`: received exchange as a list of kinds (RST, serial, Field Day
    class, section, state, zone, grid, name, power, any), dupe scope (once,
    per band, per band and kind of mode), points for CW / phone / data, an
    optional multiplier field with its own scope.
  - `ContestLog<N>`: each contact judged as it is added (dupe, exchange
    format, points, new multiplier); live `is_dupe` / `is_new_mult` for the
    entry screen; `remove` (everything after re-judged); score; `rate(n,
    now)` contacts an hour over the last n (10 and 60). A dupe or a bad
    exchange is kept but scores nothing; a contact with a bad exchange does
    not block logging it again correctly.
  - `merge`: other stations' contacts folded in time order, exact repeats
    dropped (the same batch can arrive twice), then one dupe list and one
    multiplier set for the whole group. No network code.
  - `fieldday`: ARRL Field Day 2026 rules: classes A-F, power multiplier
    1 / 2 / 5, points 1 phone / 2 CW / 2 digital, all 19 bonus items with
    their caps and the classes that may claim them, score = points x
    multiplier + bonus, class text ("3A").
  - `cabrillo`: Cabrillo 3.0 header, `QSO:` lines (kHz below 30 MHz, band
    designators from 50 MHz, CW/PH/FM/RY/DG, optional transmitter number)
    and `END-OF-LOG:`, into a caller's buffer; header values cannot add
    lines.
- C interface `shackbox_contest.h` (`sbx_contest_*`, `sbx_fd_*`): one
  500-contact log (about 60 kB on the ARM, built on first use), rules from
  C as a struct, add with outcome bits, live check, remove, merge batches,
  score and rate, Field Day settings, bonus claims and score, Cabrillo
  text. Structs of integers and pointers only; `abi_guard` covers it.

## Tests that ran (all pass)

- `cargo test --workspace --release` on this branch: 525 passed, 0 failed,
  17 ignored (existing real-audio surveys). `cargo clippy --workspace
  --all-targets`: no warnings. `make -C crates/shackbox-ffi/c test`: all C
  host tests pass, including the new `test_contest`. `cargo build -p
  shackbox-ffi --release --target armv7a-none-eabihf`: builds.
- `crates/contest/tests/contest.rs` (13 tests):
  - a hand-scored Field Day log (11 contacts: dupes on the same band and
    mode, other band, other mode, FT8 and RTTY as one digital mode, a bad
    class then logged again right): 13 points from 8 contacts; 5 W on
    batteries x5; class B bonuses 540 (caps and class rules applied);
    score 605; the same claims as class A: 760;
  - power multiplier edges (5.000 / 5.001 W, natural / commercial, 100 W);
    bonus caps, ineligible classes, repeated and corrected claims;
  - exchange checks (good and bad Field Day exchanges, RST, serial, grid,
    zone); bad records refused and a full log reported;
  - a made-up contest with a state multiplier per band: points, mults,
    score 36, live new-mult check, remove re-judging;
  - seconds since 2000 against Python's `calendar.timegm` (leap day, 2100);
  - rates over the last 10 and 60 with known spacing (266 an hour);
  - two stations' logs merged: time order, the earlier station's contact
    counts and the later one is the dupe, a repeated batch changes
    nothing, merge order does not matter; the hand-scored log split over
    three stations and merged in reverse gives the same 13 points;
  - Cabrillo header and lines checked character by character, buffer too
    small refused, band designators 50 to 1.2G, kHz below 30 MHz.
- `contest_if.rs` test and `c/test_contest.c`: the same flows through the
  C interface and the header's structs (a layout mismatch would show).

## Not tested

- Nothing on a radio, no screen, no SD file code, no Wi-Fi networking for
  Field Day (only the merge logic it will need).
- No Cabrillo file was submitted to or checked by a real log checker. The
  mode letters, VHF band designators, CR LF and "ARRL-FD" as the CONTEST
  name are from memory of the Cabrillo specification (the WWROF page could
  not be fetched here); see docs/PROVENANCE.md.
- Section names are only checked for shape (2-4 letters), not against the
  ARRL/RAC section list. GOTA station contacts are a bonus count entered by
  the operator, not logged as a second station.
- Field Day rules are the 2026 ones; check the year's rules before an event.
