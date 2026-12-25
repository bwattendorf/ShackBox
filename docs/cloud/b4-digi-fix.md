# b4-digi-fix: digipeater safety-review fixes (M1, L2, L3, L4)

Branch: `cloud/b4-digi-fix`, from `cloud/b4-aprs-tx` (commit `13d7f99`).
Fixes the Medium/Low findings of the independent review
`docs/cloud/b4-review-digi.md` (on `cloud/b4-review-digi`). The review found
no Critical or High defect; these are its M1, L2, L3 and L4.

**Nothing here has been tried on a radio.** This is source work, built and
host-tested on a PC. `tx_guard`, every power limit, the SWR trip, PA
protection, the band plan, the watchdog, Transmit-OFF-at-power-on, the bench
locks and `RAM_MARGIN`/stack margins are **untouched**; `git diff` of
`firmware/src/drivers/tx_guard.*` is empty. No new way to transmit was added;
`tools/test_tx_paths.py` is unchanged and still passes (53433 checks, 0
failed). One commit per finding, each (except L2, see below) with a test that
fails before the fix and passes after.

## M1 — listen before transmit (digipeater and SmartBeacon)

**Finding.** `aprs_digi_vfp()` asked `gen_tx_start()` → `radio_tx_ask()` to
key as soon as a frame was pending (`aprs_digi.c:124`). The channel-busy test
ran only later, in the voc task (`digi_start()` → `sbx_aprs_tx_pending()` →
`take_frame()` → `channel_busy()`), by which time the carrier (PTT + ~200 ms
of TXDELAY flags) was already on. In the window between the decision and the
key-up a station could come up and the digipeater would key over it. Mitigation
(tx_guard Busy-Channel Lockout) is a user setting that may be off.

**Fix.** Check the channel is clear **in the app's own request path, before
`gen_tx_start`**, using `radio.squelch_open` (the live FM channel-busy reading
the app already has). A busy channel holds the pending frame — it is not
dropped; it repeats on a later tick once the channel clears. The same check is
added to the beacon request path `timer_send()` (used by the timed beacon and
the SmartBeacon), folded into its existing "radio busy → keep it" return so the
due beacon is deferred, not lost. `tx_guard` and its limits are not touched;
the busy check is purely an extra gate ahead of it.

- `firmware/src/app/aprs_digi.c:130` — `&& !radio.squelch_open` added to the
  key-up condition.
- `firmware/src/app/aprs_tx.c:310` — `|| radio.squelch_open` added to
  `timer_send()`'s busy check.

**Test** (`firmware/src/tests/test_aprs_tx.c`): `digi_busy()` and
`smart_busy()` — with a frame pending / beacon due while `radio.squelch_open`
is set, the app must not ask to key; it asks once squelch clears.

Failing-first (before the fix):
```
tests/test_aprs_tx.c:1046: digi_cycle() is 1 (0x1), not 0 (0)
tests/test_aprs_tx.c:1047: repeats is 1 (0x1), not 0 (0)
tests/test_aprs_tx.c:1048: fk_digi_pending_v is 0 (0), not 1 (0x1)
tests/test_aprs_tx.c:1052: digi_cycle() is 0 (0), not 1 (0x1)
tests/test_aprs_tx.c:1074: wait_smart_s(3, 1) is 3 (0x3), not 0 (0)
test_aprs_tx    397 checks, 5 failed
```
After the fix: `test_aprs_tx 404 checks, 0 failed`.

## L2 — no minimum gap between repeats (left unfixed in code, documented)

**Finding.** `TXG_SRC_DIGI` has `gap_s = 0`, so a burst of distinct heard
frames can be repeated back-to-back until the hourly budget (30/h) is spent.
The review calls this a deliberate design choice (a digipeater should repeat
promptly) and asks for a conscious decision and a note in
`docs/TX_WATCHDOG.md`.

**Why the behaviour is left unfixed.** The clean way to add a minimum gap is
the `gap_s` field of the `TXG_SRC_DIGI` row in
`firmware/src/drivers/tx_guard.c tx_guard_rules[]`:

```
firmware/src/drivers/tx_guard.c:676
    [TXG_SRC_DIGI]   = {   5,  0, 30,   0 },   /* key_s, tries, per_hour, gap_s */
```

changing the last field (gap_s) from `0` to the seconds wanted. **That is a
`tx_guard` limit change, which this branch must not make** (task rule: a clean
fix needing a tx_guard/limit/bench-lock change is reported, not made, and the
finding left unfixed). It is also the owner's call, since the review frames
gap_s = 0 as a deliberate choice. So the digipeater's repeat timing is left
exactly as it was.

**What this commit does (both allowed, no behaviour change):**
- `firmware/docs/TX_WATCHDOG.md` — records the conscious decision: gap_s = 0 is
  safe without a gap because the per-hour budget (30) and key-down (5 s) bound
  the duty to ≤ 150 s/hour (~4 %) whatever the traffic; plus the digipeater
  holds one frame at a time, M1's listen-before-transmit keeps it off a busy
  channel, and the operator watchdog stops it after Auto TX minutes. It also
  names the exact `gap_s` change above, should the owner ever want a gap.
- `firmware/src/tests/test_aprs_tx.c` — `digi_rate_bound()` guards that duty
  bound (budget ≤ 30, key-down ≤ 5 s, product ≤ 150). There was no test of the
  `TXG_SRC_DIGI` rule before this.

**Test note (honest):** `digi_rate_bound` is a regression guard — it **passes
before and after** and locks the documented invariant. It is **not** a
failing-first test, because L2's only behaviour change is the forbidden
`tx_guard` limit change above.

## L3 — the 30 s duplicate ring held only 24 entries

**Finding.** `crates/aprs/src/digi.rs` kept `DUPES = 24` recently repeated
frames. On a busy channel more than 24 distinct frames inside one 30 s window
evict the earliest while it is still inside its window, so it can be repeated
again and, with another digipeater, briefly loop.

**Fix.** `crates/aprs/src/digi.rs:30` — `DUPES` 24 → 64 (512 bytes in the
single static `Digipeater`), with a comment on the trade-off. A busy APRS
channel's repeatable traffic over 30 s fits comfortably; raise it if a bench on
a very busy channel shows the need.

**Test** (`crates/aprs/tests/digi.rs`):
`the_duplicate_ring_keeps_a_busy_channels_frames_for_the_whole_window` — feed
40 distinct frames in one window, then the earliest must still be seen as a
duplicate.

Failing-first (before the fix, `DUPES = 24`):
```
failures:
    the_duplicate_ring_keeps_a_busy_channels_frames_for_the_whole_window
test result: FAILED. 0 passed; 1 failed; 0 ignored; 0 measured; 6 filtered out
```
After the fix: `cargo test -p aprs --test digi` → `7 passed; 0 failed`.

## L4 — screen did not show the watchdog had suspended keying

**Finding.** After Auto TX minutes with no operator touch the automatic-transmit
watchdog refuses every key-up (`TXG_NO_OPERATOR`), but `armed[GEN_TX_DIGI]`
stays set, so `aprs_digi_status` still read "APRS digipeater: …, N repeated" as
if it were running. (The review also notes any key counts as an operator touch
and re-arms the dead-man timer — that is how the watchdog works and is left as
is; this fix is the status display.)

**Fix.** `firmware/src/app/aprs_digi.c:136` (`aprs_digi_status`) — appends
", waiting for operator" once `tx_guard_idle_ms() >= tx_guard_auto_min() ×
60000`. Read-only `tx_guard` calls; `tx_guard` is not changed.

**Test** (`firmware/src/tests/test_aprs_tx.c`): `digi_watchdog_status()` — the
running line has no "waiting"; after the Auto TX minutes elapse with no touch it
says "waiting for operator"; a touch (taken on the next watchdog poll) brings
the running line back.

Failing-first (before the fix):
```
tests/test_aprs_tx.c:1112: failed: aprs_digi_status(t, sizeof t) && has(t, "waiting for operator")
test_aprs_tx    399 checks, 1 failed
```
After the fix: `test_aprs_tx 404 checks, 0 failed`.

Note: `aprs_digi_status` is English-only on this branch already (it does not go
through `tr()`); the new suffix follows suit. Translating the whole digipeater
status line (a `STR_` plus the shared language files) is a separate follow-up.

## Tests run here (and what was not)

Run, all passing:
- `firmware` host C tests built with host `gcc` (fake-lib path, `-DAPRS_FAKE_LIB`):
  `test_aprs_tx` 404/0, `test_tx_guard` 91585/0, `test_gen_tx` 5278/0,
  `test_tx_auto` 51/0, `test_guard` 42/0, `test_tx_enable` 1477/0,
  `test_aprs_rx` 53/0, `test_aprs_timer` 6113/0.
- `tools/test_tx_paths.py` 53433/0 (unchanged), `tools/test_stack_depth.py`
  105/0.
- `cargo test -p aprs` all suites 0 failed (incl. `tests/digi.rs` 7).
- `cargo test -p shackbox-ffi --lib` 204/0 (incl. the two `digi_if` tests).
- `cargo fmt -p aprs -p shackbox-ffi --check` clean;
  `cargo clippy -p aprs -p shackbox-ffi --all-targets -- -D warnings` clean.
- Simulator built (`make -C src sim`, includes the changed `aprs_digi.c`,
  `aprs_tx.c`) and `tools/test_sim_all_pages.py` 1150/0.

Not run here (a check that did not run is not a pass):
- The ARM build (`python3 firmware/build.py`): **`arm-none-eabi-gcc` is not in
  this machine**, so ARM compilation, ARM RAM headroom and stack margins were
  not measured — including the L3 ring's +320 bytes of static `.bss` in the
  single `Digipeater`. Not measured; expected small.
- The FAT/card suites (`mkfs.vfat` absent).
- `cargo test --workspace --release` in full: the heavy `shackbox-ffi`
  integration tests time out in this environment, so only the affected crates
  were run (`aprs` in full; `shackbox-ffi` library unit tests).
- Anything on a radio.

## Steps to test on the radio (for Bruce)

These sit on top of the digipeater/SmartBeacon bench list in
`docs/cloud/b4-review-digi.md` (that branch). New or sharpened by these fixes:

1. **M1 collision (digipeater).** Dummy load / 50 dB attenuator, Transmit ON,
   `gen_tx unlock digi`, 144.390 FM. While a frame is pending to repeat, have a
   second radio hold the channel busy at the moment of the repeat; on the SDR
   confirm the 705 does **not** key over it (even with Busy-Channel Lockout
   off, since the app now checks `radio.squelch_open` first), and that it does
   repeat once the channel clears. Check the squelch setting is sane (a squelch
   stuck open on noise would hold every repeat — correct, but worth seeing).
2. **M1 (SmartBeacon).** With Smart on and moving, confirm a due beacon waits
   out a busy channel and goes once clear; still never closer than 60 s apart
   and ≤ 30/hour (tx_guard, unchanged).
3. **L4 status.** With the digipeater on, leave the radio untouched for the Auto
   TX minutes; confirm the status line changes to "…, waiting for operator" and
   that a touch returns it to the running line. Confirm keying actually stops
   (watchdog) and resumes only after a touch.
4. **L3.** On a busy channel (or fed many distinct frames), confirm no frame is
   repeated twice within 30 s and no loop forms with another digipeater.
5. **L2 (unchanged behaviour).** Confirm the digipeater still repeats promptly
   (no added gap); duty stays within budget. If a gap is wanted, it is the
   `gap_s` edit named above (a tx_guard change, owner's call).
