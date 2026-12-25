# Safety review of cloud/b4-aprs-tx (report only, no code changed)

Reviewer session: cloud/b4-review-aprs. Read-only. No firmware, test, tx_guard,
power, band-plan, watchdog or margin was changed by this review; this branch
holds only this document.

- **Reviewed commit:** `origin/cloud/b4-aprs-tx` = `1c7860fe` "SmartBeacon on
  the APRS page: movement-paced position beacon", one commit on top of
  `origin/beta4` (`25f87263`).
- **Scope of that commit (measured from the diff, not the branch name):** it
  adds **SmartBeaconing only**. The `cloud/b4-aprs-tx` item in
  `docs/cloud/BETA4_APPS.md` is "APRS page: beacon, smartbeacon, digi". The
  one-press **beacon** already existed on beta4 (unchanged here); **smartbeacon**
  is this commit; the **digipeater** is **not implemented** on this branch (see
  §4). So "digipeater loops" do not exist yet to review; they are flagged as a
  future item.
- **Not run:** no Rust/clippy/fmt/ARM build/simulator was run for this review;
  it is a source read of the diff and the files it touches. The author's own
  test results are not re-verified here. This is a review, not a test pass.

Files the commit touches: `app/aprs_rx.c`, `app/aprs_timer.{c,h}`,
`app/aprs_tx.{c,h}`, new `include/shackbox_smartbeacon.h`,
`tests/test_aprs_timer.c`, `tests/test_aprs_tx.c`, `tools/test_tx_fp.py`,
`tools/test_tx_paths.py`. `tx_guard.{c,h}`, the power cap, the band plan, the
SWR trip, PA protection, the watchdog, `RAM_MARGIN` and stack margins are **not**
touched (confirmed: the diff lists no such file).

---

## 1. Every way this branch can transmit, and its guards

The whole APRS transmit surface of `aprs_tx.c` is three `gen_tx_mode`s and
nothing else. `aprs_rx.c` has **no** transmit/arm/key call of any kind
(confirmed by grep), so receiving a frame never keys the radio.

`gen_tx_start()` appears at exactly two call sites and `gen_tx_arm()` at exactly
two call sites (pinned by `test_tx_paths.py`, see §3):

| Path | Mode | Armed (slot) | Source (rate) | Started in | Operator action |
|---|---|---|---|---|---|
| One-press beacon | `aprs_mode` | `GEN_TX_APRS` | `TXG_SRC_BEACON` | `aprs_tx_beacon()` | one press per beacon |
| Timed beacon | `timer_mode` | `GEN_TX_TBEACON` | `TXG_SRC_TBEACON` | `timer_send()` | one touch of TIMER arms; then automatic |
| **SmartBeacon (new)** | `smart_mode` | `GEN_TX_TBEACON` | `TXG_SRC_BEACON` | `timer_send()` | one touch of SMART arms; then automatic by GPS movement |

All three share these guards (unchanged from beta4):

- **Transmit OFF master switch is refused first.** `aprs_tx_beacon()` and the
  new shared `beacon_arm()` both check `tx_guard_enabled()` and return
  `TXG_TX_OFF` before any `gen_tx_arm()`. Ordering pinned by the path test.
- **Everything keys only through `gen_tx_arm()` + `gen_tx_start()`**, i.e.
  `gen_tx`/`tx_guard`. No `radio_tx_ask`/`radio_want_tx` or direct keying in
  `aprs_tx.c`.
- **FM only** (`.modes = 1u << RADIO_FM`); `beacon_arm()` also re-checks
  `radio.mode != RADIO_FM` → `TXG_NO_MODE`.
- **A call sign is required** (`station_from`) or the arm is dropped.
- **Operator touch required to arm** (`gen_tx_arm` returns `TXG_NO_OPERATOR`
  without one; confirmed by the new test `aprs_tx_smart_start() == TXG_NO_OPERATOR`).
- **Bench-locked.** `smart_mode.kind = GEN_TX_TBEACON`, and
  `GEN_TX_BENCH_TBEACON == 0`, so the slot is locked: `gen_tx_arm` returns
  `TXG_LOCKED` ("beacon locked (bench check first)") until Bruce runs
  `gen_tx_unlock`. SmartBeacon therefore cannot key on any user's radio until
  Bruce's bench check — same lock as the timed beacon.
- **OFF at power-on / never self-starts.** `smart_active` is a static that
  starts 0; `aprs_tx_smart_start()` is only reachable from the SMART key.
- **The automatic watchdog still bounds unattended keying.** `TXG_SRC_BEACON`
  has `tries = 10` (key-ups with no reply and no touch); after the budget the
  next ask is refused, `timer_send()` returns -1, and the timer stops with
  `APRS_STOP_LIMIT`. Rate/gap/hour caps are tx_guard's (see §2).
- **Stops on: Transmit OFF, dial moved, mode moved, disarm, a beacon refused or
  cut, page closed.** `aprs_timer_poll_smart()` runs the **same** `stop_check()`
  as the timed poll (shared helper), and `aprs_tx_stop()` still calls
  `aprs_tx_timer_stop()` when the page closes (smart shares the one slot).

**One arming slot for timed and smart.** Both arm `GEN_TX_TBEACON`; `beacon_arm()`
stops any running beacon before arming the other, so only one automatic beacon
can run at a time. Good — no way to run timed and smart in parallel.

## 2. Beacon rates

tx_guard's rate table is **unchanged** by this commit. The relevant rows
(`key_s, tries, per_hour, gap_s`):

- `TXG_SRC_BEACON`  = `{ 5, 10, 30, 60 }` — 60 s minimum gap, 30/hour.
- `TXG_SRC_TBEACON` = `{ 5, 10, 12, 290 }` — ~5 min gap, 12/hour.
- `TXG_SRC_DIGI`    = `{ 5, 0, 30, 0 }` — reserved, nothing uses it (§4).

SmartBeacon uses **`TXG_SRC_BEACON`** (60 s / 30-hour), not `TXG_SRC_TBEACON`.
This is intentional and documented in the commit: a moving station may beacon
faster than the 5-minute timed beacon. Points to be aware of (none is a tx_guard
change, all are the existing guarded path):

- SmartBeacon shares `TXG_SRC_BEACON`'s hour budget and 60 s gap with the
  **one-press beacon** (`aprs_mode`). So manual presses + smart beacons together
  cannot exceed 30/hour or come closer than 60 s. That sharing is conservative
  (good), not a leak.
- The *effective* rate is also bounded by SmartBeaconing's own fast-rate
  parameter (library default fast-rate 60 s, so the 60 s tx_guard gap is the
  real floor) and by `tries = 10` unattended before the timer stops.
- **Observation, not a defect:** SmartBeacon is 30/hour where the timed beacon
  is 12/hour, because of the source choice. That is by design and uses an
  existing source, so it is within "sends only through the existing guarded
  path". It does not weaken any guard. If Bruce wants smart capped to the timed
  budget, that would be a product decision, not a safety fix.
- A "due" decision that got stuck at 1 (e.g. a library bug returning due every
  second) is still capped by the 60 s gap, 30/hour and `tries=10` → stop. The
  gui task clears `smart_due` on a send or a refusal, so it cannot free-run.

## 3. test_tx_paths.py: is each rewritten check as strict? (the asked question)

Two hunks changed. Checks compared one-for-one against beta4:

1. **`gen_tx_start` call sites** — old: findall `== ["&aprs_mode, radio.hz,
   radio.mode", "&timer_mode, radio.hz, radio.mode"]`. New: findall
   `== ["&aprs_mode, radio.hz, radio.mode", "m, radio.hz, radio.mode"]` **plus**
   a regex pinning `m = tm.smart ? &smart_mode : &timer_mode` in `timer_send`.
   → **As strict.** Still exactly two `gen_tx_start` sites; `m` is pinned to the
   smart/timed pair, so no third mode can be started.

2. **`gen_tx_arm` call sites** — old: findall `== ["GEN_TX_APRS",
   "GEN_TX_TBEACON"]`, TBEACON arm in `aprs_tx_timer_start`. New: same findall,
   TBEACON arm now in `beacon_arm`. → **As strict** (still exactly two arms; the
   arm just moved into the shared helper).

3. **Transmit-OFF-first ordering** — old: checked in `aprs_tx_timer_start`. New:
   checked in `beacon_arm`, **plus** a new check that both
   `aprs_tx_timer_start` and `aprs_tx_smart_start` go through `beacon_arm()`.
   → **As strict / slightly stricter** (the ordering check now also covers the
   smart entry point).

4. **`timer_mode` shape** (own lock, `TXG_SRC_TBEACON`, FREQ, FM) — unchanged,
   **plus** a new `smart_mode` shape check (`GEN_TX_TBEACON` lock,
   `TXG_SRC_BEACON`, FREQ, FM). → **Stricter** (adds a constraint).

5. **`timer_send` call-site count** — old:
   `re.findall(r"\btimer_send\(\)", asx) == ["timer_send()"]` (exactly **one**
   occurrence in the whole file) AND in `timer_poll`. New:
   `...count("timer_send()") >= 1` AND in `timer_poll`.
   → **WEAKER — flagged.** The old check bounded `timer_send()` to a single call
   site (any stray second call would make the list length ≠ 1 and fail). The new
   `>= 1` no longer bounds the number of call sites; it only requires at least
   one and that one be in `timer_poll`. A later edit that added a `timer_send()`
   call **outside** `timer_poll` (e.g. a key handler forcing an immediate
   beacon) would still pass this check. The relaxation was *needed* because
   `timer_poll` now legitimately calls `timer_send()` twice (smart branch +
   timed branch), but the author relaxed further than necessary.
   - **Residual risk is limited, not zero:** an extra `timer_send()` would still
     require the TBEACON slot armed (via a touch through `beacon_arm`), go
     through `gen_tx_start`/tx_guard, and respect the rate/gap/bench-lock. So it
     could at most emit one extra beacon while already armed, inside the budget.
   - **Tighter formulation available** (suggestion for the author, not a change I
     am making): assert the two occurrences are **both inside `timer_poll`**,
     e.g. `body(asx,"timer_poll").count("timer_send()") == asx.count("timer_send()")`
     and `== 2`. That restores the "only called from the timed/smart poll" bound.

6. **New checks (additions, nothing replaced):**
   - `sbx_sb_*` (the hard-float SmartBeaconing library) is called only inside
     `aprs_smart_vfp()`, and **not** in the gui-task `aprs_tx_smart_start` or
     `timer_poll`.
   - `aprs_smart_vfp()` is called only from `aprs_task` in `aprs_rx.c` (the VFP
     task), and the count in `aprs_task` equals the count in the file.
   These are good, and they are what makes the `test_tx_fp.py` allow-list
   addition (below) safe.

7. The `gen_tx_disarm(GEN_TX_APRS)` in `aprs_tx_poll` check is unchanged (only a
   comment reworded). → **As strict.**

**`test_tx_fp.py`:** one entry added to `ALLOWED` — `app/aprs_tx.c:aprs_smart_vfp`
runs in `app/aprs_rx.c:aprs_task`. This is an allow-list *addition* (a new
float-using function is permitted), which by itself relaxes the FP-context
check; it is justified and guarded by the new `test_tx_paths.py` check (6) that
pins `aprs_smart_vfp` to the VFP task. This is a crash-safety (FPU context)
guard, not a transmit-path guard. As long as check (6) stays, the addition is
sound.

**Bottom line on test_tx_paths.py:** of the rewritten checks, four are as strict
or stricter and **one (the `timer_send` count, item 5) is genuinely weaker**,
with limited practical impact and an easy tighter formulation. No check was
deleted; both hunks modify checks in place.

## 4. Digipeater loops — not applicable on this branch

There is **no digipeater transmit path** in `cloud/b4-aprs-tx`. `TXG_SRC_DIGI`
exists only as a reserved tx_guard source labelled "APRS digipeater (not yet)"
with rules `{5, 0, 30, 0}`; nothing in the firmware keys it (grep shows only
the slot definition and tests referencing the slot). `aprs_tx.c` is asserted by
`test_tx_paths.py` to contain **no** `sbx_digi_*`, `sbx_ax25_*`,
`sbx_aprs_send_message` or `sbx_aprs_tx_pending` call. So:

- **No loop risk is introduced** (a digipeater re-transmitting received frames
  is what creates WIDEn-N loops/dedupe concerns; none of that machinery keys
  here).
- When the digipeater is built later, this review's concerns for it will be:
  dedupe of recently-seen frames, a WIDEn-N hop limit, a channel-busy check,
  the per-hour/gap budget on `TXG_SRC_DIGI`, and that a received frame can only
  trigger a hop within those caps and never bypass Transmit OFF / the bench
  lock. None of that is in scope for *this* commit.

## 5. Bad packets from the air

SmartBeacon's transmit decision (`aprs_smart_vfp`) is driven **only by the GPS
speed/heading**, never by received packets. `aprs_rx.c` keys nothing. So a
malformed or hostile received APRS frame cannot cause a transmit on this branch.
`aprs_smart_vfp` also range-checks the fix (`lat/lon` bounds, rejects 0/0) and
treats a glitchy fix as "delay the beacon," and the beaconed position itself is
read fresh at send time in `timer_send`/`where()`, not from the vfp decision —
so even a torn multi-field GPS read can at most mis-time a beacon, not send a
wrong or extra one past the budget.

## 6. Minor, non-blocking notes

- **Cross-task flags.** `smart_active`/`smart_reset`/`smart_due` are three
  one-way `volatile int` flags between the aprs (VFP) task and the gui task.
  Single-word, one writer each direction — the usual embedded idiom; no lock
  needed. `smart_due` is cleared by the gui task on send/refuse so it cannot
  free-run (see §2). No defect found.
- **Torn GPS read** in `aprs_smart_vfp` (lat/lon/speed/course read field by
  field from `volatile gps`): affects *timing accuracy* of the decision only,
  not safety, because the transmitted position is re-read at send time. Noted
  for completeness.

## Verdict

Within the single committed feature (SmartBeaconing), the transmit path is
confined to the existing guarded `gen_tx`/`tx_guard` arm+start flow, FM-only,
call-required, operator-touch-to-arm, **bench-locked** via the shared
`GEN_TX_TBEACON` slot, OFF at power-on, and bounded by the unchanged tx_guard
rate/gap/tries/watchdog. It cannot be triggered by received packets. tx_guard,
power, band plan, SWR, PA protection, watchdog and margins are untouched.

**One flag:** `test_tx_paths.py` relaxed the `timer_send()` call-site bound from
"exactly one occurrence" to ">= 1", which no longer bounds extra call sites
outside `timer_poll` (§3 item 5). Limited practical impact; a tighter check is
suggested. Everything else is as strict or stricter.

The "smartbeacon" piece of the item is present; the "digi" piece is **not built**
on this branch, so a digipeater loop/dedupe review is not yet possible.
