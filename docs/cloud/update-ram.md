# cloud/update-ram: RAM for the online-update planner (library only)

Built by a cloud session on 2026-12-22 with no radio, from the
"Online update over Wi-Fi" item and docs/cloud/online-update.md. The
radio side (docs/cloud/online-update.md "What was NOT done") needs the
planner's ~5.5 kB of program RAM only while the update page is open, not
for the whole run of the firmware. Work in `crates/update` and
`crates/shackbox-ffi` only; no firmware, no site, no network, no card
writes. PC-tested only; not merged (Bruce's laptop reviews and merges).

## (a) The planner moved to caller-lent memory

Before, `crates/shackbox-ffi/src/update_if.rs` kept the whole planner in a
static (`UnsafeCell<Option<Planner>>`), plus a 2-byte static for the last
manifest error line. In the ARM static library (before the firmware's
link) those were, by `nm --size-sort -S`:

| symbol              | section | bytes before | bytes after |
|---------------------|---------|-------------:|------------:|
| `update_if::ST`     | `.data` |         5496 |           0 |
| `update_if::LINE`   | `.bss`  |            2 |           0 |

So **5496 bytes of `.data` and 2 bytes of `.bss` no longer sit in the
library's static image.** `nm` on the rebuilt `libshackbox_modes` ARM
rlib shows no `update_if` data or bss symbol at all.

The planner now lives in memory the caller lends, the same pattern as the
weather and winlink FFI (`crates/shackbox-ffi/src/work.rs`): the firmware
takes `sbx_upd_work_size()` bytes from its heap while the update page is
open, calls `sbx_upd_work_init`, then the `*_in` calls on that pointer,
then `sbx_upd_work_done` before it frees the memory. Nothing of the
planner is linked into a static when the program calls only these.

`sbx_upd_work_size()` is **5527 bytes** (host build; the firmware reads
the real figure on the target at run time): the `Option<Planner>` (the
planner is 5504 bytes, `crates/update/tests/memory.rs`), the 2-byte error
line, a 4-byte tag and room to align the state anywhere in the lent
memory.

### The C interface (shackbox_update.h)

Every call that touches the planner takes the `work` pointer first and
gained an `_in` suffix (`sbx_upd_init_in`, `sbx_upd_offer_in`,
`sbx_upd_next_in`, `sbx_upd_done_in`, ...), matching weather's `*_in`
convention. New lifecycle calls: `sbx_upd_work_size`, `sbx_upd_work_init`,
`sbx_upd_work_done`. `sbx_upd_ed25519_verify` stays stateless (no work
area). The old single-global entry points are gone; a caller that passes a
null or never-initialised `work`, or calls before `sbx_upd_init_in` has
built the planner, gets `-10` (or the query call's safe default), never a
crash.

## (b) Code size: opt-level "z" tried and rejected

The `update` crate's code is 22770 bytes of `.text` in the ARM rlib, at
the workspace release default `opt-level = "s"`. It is unchanged by this
branch: **no `.text` shrink landed.**

`opt-level = "z"` for the crate was tried and **rejected**: it overflows
the 24 kB task stack that `crates/update/tests/memory.rs`
(`a_whole_update_fits_in_a_24k_stack`) guards. Size optimisation enlarges
the planner's stack frames, and the firmware runs the whole update inside
a bounded task stack, so that guard must hold. The test passes without the
change and aborts with it, so the crate stays at `"s"` (already the
smaller of the two size settings the workspace uses). No dead code was
found to remove (clippy is clean, the `sign` feature is already cfg-gated
out of the firmware build), so there was no safe `.text` win to take
without weakening a test.

The real RAM saving on this branch is part (a): 5496 bytes of `.data` and
2 bytes of `.bss` out of the static image, lent from the heap instead.

## Tests

All ran and pass on this branch:

- `cargo test -p update --release`: 46 tests across five files (ed25519,
  manifest, plan, memory, c_fixture), 0 failed. In particular
  `tests/memory.rs::a_whole_update_fits_in_a_24k_stack` still passes
  (not weakened).
- New lent-memory checks in the C host test
  (`crates/shackbox-ffi/c/test_update.c`, built against the host
  `libshackbox_modes.a` and run): `sbx_upd_work_init` refuses a buffer
  smaller than `sbx_upd_work_size()` (-2) and a NULL buffer (-1);
  `sbx_upd_work_done` on a never-initialised buffer does not crash; calls
  before `sbx_upd_init_in` return -10 or the safe default; a whole
  init/offer/start/download/swap round-trip through the work area; after
  `sbx_upd_work_done` the area is refused (-10) and a second `work_done`
  is harmless. Prints `test_update: ok`.
- `cargo test -p shackbox-ffi --lib`: 163 tests, including
  `abi_guard::no_float_arguments_or_returns` (which scans `update_if.rs`:
  the new API passes `void*` and integers only, no floats).
- `cargo test -p shackbox-sign --test c_path`: the sign tool's manifest
  through the work-based C path, updated to the new API, passes.
- `cargo clippy --workspace --all-targets -- -D warnings`: clean (the
  `tools/shackbox-sign` test and its lib doc comment were updated to the
  renamed symbols so the workspace still builds).
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:
  builds; the size figures above are from this build.

## Not done / not tested

- The full `cargo test --workspace --release` did not finish inside this
  session's time budget (the workspace's DSP crates are heavy). The crates
  this branch changes (`update`, `shackbox-ffi`, `shackbox-sign`) were all
  run on their own and pass. A pre-existing, unrelated failure is noted in
  the repo's Ideas list (`crates/ais` test helper shift overflow); this
  branch does not touch it.
- `make -C crates/shackbox-ffi/c test` as a whole needs an Open705 clone
  for the other mode tests; `test_update` was built and run on its own
  against the host staticlib (no Open705 needed) and passes.
- Nothing ran on a radio. The firmware that drives `crates/update` (the
  radio-side update module) must be changed to call the work-based API:
  take `sbx_upd_work_size()` from the heap when the update page opens,
  `sbx_upd_work_init`, `sbx_upd_init_in` with the trusted keys, the `*_in`
  calls, and `sbx_upd_work_done` when the page closes. That firmware work
  is out of this branch's scope.
