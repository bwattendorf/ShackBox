# cloud/b4-log-awards-fix: one set of award rules and one prefix table

Branch `cloud/b4-log-awards-fix`, based on `origin/cloud/b4-rc-next` (the
order named that base; the general BETA4_APPS.md rule book says `beta4`, but
the order's explicit base wins). No radio was available: everything below is
PC-only. "Not tried on a radio."

## What it does

The goal was one set of award rules and one prefix table everywhere.
`crates/needed` already holds the rules as data (`rule.rs`) and the decision
as one function (`classify.rs`); the main program's "needed" store
(`needed::Needed`) counts by it. The AWARDS app, though, counts through
`awards::tracker`, which had its **own** crediting logic that disagreed with
`classify`. This branch makes the tracker credit a contact only where
`classify` does, corrects the TQSL/LoTW export, and fixes three stale docs.

### 1. `awards::tracker` now matches `needed::classify`

`tracker::Awards::add` was rewritten so a contact is credited in exactly the
slots `classify` would credit it:

- a satellite contact credits only the satellite band slot, not Mixed or the
  mode slots (DXCC Satellite is its own award);
- 60 m, 4 m and the LF bands are in no DXCC/WAS/WAZ/IOTA award; VUCC is 6 m
  and up and satellite, no 4 m;
- DC credits WAS as Maryland;
- SSTV/FAX/ATV are image, never the Data mode slot;
- dates: DXCC from 1945-11-15, DXCC CW from 1975-01-01, DXCC Satellite from
  1965-03-01, VUCC from 1983-01-01;
- /AM counts for nothing; /MM counts only for VUCC; both count for POTA/SOTA.

Because `crates/awards` cannot depend on `crates/needed` (needed depends on
awards), the band masks and dates are repeated in `tracker.rs` with a comment
pointing at `needed`'s rule table as the one source, and a cross-check test
keeps them in step.

### 2. Cross-check test (one log through both)

`crates/needed/tests/crosscheck.rs` runs one log (13 contacts covering every
case above) through both `awards::tracker` and `needed::classify` and asserts
they agree on every dimension both express (DXCC mixed/mode/band, WAS
mixed/mode, WAZ, VUCC band, IOTA, POTA/SOTA hunter and activator). `classify`
is the oracle the main program's needed store counts by, so this is the
"AWARDS app == needed store" check for the comparable counts.

### 3. The TQSL/LoTW file (`crates/awards/src/adif.rs`)

- `tqsl_ready` now returns `TqslProblem::Relayed` for a contact made through
  a repeater, the internet, EchoLink or IRLP (PROP_MODE RPT/INTERNET/ECH/IRL),
  so both TQSL export paths leave it out and count it in `skipped`.
- `write_tqsl_record` writes PROP_MODE only when it is one of ARRL's LoTW
  enumeration (AS AUE AUR BS ECH EME ES F2 FAI ION IRL MS RS SAT TEP TR);
  LOS, GWAVE and anything else are dropped (the contact still goes in).

### 4. Three stale docs corrected

- `firmware/docs/CONTEST.md`: networked Field Day logging is built
  (`app/fd_net.c`, a shared log over UDP), not a "Not built yet" item.
- `docs/LOGSYNC.md`: eQSL does have developer documentation (its ImportADIF
  page); cited instead of "no documentation found".
- `crates/shackbox-ffi/include/shackbox_log.h` and `src/log_if.rs`: the
  `sbx_log_*` calls format/parse an in-RAM 256-contact ADIF log; the radio's
  on-card QSO log is `APPLOG.ADI`, appended by `apps_card_poll` from card
  apps' handed-back records, not by these calls.

## Screens

None. This branch is library (`crates/awards`, `crates/needed`) and docs
only; it adds no page, no icon, no menu entry, no app.

## Files

Changed: `crates/awards/src/tracker.rs`, `crates/awards/src/adif.rs`,
`crates/awards/tests/adif.rs`, `crates/awards/tests/tracker.rs`,
`crates/shackbox-ffi/include/shackbox_log.h`,
`crates/shackbox-ffi/src/log_if.rs`, `firmware/docs/CONTEST.md`,
`docs/LOGSYNC.md`, `docs/MANUAL.md`. Added: `crates/needed/tests/crosscheck.rs`,
this file.

## Kit calls and settings added

None. No app-kit call, no settings byte, no new file on the card.

## Memory and stack

No change. `RadioAwards` and `needed::Needed` are the same size as before
(no field added); `tracker.rs`'s rewrite replaced one private method with
another and added module constants only. `test_stack_depth.py` 151 checks,
0 failed.

## Test results (exact)

Ran here (host, x86-64):
- `cargo test -p awards`: all suites pass (adif 10, tracker 14, plus sync,
  entities, cty, lookup, qsl_match, confirm_tqsl — 0 failed).
- `cargo test -p needed`: classify 37, crosscheck 1, evaluate 14, store 7 —
  0 failed.
- `cargo test -p dxcluster`: 0 failed. `cargo test -p cwassist`: 34, 0 failed.
- `cargo test --release -p awards -p needed -p dxcluster`: 0 failed.
- `cargo clippy -p awards -p needed --all-targets` (-D warnings is the repo
  default): clean.
- `cargo fmt --check -p awards -p needed`: clean.
- `python3 firmware/tools/test_tx_paths.py`: 64405 checks, 0 failed (no
  transmit path added or weakened).
- `python3 firmware/tools/test_stack_depth.py`: 151 checks, 0 failed.

Corrected tests (expected value changed, with the sponsor rule quoted in the
test): `crates/awards/tests/tracker.rs::was_needs_a_us_entity_and_a_state` —
DC now counts for WAS as Maryland (ARRL WAS rules: "The District of Columbia
may be counted as Maryland."), so WAS mixed went 3→4, confirmed 2→3, phone
3→4, needed 47→46, and the final count 4→5. No test was deleted, skipped or
weakened.

## WHAT WAS NOT TESTED / not run here

- `cargo test --workspace --release`: not run. `crates/shackbox-ffi` alone
  takes over ten minutes to compile in this sandbox and timed out; I ran the
  directly-affected crates instead (above). `awards_if.rs` and `dxc_if.rs`
  use only the tracker/dxcluster public API (unchanged), and `awards_if`'s
  own test contact (6 m FT8, MA, FN42) is not one of the changed cases, so it
  is expected to pass — **not verified here**.
- `make -C firmware/src test`, `python3 firmware/build.py` (ARM): **not run**.
  No ARM toolchain (`arm-none-eabi-gcc`) is installed in this sandbox, and
  this branch changes no firmware C or new firmware file, so the ARM image is
  unaffected; still, the ARM build and the firmware host test were not run.
- The simulator all-pages test: **not run** (no page changed; needs the
  firmware build).
- Nothing was tried on a radio.

## What is NOT done (needs a session with the ARM toolchain + Bruce)

**FIX #4 (DX CLUSTER asks the main program's needed flag).** The order asked
the DX CLUSTER app to decide "needed" marks through a kit call to the main
program's needed store, in place of `crates/dxcluster`'s own worked list.
This was **not implemented**, for these reasons, and is left for a session
that can build for the radio:

- The clean design is already supported by the crate: `dxcluster::worked`
  exposes a `WorkedList` **trait** so the firmware can supply the worked
  answers from anywhere. So `crates/dxcluster` needs **no change**; the work
  is entirely firmware: add an app-kit call (e.g. `needed_flag(dxcc, band,
  mode)`) that bridges a card app to the base radio's `needed::Needed` store
  (`shackbox-ffi/src/needed_if.rs`), then make `dxc_if.rs` / `apps/dxc` use a
  `WorkedList` backed by that call instead of `sbx_dxc_worked_add`.
- That is a new app-platform API shared with other app branches (the
  "Register <ITEM>" one-commit rule, merged by hand), it reaches across the
  card-app ↔ base-radio boundary that only exists on the radio, and it needs
  the ARM build to verify — none of which is available or safe to decide
  unattended here. It is flagged for Bruce.
- Who uses `crates/dxcluster`'s own worked/prefix (the order asked): both are
  still needed and are kept. `dxcluster::prefix` resolves a spot's call to a
  DXCC entity and continent for the display and the band/continent filter
  (used by `shackbox-ffi/src/dxc_if.rs`) and is fuzzed by
  `crates/fuzzkit/tests/apps_b4.rs`; `dxcluster::worked` (`WorkedSet`, `mark`,
  `needed`) is the ready-made default `WorkedList`, exercised by the crate's
  own tests (`tests/filter_needed.rs`) and fuzzkit. Even after the kit call
  lands, `prefix` stays (the needed store answers by entity, so the call must
  still be resolved to an entity first).

## A conflict in the order, and how it was resolved

FIX #1 says "the tracker counts a contact only where `classify` says it
counts" and lists "a satellite contact only in the SAT slots". FIX #2 says
"the AWARDS app shows the same counts as the main program's needed store".
These two are **not** the same today: the needed store's `store.rs`
`grid_record` marks the Mixed (ANY) and mode slots for **every** counting
rule, so a satellite contact (which counts for DXCC Satellite) also marks the
store's DXCC Mixed and mode slots — i.e. the store over-marks relative to
`classify`'s per-variant verdict.

I followed FIX #1's explicit text and the order's stated GOAL ("one set of
award rules ... everywhere" = `classify`): the tracker now matches `classify`
(satellite in the SAT slot only, etc.), and the cross-check test is
tracker-vs-`classify`. This means the tracker and the needed **store** still
differ on the slots the store over-marks (satellite in Mixed/mode). Truly
unifying them needs `needed::store.rs::grid_record` to respect each rule's own
slots — a semantics change to a shared crate that other branches (the AWARDS
app on `cloud/b4-awards`) read, which I did not make unattended. **Flagged for
Bruce:** decide whether the store should also be made to match `classify`
per-variant (recommended, to finish "one set of rules"), and if so fix
`grid_record`.

## Known limitations (documented, not bugs)

- Cross-band (VUCC) and the WAS 50-mile circle are not expressible through
  `tracker::add` (it takes only an `AwardQso`, with no cross-band flag or
  operating position), so the tracker cannot model them; `classify` and the
  needed store do. The firmware only ever hands `add` a logged QSO, which
  carries neither.

## docs/LOGGING_DESIGN.md

The order named no specific section of it, so none was relied on; where it and
this order differ, the order wins (as the order says). The implementation
follows `crates/needed`'s own code as the one source of the rules.

## Steps to test on a radio (when built into a card)

1. Build a card with the AWARDS app and a log on it covering: a 60 m contact,
   a satellite contact (PROP_MODE SAT), a DC state contact, an SSTV contact, a
   /MM and a /AM contact, and a pre-1983 6 m grid contact.
2. Open DIGITAL > AWARDS and check: the 60 m contact adds to no DXCC/WAS
   count; the satellite contact shows only under the satellite slot; DC shows
   as Maryland for WAS; SSTV adds to Mixed but not to the Data slot; /AM adds
   nothing, /MM adds only VUCC; the pre-1983 grid adds to DXCC but not VUCC.
3. SYNC > EXPORT, copy EXPORT.ADI to a PC, and confirm a repeater/EchoLink
   contact is absent and no contact carries a LOS or GWAVE PROP_MODE, then run
   it through TQSL to confirm it signs without a propagation-mode error.
