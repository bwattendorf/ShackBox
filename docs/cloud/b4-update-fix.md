# Signed online-update review: fixes (b4-update-fix)

Branch `cloud/b4-update-fix` (from `cloud/b4-integration`). Fixes the
findings of the review in `docs/cloud/b4-review-update.md`. One commit per
finding; each finding has a test that fails before the fix and passes after.

**Nothing here has been tried on a radio.** The ARM firmware build was
**not run** (no `arm-none-eabi-gcc` toolchain in this environment, and
`build.py` would have to fetch one over a blocked network). What *was* run
here, all on the PC: the `update` crate tests, the FFI C test
(`crates/shackbox-ffi/c/test_update.c`), the firmware **host** build of
`firmware/src/tests/test_update.c` (which `#include`s `app/update.c`,
`app/upd_sweep.c`, `app/update_cmd.c` and links the PC build of the Rust
planner), the PC site-tool test, and the signing-tool tests. The firmware
glue that only exists in the ARM build — `app/upd_run.c` (trial-at-start,
`upd_run_confirm_tick`) and `app/main.c:910` — was **not compiled** here;
it is exercised only by reading and by the host test's inclusion of
`update.c`. The screen simulator was not built here either, though its
update shim (`sim/fake_update.c`) was compile-checked against the real
headers with `gcc -Wall -Wextra`.

Not weakened: the signature check, the anti-rollback floor (`min-seq`),
`tx_guard`, the power cap, the SWR trip, PA protection, the band plan, the
watchdog, Transmit OFF at power-on, `RAM_MARGIN`, stack margins. No
transmit path was added. `tools/test_tx_paths.py` is unchanged.

Commits (oldest first): `3e8ef10` H1 · `3a08afc` H2 · `39d17fe` M1 ·
`4ecbed5` L1 · `2e7ecae` L2+H3 · `0b32d99` M1/H2 FFI fixture+test ·
`6ca7fc6` M1/H2 simulator shim. All authored and committed as
`local <local@localhost>`.

---

## H1 — BOOT.BIN is never installed over the air; trial boot for APP/DSPPROG

**Fix.** `IC-705/BOOT.BIN` was removed from the update allow-list
(`crates/update/src/manifest.rs` `ALLOWED`, and `firmware/src/app/update.c`
`upd_path_allowed`). A manifest that offers `BOOT.BIN` is now refused up
front with a distinct error, `MfError::BootOta` (FFI code `-31`, screen
string `STR_UPD_E_BOOT_OTA`), so a package that tries to ship a boot loader
over the air installs nothing. BOOT.BIN stays a card-only install.

For the two core files that *can* be updated online, `APP.BIN` and
`DSPPROG.BIN`, the planner now writes a trial marker
(`SHACKBOX/UPDATE/TRIAL.TXT`, holding the new manifest) during the Commit
phase, before the final rename, whenever the manifest `installs_core()`.
The new build must start well and call `sbx_upd_confirm_in` within
`UPD_CONFIRM_MS` (60 s) of uptime (`upd_run_confirm_tick`, called from
`main.c` `card_poll`); that deletes `TRIAL.TXT`. If the new build is not
confirmed — because it crashed back to the loader — `upd_run_start` sees
`TRIAL.TXT` at the next start, counts the boot (`UPD_TRIAL_BOOTS` = 2
tries), and once the budget is spent rolls back to the kept old version by
itself (`upd_trial_boot`). The kept old version is never deleted during a
core install, so a manual GO BACK also works.

**Changed 2026-12-25** after a safety review: what is counted, when it goes
back and what it does not catch are now in docs/UPDATE_MANIFEST.md "The
trial" and "Going back" (starts that ended badly, three in a row; `KEPT.TXT`;
the confirm without `sbx_upd_confirm_in`).

Power-loss safety is covered at every step by the existing PENDING.TXT
marker and `recover()` plus the new TRIAL.TXT: a cut during download leaves
only temporary files (cleaned up); a cut during the swap leaves PENDING.TXT
so `recover()` finishes or reverts the rename; a cut after the swap but
before confirm leaves TRIAL.TXT, so the trial counter still runs and can
still revert. At no step is the radio left with neither a startable old nor
a startable new core file.

**Guarding tests** (`crates/update/tests/plan.rs`, release build):
- `boot_bin_is_never_updated_online` — failing-first (BootOta check removed
  from `manifest.rs`):
  `left: Err(Forbidden(7))  right: Err(BootOta(7))`
- `a_core_install_leaves_a_trial_marker_a_map_install_does_not` —
  failing-first (TRIAL write disabled in `plan.rs`):
  `left: None  right: Some([… the new manifest bytes …])`
- Power-cut coverage is also asserted by the firmware host test (below):
  `upd32.img: a power cut at each write of the recovery … old release 657,
  new 3` — every cut leaves a startable version.

**Left for the owner (a BOOT.BIN change, kept minimal).** The trial
mechanism above recovers a new core build that *crashes* back to the
loader. It does **not** recover a new build that *hangs* without
restarting, because the trial counter only advances when control returns to
`upd_run_start`. To cover a hang, BOOT.BIN itself needs (a) a boot counter
it increments before handing off to APP.BIN and, after a cleanly started
APP clears it, resets; and (b) the RZ/A1H hardware watchdog armed across the
hand-off so a hung APP forces a reset that BOOT then counts. The exact
BOOT.BIN edit is the owner's: in the loader's start path, read/increment
`SHACKBOX/UPDATE/TRYCOUNT.TXT` (reserved as `SDP_UPD_TRYCNT`) before jumping
to APP.BIN, and if it exceeds the budget, rename the kept old APP.BIN back
before the jump. This is noted at `firmware/src/app/update.h:147-150`. It is
left unfixed here because it is a loader change that cannot be tested
without the ARM build and a radio, and because getting the watchdog
addresses wrong could brick recovery — the owner's call.

---

## H2 — re-read every file from the card and re-check its SHA-256, before and after the swap

**Fix.** The planner gained a `Verify` action kind and two phases,
`VerifyNew` (after all downloads, before the swap) and `VerifyInst` (after
the swap). For each, the firmware re-reads the file from the card and feeds
its bytes back through `sbx_upd_verify_data_in` / `sbx_upd_verify_end_in`
(`firmware/src/app/update.c` `verify_file`, reading via `fat_read_at`); the
planner recomputes SHA-256 and compares it to the signed manifest. A
mismatch before the swap cancels the install (cleanup, nothing swapped); a
mismatch after the swap triggers an in-session rollback to the old version.
So a file that is corrupt on the card — a bad flush, a failing sector — is
caught and the old version is kept, both before and after the rename.

**Guarding test** (`crates/update/tests/plan.rs`):
- `every_file_is_re_read_from_the_card_before_and_after_the_swap` —
  failing-first (the `VerifyNew` transition skipped in `plan.rs`):
  `left: 6  right: 12` (6 card reads with no re-verify; 12 with the
  before-and-after re-reads of each file).
- `a_card_that_corrupts_a_file_after_the_swap_reverts` asserts the
  after-swap mismatch keeps the old version: ends `(RolledBack, BadHash)`,
  `INSTALLED == old manifest`, and (because the old build is still running
  during the install) `!restarted`.

The FFI C test and the firmware host test both drive the `Verify` actions
(feeding the card bytes back) so the C glue is exercised too.

---

## M1 — the manifest carries a signed radio model; a missing or different model is refused

**Fix.** The manifest body gained a `model` line (e.g. `model IC-705`),
inside the signed region (`crates/update/src/manifest.rs`,
`docs/UPDATE_MANIFEST.md`). The planner is initialised with this build's
model (`UPD_MODEL`, `"IC-705"`, in `firmware/src/app/update_keys.h`, passed
through `sbx_upd_init_in(..., model, model_len)`), and `offer()` refuses a
manifest whose model is missing or not ours with `PlanError::WrongModel`
(FFI `-11`, screen string `STR_UPD_E_MODEL`). A release signed for another
model therefore cannot be installed even though its signature is valid.

**Guarding tests:**
- Rust `crates/update/tests/plan.rs`
  `a_manifest_for_another_model_is_refused` — failing-first (the model
  check removed from `offer()`): `left: Ok(Newer)  right: Err(WrongModel)`
- FFI `crates/shackbox-ffi/c/test_update.c`: the same validly-signed
  IC-705 manifest, offered on a planner initialised as `"IC-7110"`, returns
  `-11` (test returns code 40 otherwise). Shares the Rust `offer()` path.
- Firmware host `firmware/src/tests/test_update.c` `test_model`.

The model line changed the signed test manifest, so the generated FFI
fixture `crates/shackbox-ffi/c/test_update_fixture.h` was stale and the
`update` crate's `c_fixture_is_current` test failed; it was regenerated
(commit `0b32d99`). The simulator's stand-in `firmware/src/sim/fake_update.c`
was updated to the new `sbx_upd_init_in` signature and given the new
verify/confirm fakes so the simulator still links (commit `6ca7fc6`);
compile-checked with `gcc -Wall -Wextra` against the real headers.

---

## L1 — the PC site tool refuses a sequence number that does not go up

**Fix.** `tools/site_update.py` now reads the target channel folder's own
`MANIFEST.TXT` (and an optional `--prev` manifest for the move-aside flow),
reads its `seq`, and refuses — writing nothing — when the new `--seq` is
equal to or lower than it: *"--seq N is not higher … each release's number
must go up"* (exit 2). This stops a publish that would let a radio's
anti-rollback floor be side-stepped by re-using or lowering a number.

**Guarding test** (`tools/test_site_update.py`): the L1 block (same seq
in place refused; lower seq vs `--prev` refused; same seq vs `--prev`
refused; higher seq vs `--prev` accepted).
- Failing-first (the seq-increase guard disabled in `site_update.py`):
  `test_site_update: 21 checks, 4 failed` — the four L1 assertions fail
  ("L1 same seq refused", "L1 lower seq vs --prev refused", "L1 same seq vs
  --prev refused", "L1 higher seq vs --prev accepted"). With the guard:
  `21 checks, 0 failed`.

The site tool still never offers BOOT.BIN (H1) and passes `--model` (M1).

---

## L2 — docs/RELEASE_KEY.md brought up to date (two keys)

`docs/RELEASE_KEY.md` was rewritten to describe the two-key setup: key 1
(the one that signs, already decided) and key 2 (the spare, which must be
built into the firmware before the first signed beta.4 so radios can ever
be moved off key 1 over the air). It also documents the tool's new
`--model`, the BOOT-card-only rule, and `--prev`. No test; it is
documentation (checked only that the `docs/cloud/shackbox-sign.md` command
reference matches the tool's `--model`).

---

## H3 — add the second signing key (the owner's steps; no key made here)

This is the owner's to do. **Nothing here makes a key, and no secret key is
asked for, printed, committed or sent anywhere.** The exact steps are in
`docs/RELEASE_KEY.md` ("H3 — add key 2 before the first signed beta.4");
in brief:

1. On an offline PC, make the spare keypair with
   `shackbox-sign keygen --out shackbox-release-2.secret --pub
   shackbox-release-2.pub`, both on an encrypted stick. Do not sign
   anything with key 2; it stays offline and unused.
2. Copy only `shackbox-release-2.pub` to the build PC; get its firmware
   line from the tool (never from the secret).
3. In `firmware/src/app/update_keys.h` set `#define UPD_NKEYS 2` and add
   key 2's bytes after key 1 in `upd_keys[]`; keep key 1 first, do not
   remove it.
4. Build and ship beta.4 with both keys. The public keys travel only inside
   APP.BIN, so every radio that installs this first signed beta.4 then
   trusts both keys, and a later release signed by key 2 can retire key 1
   without a card reader. Add key 2 only after radios are deployed and those
   radios can never be moved to it over the air.
5. Keep key 2's secret offline, apart from key 1's; neither secret ever
   touches the repo, the site, GitHub, a cloud machine, CI, a chat, the
   radio or its card.

---

## What was NOT run / not in scope here

- **ARM firmware build**: not run (no toolchain). `app/upd_run.c` and
  `app/main.c`'s `upd_run_confirm_tick()` call were not compiled; they were
  checked by reading only. The screen simulator was not built (its update
  shim was compile-checked in isolation).
- **No radio test** of any of this.
- **M2 (Wi-Fi TLS certificate)** from the review is **not** in this task's
  fix list, so it was left as-is (the WEATHER TLS-unchecked decision and
  the pending root-certificate work, #108, are unchanged).
- **The BOOT.BIN hang-recovery change (H1)** is left unfixed for the owner,
  as above.

## Tests run here (PC only), last results

- `cargo test -p update --release`: c_fixture 1/0, ed25519 8/0,
  manifest 18/0, memory 2/0, plan 30/0.
- `crates/shackbox-ffi/c/test_update`: `ok` (exit 0).
- firmware host `test_update`: `16931 checks, 0 failed` (with the PC build
  of the planner and dosfstools present).
- `tools/test_site_update.py`: `21 checks, 0 failed`.
- `tools/shackbox-sign` tests (`sign`, `c_path`): pass.
- `cargo clippy` / `cargo fmt --check` clean on `update`, `shackbox-ffi`,
  `shackbox-sign`.
- `firmware/src/sim/fake_update.c`: `gcc -Wall -Wextra -fsyntax-only` clean
  against the real headers.
