# cloud/b4-log-rules: the award-rules engine (crates/needed)

Branch `cloud/b4-log-rules`, from `origin/beta4`. A **library only** (no
firmware code): `crates/needed`, plus a C interface in `crates/shackbox-ffi`
(`needed_if.rs` and `include/shackbox_needed.h`). Nothing transmits; there is
no network code; it only reads the log and reports. **Not tried on a radio.**

## What it does

One place that knows which contact counts for which award and why not, and
answers "is this station needed?" with a reason.

- **`rule`** — a rule table, as data: one `Rule` row per award and variant
  (32 in all), carrying the unit, the bands and modes that count, the days,
  the confirmations accepted, the location circle, cross-band/ship/aircraft
  rules, current-entities-only, and whether the rules were **checked** against
  the sponsor's published rules. Checked: DXCC (Mixed, CW, Phone, Digital,
  Satellite, Challenge, 5-band), WAS (Mixed, CW, Phone, Digital, RTTY,
  Satellite, Triple Play, America 250, 5-band), VUCC, FFMA, WAC (Phone, CW,
  Digital, Image, Satellite), POTA (hunter, activator), SOTA (chaser,
  activator), WWFF. Not checked (strict defaults, direct only, no 60 m):
  WAZ, WPX, IOTA, USA-CA.
- **`classify`** — the stateless `classify(contact, rule, want)`: `Counts`,
  or `DoesNotCount(reason)` with exactly one reason. Reason codes are stable
  numbers (the firmware supplies the Japanese text; English text is in
  `reason.rs`): via repeater; via hotspot/reflector/internet link; digital
  voice is Phone not Digital; 60 m; satellite only for the satellite award;
  HF (VUCC/FFMA start at 6 m); band not in award; before/after the award's
  day; confirmation not accepted; outside the location circle; ship or
  aircraft; cross-band; cross-mode; state not known; not this award's unit;
  **mode not in award** (added beyond the order's sixteen — a plain
  mode-variant mismatch, e.g. a CW contact against the Phone award — and
  `bad contact`). All are documented in `reason.rs` and
  `include/shackbox_needed.h`.
- **`store`** — a compact record of worked and confirmed units per award
  slot in caller-lent memory. DXCC, WAS, WAC and WAZ use a `unit × slot` bit
  grid (slot 0 = any, four mode classes, then band slots) for worked and for
  confirmed, so "new", "new on this band" and "new on this mode" are bit
  reads. VUCC/FFMA grids, POTA/SOTA references, IOTA groups and WPX prefixes
  are fixed-capacity lists; a list that fills sets `full`, and a "needed?"
  question against a full list then reads as already held, never a false
  "new". Saved and loaded as bytes with a magic, a version, the **log id**
  the store is good through, and a **CRC-32**; a bad magic, version, length
  or CRC leaves the store unchanged.
- **`evaluate`** — `evaluate(candidate, on)`: for the awards that are on,
  the one flag to show (highest-priority first: new entity; new zone or
  continent; new state; new entity on band or mode; new state on band or
  mode; new grid; new IOTA; new reference; new prefix; **maybe state**;
  worked-not-confirmed; wanted call) and how many more apply. A candidate
  with an uncertain state yields only "maybe new" for its possible states,
  never the definite "new state" flag. `status(contact, award)` gives the
  per-award standing (does-not-count / new / new-on-band / new-on-mode /
  new-on-band-and-mode / worked-not-confirmed / confirmed).
- **`awardsfile`** — reads an AWARDS.TXT (one line per award: a family
  keyword, `ON`/`OFF`, then variants; `ON` with no variants means the whole
  family) into the on-set. A missing or damaged file never fails; it turns
  on whatever lines read cleanly.

## The rules it encodes (each sponsor's published rules, read 2026-12-25)

- Digital voice (D-STAR, DMR, C4FM/YSF, M17, FreeDV, P25, NXDN) is **Phone**,
  never Digital, for DXCC, WAS, WAC and LoTW mode groups.
- A contact through a land repeater (PROP_MODE RPT), hotspot, reflector,
  EchoLink, IRLP or any internet link (INTERNET/ECH/IRL) counts for no award.
- Satellite (PROP_MODE SAT): for DXCC/WAS/VUCC/WAC it counts only for the
  Satellite variant; for POTA/SOTA it is an ordinary valid contact; for FFMA
  it does not count.
- 60 m counts for no ARRL award (DXCC and variants, WAS, Challenge, 5-band,
  Triple Play, America 250); POTA does not exclude it.
- DXCC: CW from 1975-01-01, Satellite from 1965-03-01, otherwise from
  1945-11-15; land stations only; LoTW or card (not eQSL); Challenge current
  entities only.
- WAS: DC folds into Maryland; all contacts within 50 miles of each other;
  Triple Play (from 2009-01-01) and America 250 (2026 only) are LoTW only;
  land stations only.
- VUCC: 6 m and up, and satellite; from 1983-01-01; no cross-band except
  satellite; maritime mobile counts, aeronautical mobile does not; within
  200 km. FFMA: 6 m only, no repeater or satellite.
- WAC: Phone includes digital voice; CW; Digital; Image (SSTV); Satellite;
  band endorsements except 60 m.
- POTA/SOTA/WWFF: no terrestrial repeaters/relays; satellite allowed; the
  contact itself is the credit (no QSL needed).

## Files

- `crates/needed/` — `Cargo.toml`, `src/{lib,reason,mode,geo,rule,classify,store,evaluate,awardsfile}.rs`,
  `tests/{classify,evaluate}.rs`.
- `crates/shackbox-ffi/src/needed_if.rs`, `crates/shackbox-ffi/include/shackbox_needed.h`,
  `crates/shackbox-ffi/tests/needed_e2e.rs`.
- Shared lists (one "Register NEEDED" commit): root `Cargo.toml` members and
  `Cargo.lock`; `crates/shackbox-ffi/Cargo.toml` (the `needed` dep);
  `crates/shackbox-ffi/src/lib.rs` (`pub mod needed_if;`). No firmware shared
  list (sd_paths, card_folders, tiles, menus, icons, page numbers, languages,
  simulator page list) was touched: this item adds no firmware code or page.

## Memory and size (measured on the host x86-64)

- `size_of::<Needed>()` = **29,552 bytes** (~28.9 kB), under the 40 kB target,
  with 512 VUCC grids, 512 FFMA grids, 1024 references, 128 IOTA groups and
  128 WPX prefixes. `Needed::max_bytes()` (the save buffer) = 29,438 bytes; a
  store with a handful of contacts saves ~4.2 kB (the two bit arrays are the
  fixed part; the lists serialize only used entries).
- `crates/needed` adds no static state. No `RAM_MARGIN` or stack margin was
  touched. The ARM firmware's APP.BIN still links (see below); no ARM RAM or
  stack figure was measured on a radio.

## Test results

Run on the last commit (`26f925ee`), host x86-64:

- `cargo test -p needed` — **58 passed, 0 failed** (14 lib + 37 classify rows
  + 7 evaluate/store, incl. row 38 maybe-state, save/load round-trip, a
  refused corrupt/truncated store, a full store that never says a false new,
  flag priority, worked→confirmed only by an accepted confirmation, and
  10,000 random candidates with no panic). Also passes under `--release`.
- `cargo test -p shackbox-ffi --test needed_e2e` — **5 passed, 0 failed**
  (classify + reason text, work/add/status/evaluate/save/load, AWARDS.TXT
  on-mask, award count/checked, bad work area).
- `cargo clippy -p needed --all-targets -- -D warnings` — clean.
- `cargo clippy -p shackbox-ffi -- -D warnings` — clean (needed_if).
- `cargo fmt --check` — clean (whole workspace).
- `cargo build -p needed --target armv7a-none-eabihf --release` — builds
  (no_std, no heap, firmware-clean).
- One `evaluate()` on the host: ~4.3 µs (release) / ~48 µs (debug), 200k
  reps. Not measured on the radio.

Firmware checks (host), on the last commit:

- `make -C firmware/src test` — `test_tx_paths` **52,203 checks, 0 failed**
  (stays strict; this item adds no transmit path), `test_stack_depth.py`
  **105 checks, 0 failed**. The suite reports **77 pre-existing failures**
  (test_fat 57, test_transfer 15, test_replay 1, test_meter_draw,
  test_layout_mem, test_card_check, test_bug_report) — **identical on a clean
  `origin/beta4` worktree** (same 3,062,241 checks / 77 failed), so they are
  WIP on beta4, not from this work; firmware never references `crates/needed`.
- Simulator all-pages test (`test_sim_all_pages.py`, after `make -C src sim`)
  — **1,150 checks, 0 failed** (no page added).
- `python3 firmware/build.py` — BOOT.BIN and **APP.BIN link** with our
  `libshackbox_modes.a` (ARM) built from `crates/shackbox-ffi`; the archive
  holds the 19 `sbx_needed_*` symbols. The run then fails only at
  `build_dsp` (the SHARC g21k toolchain bootstraps from source and needs
  32-bit libc headers that are not installed in this cloud environment); no
  DSP/SHARC code was touched, so DSPPROG.BIN is unchanged from beta4.

## What was NOT tested / not done

- **Not on a radio** at all (cloud session).
- **`cargo test --workspace --release`** and the **full `cargo test -p
  shackbox-ffi`** and **workspace `cargo clippy -D warnings`** did not
  complete within this environment's 10-minute per-command limit (the
  workspace is ~90 crates and the ffi crate links a 120 MB staticlib). The
  two crates this work touches (`needed`, `shackbox-ffi`) were tested and
  linted on their own, as above; the other crates are unmodified.
- **WWFF** and **USA-CA** have rule rows but the shared `AwardQso` has no
  WWFF reference or US-county field, so their units are never credited here
  (classify still fails them for relay/band/etc.). Noted for whoever adds
  those fields.
- **FFMA**'s path/band/satellite rules are checked, but the specific list of
  488 contiguous-US grids is not bundled, so FFMA membership is not enforced
  (any valid 6 m grid counts). A grid→state table for the "maybe state"
  feature is the caller's to supply (the candidate carries the possibilities).
- **DXCC Digital vs image (SSTV)**: left open per the order; the Digital row
  counts DATA only, so an SSTV contact does not count as DXCC Digital (and is
  not asserted either way).
- No `sbx_needed_*` caller exists in the firmware yet; the FFI is dead-code
  until a page or the AWARDS app calls it. The ARM link proves it compiles
  and links.

## Steps to test it on the radio (for whoever wires it in)

1. Build a card with APP.BIN that calls `sbx_needed_work_init` into a ~30 kB
   lent buffer, streams the log through `sbx_needed_add` (each contact once),
   and reads `sbx_needed_read_awards` from the card's AWARDS.TXT for the mask.
2. On a decoded station, call `sbx_needed_evaluate` and show the flag; check
   the English/Japanese text of each reason/flag/status number on screen.
3. `sbx_needed_save` to the card and `sbx_needed_load` back after a restart;
   confirm the log id and the statuses survive, and that a corrupted file is
   refused (the store stays as it was).
4. Measure the store's RAM, one `evaluate()` time, and a full-log replay time
   on the radio.
