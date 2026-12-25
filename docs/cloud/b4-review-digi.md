# Independent safety review — APRS SmartBeacon TX + digipeater

Branch reviewed: `cloud/b4-aprs-tx` at commit `13d7f99`
Reviewer branch: `cloud/b4-review-digi` (REPORT ONLY — no code was changed).
Base compared against: `origin/beta4`.

**No radio here. Nothing was tried on a radio.** This is a read-only source
review of the branch. It was done by reading the code, not by trusting the
author's own report (`docs/cloud/b4-aprs-tx.md`). It supersedes the earlier
APRS review (`cloud/b4-review-aprs`), which was made before the digipeater.

This branch adds two ways for the radio to transmit with nobody holding the
PTT: APRS **SmartBeaconing** (a position beacon paced by GPS movement) and an
APRS **digipeater** (repeat a heard packet). Both are new automatic-transmit
paths, so the bar for this review is high.

## Verdict in one line

The implementation is conservative and, as written, I found **no Critical or
High-severity defect**. Both features are OFF at every power-on, are
bench-locked (`GEN_TX_BENCH_*` = 0), key only through the existing, *unchanged*
`tx_guard`, are FM- and band-limited, and are gated by the automatic-transmit
watchdog. `firmware/src/drivers/tx_guard.c` and `tx_guard.h` are byte-for-byte
unchanged on this branch (`git diff` empty), and `tools/test_tx_paths.py` was
extended, not weakened. The findings below are Medium/Low and are mostly about
collision courtesy, status display and operator ergonomics — not about the
transmitter running away.

## What was run here (results reproduced, not taken on faith)

Toolchain present: `gcc`, `python3`, `cargo`. **Absent: `arm-none-eabi-gcc`,
`mkfs.vfat`.** So the ARM firmware build, the RAM/stack headroom on the ARM
target, and the FAT/card and all-pages simulator tests were **not** run here.

Static audits (pure Python, ran in full):

- `tools/test_tx_paths.py` — **53433 checks, 0 failed.**
- `tools/test_tx_fp.py` — **162 checks, 0 failed** (17 TX modes incl.
  `aprs_digi.c`, `aprs_tx.c`).
- `tools/test_stack_depth.py` — **105 checks, 0 failed.**

Host C tests (built with host `gcc`, the fake-library path, as the Makefile's
`test` target does):

- `test_tx_guard` — **91585 checks, 0 failed.**
- `test_gen_tx` — **5278 checks, 0 failed.**
- `test_aprs_tx` — **376 checks, 0 failed** (with `-DAPRS_FAKE_LIB`).
- `test_aprs_timer` — **6113 checks, 0 failed.**
- `test_aprs_rx` — **53 checks, 0 failed.**
- `test_tx_enable` — **1477 checks, 0 failed.**

Rust library/FFI tests:

- `cargo test -p aprs` — all suites pass, incl. `tests/digi.rs` (6),
  `tests/smartbeacon.rs` (4) and the `digi`/`smartbeacon` module tests, 0 failed.
- `cargo test -p shackbox-ffi digi` — both `digi_if` tests pass
  (`repeats_only_when_enabled_in_band_and_the_channel_is_free`,
  `hf_is_allowed_only_in_the_automatic_segments_and_only_when_asked`), 0 failed.

Every count matches the author's report. The simulator stubs
(`firmware/src/sim/fake_modes.c`) are inert: `sbx_digi_pending()` returns 0 and
`sbx_sb_update()` returns 0, so the simulator can never key — a safe stand-in,
not a false pass.

NOT run here (a check that did not run is not a pass): the ARM build
(`python3 firmware/build.py`), `cargo test --workspace --release` in full,
the FAT/card suites and `test_sim_all_pages.py`, and of course anything on a
radio.

## The transmit paths and their guards (verified in code)

Both new paths are one `gen_tx_start()` → `radio_tx_ask(ask_s, src)` →
`tx_guard_may_key()`. `gen_tx_start` (app/gen_tx.c:246) refuses, in order:
Transmit OFF (`tx_guard_enabled`, :250), the bench lock (:252), not armed
(:254), radio not ready (:256), busy (:258 — `busy()` at :187 is
`radio_tx.on || radio_want_tx>0 || radio_tx_digital`, so it will not key over a
PTT/web/other transmission), wrong mode (:260), out of band
(`tx_guard_freq`, :262). The claim is re-tested inside a `taskENTER_CRITICAL`
(:274) so two tasks cannot both pass `busy()`.

`tx_guard_may_key` (drivers/tx_guard.c:1199) then applies, unchanged: the
master switch, the region hold, the test-FPGA lock, rx-only/DSB/rx-page modes,
the FreeDV lock, PTT lock, the SWR/TOT/PA/temperature latch
(`tx_guard_latched`), then — because both `TXG_SRC_DIGI` and `TXG_SRC_BEACON`
are automatic (`TXG_SRC_AUTOMATIC`, tx_guard.h:386) — `auto_check`
(tx_guard.c:930): the watchdog (`au.stopped` or `idle_ms >= auto_min·60000` →
`TXG_NO_OPERATOR`, :938), the per-source tries, the hourly budget (:943) and
the inter-key gap (:945); then `tx_guard_freq` (the band plan) again; then
Busy-Channel Lockout (:1220). Per-source limits (tx_guard.c:673,689):

| src | key_s | tries | /hour | gap_s |
|---|---|---|---|---|
| `TXG_SRC_DIGI` | 5 | 0 (= no tries limit) | 30 | 0 |
| `TXG_SRC_BEACON` (SmartBeacon) | 5 | 10 | 30 | 60 |

### SmartBeacon (app/aprs_tx.c)
Reuses the timed-beacon state machine (`smart_mode`, aprs_tx.c:191; shares the
one `GEN_TX_TBEACON` arming slot and its bench lock, so timed and smart cannot
run together) but keys on `TXG_SRC_BEACON`. "Due" comes only from
`aprs_smart_vfp()` (aprs_tx.c:331), which runs **only** in the VFP-holding
`aprs_task` (aprs_rx.c:337). It refuses to beacon without a GPS fix
(`!p->on || !p->fix`, :346) and rejects (0,0) and out-of-range lat/lon (:357).
`where()`/`station_from()` validate the fix and call again before each key-up
(:303). tx_guard's 60 s gap caps corner-pegging to once a minute.

### Digipeater (app/aprs_digi.c + crates/aprs/src/digi.rs + digi_if.rs)
`aprs_digi_set()` (aprs_digi.c:61) checks Transmit OFF first (:71), requires a
MY-Station call (:75), then `gen_tx_arm(GEN_TX_DIGI)` (:77 — needs an operator
touch within 3 s). `aprs_digi_vfp()` (:86, VFP task only) turns itself OFF if
Transmit is switched off or the arming is lost (:94), pushes the dial frequency
to the library for the band check (:115), and keys only when a frame is pending,
nothing else is transmitting (`!gen_tx_now() && !radio_tx.on`) and
`gen_tx_start` returns OK (:124). The repeat decision is the library's
(digi.rs): non-UI frames dropped and **own frames dropped** (:99); the new-N
paradigm with WIDEn-N validated by mode (FillIn = only WIDE1-1; Wide = n ≤
max_n (2) and 1 ≤ N ≤ n), **dropping WIDE3+ and malformed** (:111-118); path
too long dropped (`n == MAX_DIGIS`, :116); **30 s duplicate suppression** over
src+dst+info (:130-134). The FFI (digi_if.rs) holds **one** pending frame at a
time (no queue buildup, :69), checks the channel is **not busy** before handing
it over (`take_frame`, :82), and drops the frame if the dial leaves the allowed
band (:86). Allowed band defaults to 6 m and up; HF automatic-control segments
are opt-in only (`sbx_digi_allow_hf_automatic`, digi_if.rs:167).

OFF-at-power-on / after restore / crash / card swap / app close: the on/off
state (`sel`, `armed[]`, `smart_active`) is **runtime-only** — grep found no
settings byte saving it, and the author added none — so every cold start, a
crash back to BOOT.BIN, a settings reset and a card swap all start OFF. The
APRS page closing calls `aprs_tx_stop()` and `aprs_digi_off()`
(aprs_ui.c:686). Arming is only from the `LV_EVENT_CLICKED` touch handlers
`on_smart`/`on_digi` (aprs_ui.c), never from build/update/draw — asserted by
`test_tx_paths.py`.

## Findings, ranked

### Critical — none.
### High — none.

### Medium

**M1 — Listen-before-transmit is a hair too late; the carrier can key over a
busy channel unless Busy-Channel Lockout is on.**
`aprs_digi_vfp()` decides to key when `sbx_digi_pending()` is true and calls
`gen_tx_start()` → `radio_tx_ask()` (aprs_digi.c:124), which keys the
transmitter. The channel-busy test happens *after* that, in the voc task's
`digi_start()` → `sbx_aprs_tx_pending()` → `take_frame()` → `channel_busy()`
(aprs_digi.c:25-30; digi_if.rs:82). If a station starts transmitting in the
window between the decision and the key-up, `take_frame` returns `None` and the
modulator is empty, but the transmitter has already keyed (PTT + ~200 ms of
TXDELAY flags, `APRS_TX_DELAY_FLAGS`) and only then drops. Result: a brief
over-transmission on an occupied channel. How it goes wrong: two 705s (or a 705
and any station) hear the same packet and both key within a few ms of each
other → a collision the digipeater's own busy check was meant to prevent.
Mitigation already present: tx_guard's Busy-Channel Lockout (`bcl_on`,
tx_guard.c:1220) catches it *before* keying — **but BCL is a user setting and
may be off**, and the digipeater does not force it on. Recommend: either gate
`gen_tx_start` on `!channel_busy()` in `aprs_digi_vfp` before asking, or require
BCL on while the digipeater is on, and verify the collision behaviour on the
bench (two radios, one packet). Severity is Medium not High because the window
is ~one poll, the stray key-up is brief, and it is bench-locked until Bruce's
check.

### Low

**L2 — No minimum gap between repeats (`TXG_SRC_DIGI` gap_s = 0).** A burst of
distinct heard frames can produce up to 30 repeats back-to-back until the
hourly budget (30/h) is spent; each is ≤5 s, channel-checked and dupe-guarded,
so the total is bounded (≈ ≤150 s of key-down per hour, ~4 %), but there is no
rate smoothing. This is a deliberate design choice (a digipeater should repeat
promptly). Worth a conscious decision and a note in docs/TX_WATCHDOG.md.

**L3 — The 30 s duplicate ring holds only 24 entries** (digi.rs:23,
`DUPES = 24`). In a very busy area, more than 24 distinct frames within 30 s
evict the oldest, which could let a frame be repeated again and, with another
digipeater, briefly loop. Unlikely in normal amateur APRS traffic; note it and
size the ring against the busiest expected channel.

**L4 — The screen does not show that the watchdog has suspended keying, and
there is no single "any key stops it".** After `auto_min` minutes (default 10,
tx_guard.h:690) with no operator touch, `auto_check` refuses every key-up
(`TXG_NO_OPERATOR`), but `armed[GEN_TX_DIGI]` stays set, so `aprs_digi_on()`
still returns true and the status line still reads "APRS digipeater: …, N
repeated" (aprs_digi.c:129) even though it has silently stopped repeating. The
operator cannot tell "actively digipeating" from "watchdog-suspended". Also,
stopping it needs a specific action — TX+ > Off, EXIT (closes the page), or
SET > Function > Transmit OFF — and a *random* key press does the opposite: it
counts as an operator touch and re-arms the dead-man timer, keeping it alive.
Recommend: show "waiting for operator" (or similar) in the status line when
`tx_guard_idle_ms()` is past the limit, and document that EXIT or Transmit OFF
is the stop.

**L5 — SmartBeacon uses fixed car defaults with no on-radio tuning**
(`Params::CAR`, smartbeacon.rs:22; the author notes this). A user on foot or
bicycle would beacon at a car's cadence. Not a transmit-safety issue (the 60 s
gap and 30/h budget cap it regardless), only courtesy/usefulness; a tuning
page is a later item.

**L6 — No separate periodic/station ID beacon from the digipeater.** It
identifies only by inserting the operator's call into each repeated path (the
standard APRS mechanism). See the ID section below — this is an operator/legal
consideration, flagged so it is not forgotten, not a code defect.

## Station identification and automatic control (US rules — operator decisions)

I am not a lawyer; this lists what the **operator must decide** and cites the
rule, as asked. The code does not and cannot make these choices.

- **Who may run it, and whether it is "automatic control."** As built, the
  digipeater is *not* truly unattended: the automatic-transmit watchdog
  (`auto_min`, default 10 min) stops it keying unless the control operator has
  touched the radio within that window, and the author deliberately added **no**
  §97.221 unattended exception (unlike the BBS's AUTO). So a control operator
  must remain present. If true unattended operation is ever wanted, that is a
  separate decision for Bruce and must meet **47 CFR §97.221** (automatically
  controlled digital station) and **§97.109(d)/(e)** (automatic control).
- **Identification — 47 CFR §97.119.** The station must transmit its call sign
  at the end of each communication and at least every 10 minutes. This
  digipeater identifies only by placing the operator's own call (marked used)
  into every repeated frame (digi.rs:109-123); it transmits *only* when
  repeating, so every transmission carries the call. Whether in-path callsign
  substitution strictly satisfies §97.119 for a digipeater is a long-standing
  amateur-community question; the operator should satisfy themselves it meets
  §97.119 for their operation, or add a periodic ID. The code requires a valid
  MY-Station call before it will run (aprs_digi.c:75), and a digipeater SSID
  (e.g. `-3`) is conventional — the operator sets both in SET > My Station.
- **Band and sub-band — §97.221(b).** Automatic control on HF is allowed only
  in the listed segments; the default allowed list here is 6 m and up, where
  automatic control is permitted above 29.5 MHz / on VHF–UHF. The HF automatic
  segments are opt-in (`sbx_digi_allow_hf_automatic`); the operator must confirm
  their licence class and country allow data operation there before enabling
  them.
- **Frequency/privilege and interference — §97.301/§97.305 and §97.101(d).**
  tx_guard's band plan and the library allow-list keep it in amateur FM
  segments, but the operator chooses the channel (144.390 in the US) and must
  not cause harmful interference; recommend BCL on (see M1).
- **Third-party traffic — §97.115.** A digipeater simply repeats others'
  packets; standard APRS practice, but the operator is responsible for what
  their station retransmits.
- **Power.** Max TX Power default is 100 % (~10 W) this release; the operator
  should use the least power needed. tx_guard's cap still applies.

## Can it key when it must not? (each question, verdict)

- **While Transmit is OFF:** No. `gen_tx_start` and `tx_guard_may_key` both
  check the master switch first; `aprs_digi_vfp`/`beacon_arm` check it before
  arming; `aprs_digi_vfp` turns itself off if Transmit drops.
- **While another app or the web PTT transmits:** No. `busy()` sees
  `radio_tx.on`/`radio_want_tx`/`radio_tx_digital`; `aprs_digi_vfp` also checks
  `!radio_tx.on && !gen_tx_now()`; the claim is taken in a critical section.
- **On a busy channel:** Mostly no (library `channel_busy` + optional BCL), but
  see **M1** for the small late-check window.
- **In the wrong mode or band:** No. `.modes = 1u<<RADIO_FM` only; `tx_guard_freq`
  (band plan) applied twice; the library allow-list (6 m+) with unknown
  frequency = not allowed.
- **Loop / own packets / dupes / flood / oversized:** Own frames dropped;
  30 s dupe guard (ring size caveat L3); WIDEn-N > max_n and malformed dropped;
  over-long path dropped; non-UI dropped; decode failure → not repeated.
- **Runaway rate / duty:** Bounded by 30/hour and ≤5 s each per source, plus the
  10-minute operator watchdog; gap smoothing absent for DIGI (L2).

## Bench test list (for Bruce; nothing here has been on a radio)

Setup each time: SET > My Station call (with a digi SSID, e.g. `-3`) set;
start receive-only; a dummy load or 50 dB attenuator on the antenna port,
never an open port; Transmit OFF to begin; a second radio/SDR to decode.

**Receive-only first (no key-up):**

1. Power-on: open MENU > DIGITAL > APRS, TX+. Confirm Smart = Off and Digi =
   Off (amber only when on). Power-cycle and confirm both start Off again.
   Reset settings and confirm Off. Swap in a blank card and confirm Off.
2. With Transmit OFF, open TX+ and press SMART, then DIGI (Fill-in/Wide).
   Confirm each is refused with "Transmit OFF" and nothing keys (watch the
   SDR: no carrier).
3. Feed APRS packets from the second radio (still Transmit OFF): confirm the
   APRS page decodes and lists them and the radio never keys.
4. Leave the APRS page (EXIT) and confirm, on the SDR, the radio never keys
   for APRS afterward (digipeater/beacon off when the page is closed).

**Dummy-load key-ups (Transmit ON; `gen_tx unlock tbeacon` and
`gen_tx unlock digi` on the USB console to clear the bench lock for the test
only — not saved):**

5. SmartBeacon, parked: 144.390 FM, TX+ > Smart On. One beacon should go at
   once; parked, no more for the slow rate. Decode it: your call, position,
   path. In the log confirm `TXG_SRC_BEACON`, the power cap, deviation ≈3 kHz,
   clean spectrum.
6. SmartBeacon, moving (feed GPS speed/heading or drive): beacons close up with
   speed and one fires on a sharp turn; confirm tx_guard never lets them closer
   than 60 s apart and no more than 30/hour. Confirm **no** beacon with no GPS
   fix and none at (0,0).
7. Switch test: with Smart on, press TIMER — Smart stops (one slot). The other
   way too. The panel shows which is on.
8. Digipeater Fill-in: TX+ > Digipeater > Fill-in on 144.390 FM. Send a
   `WIDE1-1` frame from the second radio; confirm the 705 repeats it once with
   your call inserted-and-used; confirm it is **not** repeated twice (dupe
   guard, re-send the same frame within 30 s → no second repeat). Log shows
   `TXG_SRC_DIGI`, FM, in band.
9. Digipeater Wide: send `WIDE2-2` → confirm repeat as `WIDE2-1`; send
   `WIDE3-3` and `WIDE7-7` → confirm **dropped** (flood guard); send a malformed
   / over-length frame → confirm dropped, no crash.
10. Out of band: tune to an HF dial with the digipeater on → confirm **no**
    repeat (default allow-list is 6 m and up).
11. **M1 collision check:** while a frame is pending to repeat, have the second
    radio transmit continuously (hold the channel busy) at the moment of the
    repeat. Watch the SDR: confirm the 705 does **not** key over it (enable
    Busy-Channel Lockout for this test) and note whether any brief carrier
    escapes with BCL off.
12. Stops: Transmit OFF stops digi and beacon at once; EXIT (page close) stops
    them; leave the radio untouched for the Auto TX minutes and confirm keying
    stops (watchdog) — and that it does not resume until a touch. SWR fault
    while the digi keys → confirm it latches (`au.stopped`) and no automatic
    keying resumes until an operator touch.
13. Measure ARM RAM headroom, stack margin and code size on the real build
    (not measurable here).

## Bottom line

As written on this branch, SmartBeacon and the digipeater are safe to carry
forward to Bruce's bench check: tx_guard is untouched, both are bench-locked and
OFF at power-on, every key-up is on the one guarded path, FM/band-limited, and
the library's own-frame/dupe/flood/non-UI guards are sound and tested. Address
**M1** (listen-before-transmit timing / require BCL) and consider **L4** (status
+ stop clarity) before un-bench-locking, and have the operator settle the ID and
automatic-control questions above.
