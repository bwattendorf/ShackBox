# cloud/region-plans: destination code to stock plan, and the per-plan effective table

Built by a cloud session on 2026-12-22 with no radio. PC-tested only;
nothing was ever sent to a radio and nothing in firmware/ was changed.
This branch extends `crates/civ/src/bandplan.rs` (the five stock IC-705
transmit plans, built earlier on cloud/civ-safety and now on master); it
does not duplicate that work. Library and tests only.

Context: this is the library side of the HIGH fix of 2026-12-20 ("an E
radio with a European or UK stock plan gets ShackBox's US transmit
table"). The firmware already picks a legal band table per destination
(radio_region.c, tx_guard's TXG_REGION_* tables, read here, not changed);
this branch adds the destination-number -> stock-plan mapping and the
intersection helper so firmware and tests can check that the chosen legal
table really sits inside the radio's stock plan, and can compute the final
(intersected) transmit table.

Sources (docs/PROVENANCE.md): sq6emm's `FREQUENCY_RANGES.md`
(github.com/sq6emm/ic705-ic9700-ic905-bring-your-own-firmware, MIT). On
2026-12-22 this session read the raw file (not the page summary the
cloud/civ-safety work had to use), so the plan edges in bandplan.rs are
now confirmed against the real document. Facts only, our own wording.

## What was added (crates/civ/src/bandplan.rs)

- `DEST_USA` (12) and `DEST_EUROPE` (13): the only two Icom destination
  numbers the source names verbatim.
- `plan_for_destination(dest: u8) -> &Plan`: maps a destination number to a
  stock plan. #12 -> plan 1 (USA), #13 -> plan 0 (Europe); every other
  number -> `PLAN_NARROWEST`. E radios only (Japanese radios are not E and
  are handled in firmware before this is reached).
- `PLAN_NARROWEST`: the intersection of all five stock plans, used for an
  unknown destination so an unrecognised E radio is held to what *every*
  stock plan allows and can never be let transmit where its real stock plan
  would refuse. Its `number` is a sentinel (255), it is not in `PLANS`, and
  a test folds the five plans together and asserts the result equals it.
- `ranges_allow(ranges, lo, hi)`, `effective_allows(plan, legal, lo, hi)`,
  and `intersect(a, b, out) -> usize`: the final transmit permission is the
  intersection of the stock plan and ShackBox's own legal band table; these
  compute it (point form and table form). They never widen: the output of
  `intersect` is always inside both inputs, and `effective_allows` is true
  only when both the plan and the legal table hold the whole span.

All additions are `no_std`, allocation-free, no panics/unwraps/indexing
(the workspace clippy lints), and do not touch the C ABI.

## Destination number -> stock plan

| Destination | Source | Stock plan | ShackBox legal table it sits under |
|---|---|---|---|
| #12 USA | FREQUENCY_RANGES.md (verbatim) | 1 (USA) | `tx_guard_bands` (TXG_REGION_US) |
| #13 Europe | FREQUENCY_RANGES.md (verbatim) | 0 (Europe) | `tx_guard_bands_eu` (TXG_REGION_EU) |
| any other / unknown | — | NARROWEST (intersection of all plans) | `tx_guard_bands_narrow` (TXG_REGION_NARROW) |

The UK plans (2 UK/EU + 4 m, 3 UK) and the restrictive plan (4, Region 1)
are in the source, but it gives **no destination number** for them, so no
number maps to them here. ShackBox's `tx_guard_bands_uk` legal table sits
inside stock plan 2 (checked by the new test), but which destination
numbers select plan 2/3/4 is UNKNOWN until a UK/EU radio is read.

## The five stock plans and the narrowest (MHz, edges inclusive)

| Band | 0 EUR | 1 USA | 2 UK/EU+4m | 3 UK | 4 restrictive | NARROWEST |
|---|---|---|---|---|---|---|
| 160 m | 1.800-2.000 | 1.800-2.000 | 1.810-2.000 | 1.810-1.850 | 1.800-1.825 | 1.810-1.825 |
| 80 m | 3.500-4.000 | 3.500-4.000 | 3.500-3.800 | 3.500-3.800 | 3.500-3.540 | 3.500-3.540 |
| 60 m | 5.255-5.405 | 5.255-5.405 | 5.255-5.405 | 5.255-5.405 | - | - |
| 40 m | 7.000-7.300 | 7.000-7.300 | 7.000-7.200 | 7.000-7.200 | 7.000-7.100 | 7.000-7.100 |
| 30 m | 10.100-10.150 | (same in all five) | | | | 10.100-10.150 |
| 20 m | 14.000-14.350 | (same) | | | | 14.000-14.350 |
| 17 m | 18.068-18.168 | (same) | | | | 18.068-18.168 |
| 15 m | 21.000-21.450 | (same) | | | | 21.000-21.450 |
| 12 m | 24.890-24.990 | (same) | | | | 24.890-24.990 |
| 10 m | 28.000-29.700 | (same) | | | | 28.000-29.700 |
| 6 m | 50.0-54.0 | 50.0-54.0 | 50.0-52.0 | 50.0-52.0 | 50.0-54.0 | 50.0-52.0 |
| 4 m | - | - | 70.000-70.500 | 70.150-70.250 | - | - |
| 2 m | 144-146 | 144-148 | 144-146 | 144-146 | 144-147 | 144-146 |
| 70 cm | 430-440 | 430-450 | 430-440 | 430-440 | 430-440 | 430-440 |

NARROWEST is the per-band intersection of all five: it drops 60 m (plan 4
has none) and 4 m (only plans 2/3), and takes the tightest common piece of
every other band.

## The final transmit table is an intersection (do not widen)

ShackBox's own transmit tables (the firmware's tx_guard, one per region)
are the amateur-band legal limits it enforces. The radio's stock plan is a
second, independent limit the hardware enforces. **A transmit is allowed
only where BOTH allow it**, so the effective table is their intersection
and is never wider than either. Nothing on this branch widens anything:
`intersect` and `effective_allows` can only remove frequencies.

The new test `effective_table_is_the_intersection_and_never_widens` reads
each firmware legal table (`tx_guard_bands`, `_eu`, `_uk`, `_narrow`) as
text and checks that the intersection with the matching stock plan lies
inside both, and that (because the firmware's legal tables already sit
inside their stock plan, per the HIGH fix) the intersection equals the
legal table. So today the stock-plan limit adds nothing beyond the legal
table only because the firmware already chose a legal table inside the
plan; the intersection is the belt-and-braces check that this stays true.

## Tests (crates/civ/tests/bandplan.rs; all ran, all pass)

- `destination_maps_to_the_right_plan`: #12 -> plan 1, #13 -> plan 0, and
  every other destination (0..4, 11, 14, 99, 200, 255) -> NARROWEST;
  NARROWEST is not one of the five stock plans.
- `narrowest_is_the_intersection_of_all_plans`: folds the five plans with
  `intersect` and asserts the result equals `PLAN_NARROWEST` (so they
  cannot drift).
- `every_plan_edge_plus_and_minus_one_hz`: the task's edge test. For each
  of the five stock plans and NARROWEST, each band is allowed at both
  edges and one hertz inside each edge, and refused one hertz outside each
  edge (guarded so it stays correct if any future band touches another).
- `effective_table_is_the_intersection_and_never_widens`: the four firmware
  legal tables against their stock plans (US/1, EU/0, UK/2, narrow/narrowest);
  every effective range inside both; point form agrees with table form.
- `intersect_handles_gaps_and_the_point_form`: a plan band split by a legal
  table's gap (70 cm 430-431 / 432-440) gives two effective ranges, a span
  that crosses the gap is refused as one span, and a disjoint pair gives an
  empty intersection.
- (kept) `plans_are_sane`, `span_arithmetic`, `firmware_band_table_against_stock`.

Run: `cargo test -p civ --release --test bandplan -- --nocapture`.

## Checks that ran (2026-12-22)

- `cargo test -p civ --release`: 27 + 8 + 8 tests, 0 failed.
- `cargo clippy -p civ --all-targets --release -- -D warnings`: clean.
- `cargo clippy --workspace --all-targets -- -D warnings`: clean.
- `cargo test --workspace --release`: 2423 passed, 0 failed, 32 ignored
  (other crates' real-recording and known pre-existing tests). No test was
  weakened or removed; the new tests are additive.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`: ok
  (civ, and so bandplan.rs, builds for ARM).
- No C test touches this library change (the FFI was not changed; no new
  `extern "C"` and no float across the C ABI).

## Still UNKNOWN (for the laptop / a real radio)

1. **The destination numbers for plans 2 (UK/EU + 4 m), 3 (UK) and 4
   (restrictive).** The source names only #12 and #13. Until a UK or
   European radio's number is read, those plans are reachable only as the
   legal-table choice the firmware already makes, not from this number
   mapping; unknown numbers fall to NARROWEST.
2. **The byte-code -> destination-number step.** radio_region.c reads a
   byte code (sub-CPU 0x00..0x02 and EEPROM 0x3FC81..0x3FC84); only the US
   development radio's bytes (f1 4f 70 / f1 4f 70 00) have been seen. This
   branch maps destination *numbers* to plans; the byte-to-number side
   stays in the firmware's `radio_region_codes[]` table and needs a
   European or UK radio's console `region` line to extend.
3. **The Japanese stock plan's exact edges.** The source gives no plan for
   J radios; firmware uses Japan's own MIC table (`tx_guard_bands_jp`),
   which cloud/civ-safety already checks against plans 0 and 1.
4. Nothing here was run on a radio (by design).
