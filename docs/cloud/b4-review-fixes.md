# Second-look review: the digipeater and Wi-Fi-roots fix branches

Branch `cloud/b4-review-fixes`, off `cloud/b4-rc`. **Report only; no code was
changed on this branch** (the only new file is this report). Two fix branches
were checked against their first-review findings, the fixes were verified by
taking each one out and running its test, and each branch was trial-merged into
a throwaway copy of `cloud/b4-rc`.

**Nothing here was tried on a radio.** There is no IC-705, no SimpleLink Wi-Fi
module and no real TLS endpoint in this machine; every "real module" or
on-the-air statement below is from reading the code, the host tests, or TI's
documentation, not a measured radio result.

Toolchain present (same as the first reviews): host `gcc` 13, `python3` 3.13,
`cargo` 1.97. **Absent: `arm-none-eabi-gcc`, `mkfs.vfat`.** So the ARM build
(`python3 firmware/build.py`), ARM RAM/stack/code-size, the FAT/card suites and
the simulator all-pages test were **not** run here. A check that did not run is
not a pass; the "What did NOT run" section lists them.

How the host tests were run: each `tests/test_NAME.c` was built with the same
flags `firmware/src/Makefile`'s `test` target uses for it (no prebuilt
`libshackbox_modes.a`, so the APRS test uses `-DAPRS_FAKE_LIB`, as both first
reviews did) and run from `firmware/src/build/test` so its relative fixture
paths (`../../ui/lang/ja.txt`) resolve. The SimpleLink headers the roots test
needs were fetched at the pinned SHA from `zephyrproject-rtos/hal_ti` exactly as
the Makefile fetches them.

---

## A. `cloud/b4-digi-fix` vs `docs/cloud/b4-review-digi.md`

`cloud/b4-digi-fix` = `cloud/b4-aprs-tx` (`13d7f99`, the reviewed commit) + five
commits: M1 (`9b9bd7b6`), L3 (`14bd101a`), L4 (`07a66670`), L2 (`db00e7f8`,
doc + guard), and the branch report (`cf3c1c6c`). The first review found **no
Critical or High** defect; these address its M1, L3, L4 and (by decision) L2.

`firmware/src/drivers/tx_guard.c` and `tx_guard.h` are **byte-for-byte
unchanged** vs `cloud/b4-aprs-tx` (`git diff` empty); the power cap, SWR trip,
PA protection, band plan, watchdog, Transmit-OFF-at-power-on and `RAM_MARGIN`
are untouched. `firmware/tools/test_tx_paths.py` is not touched by the fix
commits and still passes (53433 checks, 0 failed on the branch; 0 failed in the
merge, below). `test_stack_depth.py` 105/0 on the branch.

Verified counts match the branch report: `test_aprs_tx` 404/0 (fixed),
`cargo test -p aprs --test digi` 7/0, `test_tx_paths` 53433/0,
`test_stack_depth` 105/0.

### M1 — listen before transmit — **FIXED (correct); test fails first ✓**
`firmware/src/app/aprs_digi.c:130` adds `&& !radio.squelch_open` to the key-up
condition, and `firmware/src/app/aprs_tx.c:310` adds `|| radio.squelch_open` to
`timer_send()`'s busy test, so the app checks the live FM channel-busy reading
(`radio.squelch_open`, `drivers/radio.h:64`) in its own request path **before**
`gen_tx_start` keys the carrier, instead of relying on the library's later
`channel_busy()` in the voc task or on the user's optional Busy-Channel Lockout.
A busy channel holds the pending frame / defers the due beacon — it is not
dropped. The field exists and is readable from the VFP task; no `tx_guard`
change; purely an extra gate ahead of the unchanged guard.

Fails-first (verified by me): reverting the M1 source in `aprs_digi.c` /
`aprs_tx.c` while keeping the new tests makes the 5 M1 checks in `digi_busy()`
and `smart_busy()` fail (`test_aprs_tx`); with the fix, 404/0. Confirmed real,
not test setup.

Residual (not a defect, worth Bruce's bench eye): the check and the key-up are
still in the same poll tick, so a one-tick window remains if a station comes up
in those microseconds — far smaller than before, and conservative (it defers,
never drops). Bench step 11/M1 in the first review (hold the channel busy at the
moment of the repeat, watch the SDR) is the one that settles it on a radio.

Scope note: the same change also makes the **timed** beacon (not only the
SmartBeacon) defer on a busy channel. That is disclosed in the branch report and
is safe (more polite, CSMA-like; deferred, never dropped), but it is a small
behaviour change to the timed beacon beyond M1's wording — flagged so it is a
conscious choice. Bruce should confirm on the bench that a squelch set/stuck
open (noise) correctly holds every beacon/repeat rather than being a surprise.

### L3 — duplicate ring 24 → 64 — **FIXED (correct); test fails first ✓**
`crates/aprs/src/digi.rs:30` `const DUPES: usize = 64` (was 24; +512 B in the
single static `Digipeater`). Fails-first (verified): setting it back to 24 makes
`the_duplicate_ring_keeps_a_busy_channels_frames_for_the_whole_window`
(`crates/aprs/tests/digi.rs`) panic ("the ring is too small"); at 64, 7/0.
Real. The ARM `.bss` cost (+~320–512 B) was **not** measured (no ARM build).

### L4 — status shows watchdog suspension — **FIXED (correct, cosmetic); test fails first ✓**
`firmware/src/app/aprs_digi.c:136` (`aprs_digi_status`) appends
", waiting for operator" once `tx_guard_idle_ms() >= tx_guard_auto_min()*60000`.
Read-only `tx_guard` calls; no `tx_guard` change. Fails-first (verified):
reversing only the `aprs_digi.c` hunk of the L4 commit (M1 kept, L4 test kept)
makes `digi_watchdog_status()` fail 1 check (line ~1131); with the fix, 404/0.
It is only the display — keying is still gated by `tx_guard`'s `TXG_NO_OPERATOR`
regardless — and it does not change the fact (first review's L4) that any key
re-arms the watchdog; the branch report says so. Minor: if `tx_guard_auto_min()`
were ever 0 the suffix would always show, but Auto TX minutes is 1..60, so this
cannot happen today.

### L2 — no minimum gap between repeats — **LEFT UNFIXED in code (deliberate), documented + guarded. Correct, and acceptable here.**
The `TXG_SRC_DIGI` rule row (`firmware/src/drivers/tx_guard.c:676`) is
`{ key_s 5, tries 0, per_hour 30, gap_s 0 }`. Changing `gap_s` is a `tx_guard`
edit, which this branch must not make, and the first review frames gap_s = 0 as
a deliberate choice (a digipeater should repeat promptly), so the branch
correctly leaves the behaviour exactly as it was and instead (a) documents the
decision in `firmware/docs/TX_WATCHDOG.md` and (b) adds `digi_rate_bound()` to
`test_aprs_tx`. The branch report is honest that this is a **regression guard,
not a failing-first test** (it passes before and after); I confirmed it is
non-vacuous — it asserts the real rule invariants (`per_hour <= 30`,
`key_s <= 5`, `per_hour*key_s <= 150`, `APRS_TX_ASK_S < key_s`), so it would
fail if someone widened the DIGI budget.

**Is gap_s = 0 acceptable while the app stays bench-locked and off by default?
Yes.** The per-hour budget (30) and 5 s key-down, enforced by the **unchanged**
`tx_guard`, bound the digipeater's duty to <=150 s/hour (~4 %) whatever the
traffic; the library holds one pending frame at a time (no queue); the 30 s dupe
ring (now 64) stops repeating the same frame; M1's listen-before-transmit means
each repeat is gated on a clear channel; and the operator watchdog stops it after
Auto TX minutes. It is bench-locked (`GEN_TX_BENCH_*` = 0) and OFF at every
power-on, so nothing keys until Bruce's bench check and an operator turns it on.
The only thing gap_s = 0 permits is a short burst of up to 30 prompt repeats in
busy traffic before the hourly budget is spent — standard digipeater behaviour,
capped, and each still channel-checked. Rate smoothing (a non-zero gap) is a
conscious owner decision for later, made via the one `gap_s` edit the doc names;
it is not needed for safety at the bench/beta stage.

### Findings the fix did not claim to address (not regressions)
L5 (SmartBeacon fixed car defaults, no on-radio tuning) and L6 (no separate
periodic ID beacon) from the first review are not touched; both are
ergonomic / operator-ID considerations the first review flagged for later, not
code defects. M1's status/stop clarity beyond the display (first review's L4
second half) is unchanged by design.

### New problems looked for in A
- No new transmit path; no `tx_guard`/limit/bench-lock/band-plan change (diff
  empty). `test_tx_paths` and `test_stack_depth` pass.
- M1's `radio.squelch_open` gate could make the digipeater/beacon never key if
  the squelch is held open (noise, or squelch set too open). This is correct,
  conservative behaviour (do not transmit over a busy/noisy channel), not a
  defect, but it is a real operational dependency — noted for the bench.
- Minor doc nit (not a code issue): `firmware/docs/TX_WATCHDOG.md` still has a
  table row calling the APRS digipeater "not in the firmware" (line ~57) while
  the same file's rule table (line ~212) and the new L2 note treat it as built.
  Stale line; worth a one-line fix when the doc is next touched.

---

## B. `cloud/b4-roots-fix` vs `docs/cloud/b4-review-roots.md`

`cloud/b4-roots-fix` = `cloud/b4-wifi-roots` (`f294b125`, the reviewed commit) +
three commits: M1 (`c44ac811`), M2 (`da56a8b2`), and the branch report
(`61e9c481`). The first review found **no Critical or High**; the branch fixes
its two Medium findings M1 and M2 (M2 also resolves L1) and writes a plan only
for M3. `firmware/src/wifi/tcp_stream.c` is **unchanged** by the fix (`git diff`
empty vs `b4-wifi-roots`); no `tx_guard`, power, band-plan or stack change; the
feature ships OFF and adds no transmit path. `test_tx_paths` 52291/0 and
`test_stack_depth` 105/0 on the branch (verified).

Verified counts match the branch report: `test_wifi_roots` 75/0 with
`-DWIFI_ROOTS_EMBED`, 65/0 without; `wifi_roots.c` compiles with `-Wall
-Wextra` and 0 warnings in my build.

### M1 — accept a root whose EOF probe errors — **FIXED (correct); test fails first ✓**
`firmware/src/wifi/wifi_roots.c:165` changes the end-of-file probe from
`sl_FsRead(...) != 0` to `> 0`. This is sound: by this point the loop has
already read and byte-compared all `der_len` bytes, so the probe only asks "is
there a byte past the end?"; 0 (EOF) or a negative error both mean "nothing
there", and only a **positive** count means the stored file is longer (still
rejected and rewritten). The length check stays exactly as strong while
tolerating a module that returns `SL_ERROR_FS_OFFSET_OUT_OF_RANGE` at the
exact-EOF offset. Fails-first (verified): restoring `!= 0` makes
`t_eof_returns_error` (scripted `read_eof_err`) fail 6 checks — the root is
never marked present, `wifi_roots_ca_for_host` returns null; with the fix,
75/0. Real. The real `sl_FsRead`-past-EOF return value is still **unproven
without the module** (bench step 3).

### M2 — abort a failed/short write so the old copy stands — **FIXED (correct, also fixes L1); test fails first ✓**
`firmware/src/wifi/wifi_roots.c` `write_root()`: on `w != der_len` (write error
or short write) it now closes with the abort signature
(`sl_FsClose(h, 0, &WIFI_ROOTS_ABORT_SIG='A', 1)`), discarding the staged
fail-safe file so the module keeps its previous good copy; only a full write is
committed with a normal close. I independently confirmed the `'A'` / length-1
abort convention is real in TI's fetched `fs.h` (line 372: "Call the fs_Close
with signature = 'A' signature len = 1 for activating an abort action"). Writes
stay bounded to the compile-time `der_len`. Fails-first (verified): reversing
only the M2 source hunk (M1 and the M2 test kept) makes `t_short_write_keeps_old`
fail 3 checks — the old copy is replaced by a 2-byte partial and other roots
hold committed partials; with the fix, 75/0. Real. The real
`SL_FS_CREATE_FAILSAFE` roll-back on abort/short write is **unproven without the
module** (bench step 5).

### M3 — bad cert must stop every client — **NOT FIXED (plan only); correct, and the plan is sound**
This is the right call: M3 is a design/expectation gap, and closing it is an
owner-gated change in the one shared point `firmware/src/wifi/tcp_stream.c`
(wire the CA-file attach in `begin()`, and switch the two `TCP_STREAM_TLS_UNCHECKED`
callers — WEATHER `wx_fetch.c:114`, the online update `upd_net.c:201` — to
strict, or document the update rests on its Ed25519-signed manifest). The branch
leaves `tcp_stream.c` untouched (verified) and documents the plan and the
per-client table accurately. Not a code defect; nothing to fix on this branch.
M4 (clock must be set to verify) and L2–L5 are acknowledged and out of scope;
L1 is subsumed by M2.

### New problems looked for in B
None found. Both fixes are bounded, fail-closed, add no transmit path, touch no
`tx_guard` or `tcp_stream.c`, and change no default. The one residual risk is
unchanged from the first review and inherent: the two fixes' real-module
behaviours (M1's EOF return, M2's fail-safe roll-back) can only be proven on
Bruce's bench (first-review bench steps 3 and 5).

---

## Trial merges into a throwaway copy of `cloud/b4-rc`

Both merges were done with `git merge --no-commit` into a worktree off
`origin/cloud/b4-rc`; conflicts were resolved mechanically only to run the tests
(nothing committed or pushed). `cloud/b4-rc` already contains the APRS beacon
library and firmware (`aprs_tx.c` at the pre-fix blob, `crates/aprs/src/digi.rs`
with the old `DUPES = 24`) but **not** `aprs_digi.c` and **not** the fixes, and
it has **no** `wifi_roots` files at all.

### A: `b4-digi-fix` → `b4-rc`: merges after a by-hand resolution of 4 shared-list / generated-file conflicts
The fix logic merged **cleanly**: `aprs_tx.c` (M1), `crates/aprs/src/digi.rs`
(L3 → `DUPES = 64`), the new `aprs_digi.c` (M1 + L4) and all tests auto-merged
with no conflict. The 4 conflicts are all branch-divergence in files
`docs/cloud/BETA4_APPS.md` calls "merged by hand":
1. `firmware/src/Makefile` (`APP_SRC`): `b4-rc` added many app sources
   (`stn_*`, `cp_*`, …) after `b4-aprs-tx` branched; resolution = keep `b4-rc`'s
   superset and register the one genuinely new file `app/aprs_digi.c`. (The
   digi side's list still named `app/lookup_ui.c`, which `b4-rc` has removed and
   which does not exist on disk — do **not** take the digi side's list.)
2. `firmware/src/sim/fake_modes.c`: `b4-rc` has a richer SmartBeacon simulator
   stub than the fix branch; resolution = keep `b4-rc`'s `sbx_sb_*` block and add
   only the fix branch's new `sbx_digi_*` stubs (keeping both whole would doubly
   define `sbx_sb_*`).
3–4. `firmware/src/ui/str_en.c` and `ui/lang/str_en_base.c`: generated files
   ("Do not edit; change en.txt and run it again"); `en.txt` and `apps.txt`
   auto-merged cleanly, so resolution = `python3 tools/lang.py gen`
   (regenerated `str_id.h`, `str_en.c`, `str_en_base.c`; 3228 strings, no
   markers).
None of the 4 is a conflict in the digipeater/beacon fix itself.

Tests in the resolved merge tree:
- `test_aprs_tx` **404 checks, 0 failed** (the M1/L3/L4 tests pass on the merged
  code; M1 confirmed present in merged `aprs_tx.c` and `aprs_digi.c`, `DUPES`=64
  in merged `digi.rs`, `cargo test -p aprs --test digi` 7/0).
- `test_tx_paths` **65789 checks, 0 failed** (`b4-rc`'s larger, stricter version,
  covering the merged APRS TX paths).
- `test_stack_depth` **151 checks, 0 failed** (`b4-rc`'s larger set).
- `test_wifi_roots` — **N/A**: `b4-rc` has no `wifi_roots` files and the digi
  branch adds none.

### B: `b4-roots-fix` → `b4-rc`: merges CLEANLY (no conflicts)
`git merge` reported no conflict; only `firmware/src/Makefile` (the TESTS list
and the `wifi/wifi_roots.c` source line) and `docs/MANUAL.md` auto-merged. The
merge brings `wifi_roots.{c,h}`, `wifi_roots_der.h`, the host test and the
tool additions into `b4-rc`, OFF by default, with `tcp_stream.c` untouched (the
M3 wiring stays owner-gated, as intended).

Tests in the merged tree:
- `test_wifi_roots` **75 checks, 0 failed** (`-DWIFI_ROOTS_EMBED`).
- `test_aprs_tx` **324 checks, 0 failed** (`b4-rc`'s own beacon version, no
  digipeater fix present — expected, the roots branch does not touch APRS).
- `test_tx_paths` **64500 checks, 0 failed**.
- `test_stack_depth` **151 checks, 0 failed**.

---

## What did NOT run (a check that did not run is not a pass)
- Anything on a radio or a real SimpleLink module. M1/M2 (roots) real-module
  behaviour, the M1 digipeater collision window, every bench step in both first
  reviews: not run here.
- The ARM build (`python3 firmware/build.py`): `arm-none-eabi-gcc` absent — so
  ARM compilation, RAM/stack headroom and code-size (incl. L3's `.bss` cost)
  were not measured.
- The FAT/card suites (`mkfs.vfat` absent) and the simulator all-pages test
  (`test_sim_all_pages.py`) — the merge's `fake_modes.c` union was resolved but
  not built into the simulator here.
- `cargo test --workspace --release`, clippy and `cargo fmt --check` as whole
  suites: only the affected `aprs` crate and the single affected host tests were
  built and run, with the Makefile's flags.
- The trial-merge resolutions were run but **not committed or pushed**; they are
  throwaway scaffolding to run the tests, not a proposed merge commit.

---

## One-line verdict per branch
- **`cloud/b4-digi-fix`: merge after a by-hand resolution of 4 shared-list /
  generated-file conflicts** (Makefile `APP_SRC` → keep b4-rc's + add
  `app/aprs_digi.c`; `fake_modes.c` → keep b4-rc's SmartBeacon sim + add the new
  `sbx_digi_*` stubs; regenerate `str_en*.c` with `tools/lang.py gen`). The M1,
  L3 and L4 fixes are correct with genuine failing-first tests; L2 is correctly
  left to the owner (gap_s = 0 is acceptable while bench-locked and OFF);
  `tx_guard` untouched. Then an ARM build + radio bench (Bruce) before
  un-bench-locking.
- **`cloud/b4-roots-fix`: merge** — it applies to `b4-rc` with no conflicts; M1
  and M2 are correct with genuine failing-first tests, M3 is correctly left as
  an owner-gated plan, `tcp_stream.c` and `tx_guard` untouched, feature OFF by
  default. Then an ARM build and the first-review bench steps 3 and 5 (real
  module) before the M3 wiring is turned on.
