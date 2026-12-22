# cloud/skim-alert: CW-skimmer DX alerts and ranked worklist

Branch `cloud/skim-alert`, started 2026-12-22 by a cloud session. New
module `crates/skimmer/src/alert.rs` and its C interface
(`crates/shackbox-ffi/src/skimalert_if.rs`, `include/shackbox_skimalert.h`,
`sbx_skimalert_*`). PC-tested only (synthetic spot streams); **never on a
radio**.

This is part (2) of the "CWK 1.6 by IZ0JNY" idea in CLAUDE.md: ShackBox's
**own** CW skimmer gets a DX alert and a "next one" worklist. Nothing was
read or copied from CWK or any other vendor's software; only the public
feature description in CLAUDE.md was used. The behaviour here is our own.

## What it does

The skimmer (`crates/skimmer`, `shackbox_skim.h`) turns received CW into
spots: callsign, audio offset, SNR estimate, speed, time. This module takes
a stream of such spots and produces two things, and **only ever suggests**
— it never tunes the radio and never keys it (receive/decode logic only; it
returns a suggestion, the operator does the tuning):

1. **DX alerts** (`Alert::feed` / `sbx_skimalert_feed`):
   - a **watch-list** hit — the decoded call is on a wanted-call list
     (`watch_add`, upper-cased, case-folded match);
   - a **new DXCC entity** — the call's entity is not yet worked. The entity
     code comes from [`crates/awards`] (see below). The set of entities
     already worked is seeded by the caller (`mark_worked`, e.g. from the
     logbook / awards tracker); an entity not in that set is "new".
   - A watched call wins over a new-entity (one alert per spot).
2. **A ranked worklist** of the strongest and freshest signals
   (`rank_entry`, `next`, `reset_visited`):
   - each entry scores higher the louder and the more recent it is
     (`score = snr_dB − 0.5·age_seconds`, a tunable rate);
   - `next` returns the best entry not visited yet and marks it visited, so
     repeated calls step down the list; hearing a station again un-visits
     it (it is fresh) so it returns to the top;
   - when the list (16 entries) is full, a newcomer replaces the weakest
     only if it scores higher, so the best 16 are kept.

**Rate limiting** (`set_window_ms`, default 10 minutes; 0 turns it off): the
same call does not raise a watch alert again, and the same entity does not
raise a new-one alert again, within the window. Ranking is never rate
limited.

## How crates/awards is used (the DXCC lookup)

`crates/awards` was already on **master** (not only on `cloud/awards`), so
this branch uses it as-is; nothing was merged in. The call → DXCC entity
lookup is `awards::table::PrefixTable::lookup` (the operator's own prefix
table; ShackBox ships no third-party table).

- The core `Alert::feed(sig, dxcc)` takes an already-resolved entity code,
  so the logic is fully testable with made-up entity numbers and no table.
- The convenience `Alert::feed_lookup(sig, &PrefixTable)` resolves the call
  with the awards table and then feeds (entity 0 when the table cannot place
  the call — it still ranks and can still raise a watch alert). A test
  (`feed_lookup_uses_awards_table`) builds a small made-up two-entity table
  (VE* → Canada 1, W* → USA 291) and proves end-to-end resolution + new-one
  detection.
- At the C level, `sbx_skimalert_feed` takes the entity code directly: the
  firmware resolves the call with `sbx_awards_lookup` (awards_if) and passes
  the entity in (0 if not resolvable). So the FFI stays decoupled from the
  awards work area; the Rust crate holds the awards integration and its test.

`crates/skimmer` now depends on `crates/awards` (which depends on
`crates/logbook`); all are `no_std`, allocation-free, and build for
`armv7a-none-eabihf`.

## API

Rust: `skimmer::alert::{Alert, Signal, AlertInfo, Ranked, AlertKind}` plus
`watch_add/watch_clear/is_watched`, `mark_worked/clear_worked/is_worked`,
`set_window_ms`, `feed`, `feed_lookup`, `rank_len/rank_entry/next/
reset_visited`, `reset`.

C (`shackbox_skimalert.h`): `sbx_skimalert_feed`, `_next`, `_ranked`,
`_rank_len`, `_reset_visited`, `_watch_add/_watch_clear/_watch_len`,
`_mark_worked/_clear_worked`, `_set_window_ms`, `_reset`. Integers and
pointers only — offsets in tenths of Hz, SNR in tenths of dB, speed in
tenths of WPM (no float across the C ABI; `abi_guard` checks it). The engine
is a static (one task), a few kB of `.bss`.

## Tested

PC only, synthetic spot streams, made-up calls (W1BAW is Bruce's own; no
real grid):

- `crates/skimmer/tests/alert.rs` (12 tests): watch-list hit (and
  case-fold), watch_add rejects empty / too-long / duplicate, new-entity
  detection (worked vs new, entity 0 never a new-one), watch beats
  new-entity, the rate-limit window (per-call for watch, per-entity for
  new-one; window 0 never limits), ranking order by strength and by
  freshness, `next` walking and not repeating + un-visit on re-hearing,
  full-list keeps the best / drops a weak newcomer, empty & sparse stream,
  `reset` keeps config and clears session, and `feed_lookup` through a
  made-up awards prefix table.
- `crates/shackbox-ffi/src/skimalert_if.rs` unit tests (4): watch + new
  entity through C with the tenths conversions, `next`/`ranked` through C,
  NULL/bad arguments, struct layout matches the header. Plus the shared
  `abi_guard` (no float across the C ABI).
- `crates/shackbox-ffi/c/test_skimalert.c`: the same path a C caller takes
  (watch, new entity, rate-limit window, ranked order, `next` walk,
  NULL/bad args, struct layout). Built and run against the release
  `libshackbox_modes.a`.

Checks run on this branch (all passed):

- `cargo test -p skimmer -p awards` (debug and `--release`): skimmer 12 +
  13, awards suites — 0 failed.
- `cargo test -p shackbox-ffi --lib` (debug and `--release`): 167 passed,
  0 failed (includes the 4 new tests and `abi_guard`).
- `cargo clippy --workspace --all-targets -- -D warnings`: clean.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`: ok.
- C test: `make -C crates/shackbox-ffi/c test_skim test_skimalert` builds
  and both run "all passed".

Not run on this branch: the **full** `make -C crates/shackbox-ffi/c test`
(it needs an Open705 clone for `modes.h`, which is not present in this
container; `test_skim` and `test_skimalert` need no Open705 header and both
pass), and the full `cargo test --workspace --release` to completion (the
workspace is large and the single release build timed out here; the touched
crates were tested in release instead — skimmer, awards, shackbox-ffi lib).

## Not done / for the laptop and the radio

- No firmware wiring: the CW/skimmer page does not yet call `sbx_skimalert_*`
  with its spots, seed the worked set from the awards tracker/logbook, show
  the alerts or offer the "next" worklist. That is firmware work (the cloud
  session does not touch `firmware/`).
- The ranking weight (0.5 dB/s freshness decay) and the default 10-minute
  window are first guesses; tune them against real on-air skimmer output.
- `optionally a new grid/state`: not built. The awards table gives DXCC,
  CQ/ITU zones and (with the full tracker) state/grid, but the alert engine
  only tracks DXCC entities here to stay small and self-contained. A new-
  state alert could be added the same way (a worked-states set) if wanted.
- Nothing ran on a radio, and the input has never been real decoded CW from
  the skimmer on the air — only synthetic spot streams.
