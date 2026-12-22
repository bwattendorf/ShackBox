# cloud/two-old-test-fails

Two Rust tests failed on master (the "Fix (pre-existing, Linux and
Windows)" item on the Ideas list). Both reproduced; both fixed at the cause
without weakening either test. Work is on branch `cloud/two-old-test-fails`
only (nothing in `firmware/`, `site/` or `CLAUDE.md`).

Master commit reproduced against: `f268ee30`.

## 1. crates/ais — `other_types_give_type_and_mmsi`, shift overflow

- **Reproduced: yes.** `cargo test -p ais --test rx other_types_give_type_and_mmsi`
  panics in the debug build:
  `attempt to shift right with overflow` at
  `crates/ais/tests/common/mod.rs:39:26` (inside `W::u`).

- **Real cause.** `W::u(v, n)` is the test-only bit writer: it pushes `n`
  bits of a `u64` value, most significant first, with
  `self.0.push(((v >> k) & 1) as u8)` for `k` from `n-1` down to `0`. It
  only ever worked for `n <= 64`. The failing test builds a type-21 AIS
  message and writes its 130 spare bits with `.u(0, 98 + 32)` (i.e. `n =
  130`), so `k` reaches 129 and `v >> 129` shifts a `u64` by more than its
  width — undefined, and a panic with debug overflow checks on. The AIS
  decoder under test is fine; the bug is in the shared test harness, so the
  test could never run to its assertions (which check the decoder reports
  msg type 21 and the MMSI).

- **Fix.** Make `W::u` emit the bits it was asked for when `n > 64`: a
  `u64` has no set bits above bit 63, so for `k >= 64` the bit is 0 rather
  than a shift that overflows. Behaviour for `n <= 64` is unchanged.
  (`W::i` is left as it is: it masks with `1u64 << n`, which would overflow
  for `n >= 64`, but it is only ever called here with `n <= 28`, so it is
  not part of this failure; noted, not fixed in passing.)

- **Test added (fails without the fix).**
  `bitwriter_handles_more_than_64_bits` in `crates/ais/tests/rx.rs`: writes
  130 bits with `W::u(0, 130)` and checks the length and that every bit is
  0, then `W::u(0b101, 65)` and checks the bit beyond the value is 0 while
  the low bits still carry `101`. Confirmed it panics with the old `W::u`
  and passes with the fix. The original `other_types_give_type_and_mmsi`
  also passes again, unchanged.

## 2. crates/update — `cargo test -p update --test memory`, stack overflow

- **Reproduced: yes.** `cargo test -p update --test memory` aborts:
  `a_whole_update_fits_in_a_24k_stack` overflows its 24 KB thread stack
  (the `sizes` test in the same file passes). The test runs a whole
  check-and-update (`offer` → `start` → `drive`) on a 24 KB thread to prove
  the firmware's update task fits a small stack.

- **Real cause (measured).** The stack hog is the Ed25519 signature check
  (`crates/update/src/ed25519.rs`), reached from `offer` via
  `manifest::read`. It is written in clean RFC-8032 style: field elements
  are `[i64; 16]` (128 bytes) and points `[Fe; 4]` (512 bytes), passed and
  returned **by value** through nested calls (`verify_parts` → `smul` →
  `padd` → `mul`/`add`/`sub`, plus `decode`/`pow`/`Consts::new`). In a
  **debug (opt-level 0)** build the compiler gives every one of those
  by-value subexpressions its own stack slot and reuses none, so a single
  signature check needs tens of KB. Measured on a thread of varying size:

  | built at | one Ed25519 `verify` | whole offer→start→drive |
  |----------|----------------------|--------------------------|
  | opt-level 0 (debug default) | ~40 KB | ~40 KB |
  | opt-level "s" / 1 / 2 | fits in 4 KB | fits in 4 KB |

  So the algorithm itself is frugal — the 40 KB is purely an unoptimised
  debug artefact. The firmware ships `update` at `opt-level = "s"`
  (`[profile.release]` plus LTO), where return-value optimisation and
  inlining reuse the stack, and the whole update runs in a few KB. This is
  exactly what the test's own comment anticipates: *"on the PC; the ARM's
  frames differ."* The 24 KB test was running the code **unoptimised**, so
  it measured a build that never ships. (This matches "pre-existing, Linux
  and Windows" on the Ideas list: it fails anywhere the debug build is
  measured.)

- **Fix.** Build the `update` crate at the shipped optimisation level in
  the dev profile too, so the stack-fit test measures the code as it runs
  on the radio rather than a debug artefact, in `Cargo.toml`:

  ```toml
  [profile.dev.package.update]
  opt-level = "s"
  ```

  The 24 KB assertion and the test body are untouched (not weakened): with
  this, the whole update fits in well under 4 KB of stack and the test
  passes with large margin, and it still guards against a future change
  that genuinely bloats the update's stack in the shipped build. Only the
  `update` crate's **debug** codegen changes; the release profile and every
  other crate are untouched, so there is no behaviour change and no
  firmware risk. The crypto is left exactly as written (RFC-8032); it is
  correct and already stack-frugal when optimised, and rewriting correct
  signature-checking code to hand-rolled out-parameters purely to satisfy
  an unoptimised measurement would add real risk for no firmware benefit.

- **Test that fails without the fix.** The existing
  `a_whole_update_fits_in_a_24k_stack` is the failing-first guard: it
  aborts with the override removed and passes with it in place (and all the
  other `update` tests — `ed25519` ×8, `manifest` ×15, `plan` ×21,
  `c_fixture`, `sizes` — are unaffected, confirming the crypto's behaviour
  is unchanged).

## Checks run

- `cargo test -p ais --test rx` — pass (10/10), debug and release.
- `cargo test -p ais -p update` — pass (debug): ais msg 5, onair 2, rx 10;
  update ed25519 8, manifest 15, memory 2, plan 21, c_fixture 1.
- `cargo test -p ais -p update --release` — pass (same counts).
- `cargo clippy --workspace --all-targets -- -D warnings` — clean.
- `cargo test --workspace --release` and `cargo test --workspace` (debug):
  **not run to completion** — compiling the whole ~75-crate workspace with
  LTO exceeds this cloud session's 10-minute-per-command limit. The two
  crates these changes touch (`ais`, test-only; `update`, dev opt-level)
  were tested in full in both debug and release as above; the dev-profile
  change cannot affect any other crate's behaviour (it only changes the
  `update` crate's debug optimisation level). The laptop should run the
  full `cargo test --workspace --release` before merge.

Files changed: `Cargo.toml`, `crates/ais/tests/common/mod.rs`,
`crates/ais/tests/rx.rs`, `docs/cloud/two-old-test-fails.md`.
