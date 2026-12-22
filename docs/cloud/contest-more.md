# cloud/contest-more

More contest formats in `crates/contest`, on top of the existing engine
(`ContestLog`, `Rules`, `cabrillo`, `fieldday`). Library only, PC-tested,
`no_std`, allocation-free. The existing contests and tests are unchanged.

Sources are the sponsors' own published rules, cited with URL and read date
in `docs/PROVENANCE.md`. Where the public text is ambiguous, the plain
reading is implemented and noted below.

## What the generic engine does, and what it can't

`ContestLog` scores each contact from fixed points by kind of mode (CW /
phone / digital) and at most one multiplier field with a scope. That covers
contests whose points are flat and whose multiplier is a single field of the
received exchange. It does **not** cover:

- points that depend on where each station is (CQ WW), or
- multipliers that are not in the exchange (the worked station's DXCC entity
  for the ARRL DX W/VE side and the CQ WW country multiplier), which need the
  call sign's country/continent, and
- more than one multiplier kind at once (a state QSO party's counties +
  states + provinces).

A call sign's DXCC entity / continent needs a prefix table, which ShackBox
does not ship. So those modules give the scoring **maths** and multiplier
**counting** for country/continent/entity labels the caller supplies (from a
lookup), validate the exchange, and find dupes; they do not invent a DXCC
table. Two small shared helpers were added to `lib.rs`: `count_distinct`
(a multiplier counted once) and `count_distinct_per_band`.

New `Kind` variants (exchange field checks): `Precedence`, `Check`, `Call`,
`WfdClass`, `WveLoc`. New shared function `is_wve_loc`.

## Built and tested

### ARRL Sweepstakes — `sweepstakes` (built, fully engine-scored)
- Exchange: serial, precedence (Q A B U M S), own call, check (2 digits),
  ARRL/RAC section. `rules_cw()` / `rules_ssb()`.
- 2 points a contact; each station once regardless of band; multiplier =
  each section once; score = points × sections (the engine does all of it).
- Tested: exchange validation (good and bad, including every bad field), a
  hand-scored log (points, dupes, bad exchange, section multipliers, score),
  and a Cabrillo file written and read back (header tags + a QSO line that
  carries the call-in-exchange SS format). The call appears in the on-air
  exchange, so store the received exchange as "serial prec call check
  section" and the generic Cabrillo QSO line reads correctly.

### Winter Field Day — `wfd` (built, engine points + separate objective mult)
- Exchange: class ("2M", classes H/I/O/M) + section / MX / DX. `rules()`.
- Points phone 1 / CW 2 / digital 2; each station once per band per mode.
- `objective_mult()` sums the 11 objectives (values 1/3/1/2/3/1/1/6/2/4/2,
  max 26); `score(points, om)` = points × om.
- Tested: exchange + class checks, class text, the objective multiplier
  (max, repeats count once, round-trip of the kind numbers), and a
  hand-scored log.
- **Ambiguity:** the public text gives the score as points × objective total
  with no stated floor, so a log that completes no objectives scores zero by
  the plain reading. Implemented that way.

### ARRL International DX — `arrldx` (both sides built)
- DX entrant (`rules_dx_cw/ssb`): exchange RST + state/province, 3 points,
  state/province multiplier per band — fully engine-scored (the multiplier is
  in the exchange; `Kind::WveLoc` validates the 48 states + DC + VE).
- W/VE entrant (`rules_wve_cw/ssb`): exchange RST + power, 3 points, no in-log
  multiplier; `dxcc_mult(items)` counts distinct (band, entity) over
  caller-supplied entity labels.
- Tested: both sides' validation, a hand-scored DX-side log (states per band,
  dupes, Alaska/Hawaii/invalid rejected), and a W/VE-side log with the DXCC
  multiplier counted from supplied labels.
- **Ambiguity / limits:** Alaska and Hawaii are DXCC entities in ARRL DX, not
  state multipliers, so `WveLoc` leaves them out. ARRL splits VO1/VO2 by the
  worked call; the sent abbreviation does not carry that, so the split is not
  made. The W/VE DXCC multiplier needs a prefix table ShackBox does not ship.

### CQ WW DX — `cqww` (built; exchange+dupe engine, geography scoring separate)
- `rules_cw/ssb()`: exchange RST + CQ zone, each station once per band. The
  log carries no points or multiplier (geography is not in the exchange).
- `qso_points(mine, theirs, same_country)` = 0 / 1 / 2 / 3 per the rule;
  `zone_mult` and `country_mult` count distinct zones/countries per band;
  `score(points, zones, countries)` = points × (zones + countries).
- Tested: the point rule at each case, exchange validation + dupe, and a
  hand-scored log (points from supplied continents/countries, zone and
  country multipliers per band, final score).
- **Limits:** the country and continent come from the call via a DXCC table
  ShackBox does not ship; the module takes them as caller input.

### State QSO party — `stateqso` (built, configurable common format)
- `Party { contest, in_state, counties, points, mult_scope, dupe }`;
  `party(name, in_state, counties)` fills in common defaults.
- `classify()` names a location County / State / Province / DX / Invalid;
  `exchange_ok()` checks RST + a real location; `rules()` gives the engine
  dupe + points + Cabrillo; `count_mults()` / `score()` count the
  multipliers (an out-of-state entrant counts counties; an in-state entrant
  counts states, provinces, "DX" once, and counties).
- Tested: classification, both an out-of-state and an in-state hand-scored
  log, exchange validation.
- **Ambiguity (parties disagree, so these are configurable defaults):**
  points phone 1 / CW 2 / digital 2; multipliers counted once for the
  contest; dupe once per band per mode; "DX" counted as a single multiplier
  (no DXCC table). County abbreviations vary by state and are caller input.
  `exchange_ok` accepts any real location regardless of role, since whether
  out-of-state stations may work each other for points varies by party.

## Checks run (all passed)
- `cargo test -p contest --release` — 13 existing + 16 new + 1 in-place, 0 failed.
- `cargo test -p fdnet -p kmem --release` (the contest dependents) — 0 failed.
- `cargo clippy --workspace --all-targets --release -- -D warnings` — clean.
- `cargo build -p contest --release --target armv7a-none-eabihf` — builds;
  `fdnet`, `kmem`, `shackbox-ffi` build for ARM too.
- No FFI was touched (no C interface added), so no C tests and no `abi_guard`
  change. The fuzz test feeds 30,000 random strings to every new parser
  (no panic, no loop).

## Not done
- No FFI (`shackbox-ffi`) or firmware wiring; library only.
- No DXCC / prefix-to-entity-and-continent table (needed for the CQ WW
  country multiplier and the ARRL DX W/VE multiplier to be derived from a
  call; the laptop/firmware supplies entity labels from a lookup).
- No per-contest Cabrillo header presets beyond the CONTEST name (the caller
  fills the category fields); no log parser (Cabrillo is write-only; the
  round-trip test uses a small test reader).
