# cloud/battery-time: external DC and a confidence rating (library)

Built by a cloud session on 2026-12-24 with no radio, on branch
`cloud/battery-time` off `bench-1223`. It **extends** the existing
`crates/battery` runtime estimator (`docs/cloud/battery-left.md`) with the
two pieces the Ideas list still wanted from "Battery runtime estimate and
health check": a power source other than the pack (external DC), and a
confidence on the number it gives. PC-tested only, no radio. Nothing in
`firmware/`, `site/` or `CLAUDE.md` was touched.

## What was added

### External DC (`Estimator::push_external`, `Status::External`)

The IC-705 runs either from the BP-272 pack or from external DC (the 13.8 V
jack, or USB-C power). On external power there is no pack runtime to report,
so feeding its voltage through the pack curve would be meaningless. The
radio knows which source it is on from a hardware power-source indicator
(the same one upstream #49 shows on the status bar), so the firmware calls
the new `push_external(t_ms, mv, ma)` for external readings instead of
`push`.

- External readings have their own plausible voltage window,
  `EXT_MIN_MV`..=`EXT_MAX_MV` (4.5–16.5 V), covering USB-C at the bottom and
  the 13.8 V jack at the top; outside it the reading is rejected, as a
  pack reading outside 5.5–9.0 V already is.
- While the latest reading is external, `estimate()` and `minutes()` return
  `Status::External` (C code `-SBX_BATT_E_EXTERNAL`, i.e. `-6`) rather than
  a number. `on_external()` exposes the flag.
- The pack smoothing is **left untouched** by external readings, so
  unplugging external power and resuming ordinary `push` readings picks the
  pack estimate up where it left off (the long-gap trend reset still
  applies, so a spell on external power is not read as a voltage trend).
- `ma` is accepted for symmetry but not used: "time left" is only about the
  pack. The source byte reuses the struct's one spare byte, so the C
  `struct sbx_battery` layout and size (76 bytes) are unchanged (the old
  `_pad` is now `last_src`).

### Confidence (`Estimator::confidence` -> `Option<Confidence>`)

When there *is* a number, `confidence()` rates how far to trust it as
`Low`, `Medium` or `High` (or `None` when the estimate is any refusal,
external DC included). It docks a point for each independent weakness:

- **Thin data** — fewer than twice the minimum readings (`2*MIN_READINGS`)
  or under twice the minimum span (`2*MIN_SPAN_MS`).
- **A swinging voltage** — the fast and slow trackers more than half
  `SWING_MV` apart (a still-settling or noisy sensor; a full `SWING_MV`
  already refuses as `Unsettled`).
- **The flat middle of the curve** — state of charge between
  `CONF_FLAT_LO` and `CONF_FLAT_HI` per-mille (200..=750), where a Li-ion
  pack's voltage maps to charge poorly (Battery University BU-903); the
  steep ends read reliably, which is where "time left" matters most.
- **An unmeasured resistance under load** — the internal resistance never
  learned from a key-up *and* the receive IR drop it has to guess is more
  than `CONF_IR_OK_MV` (50 mV); a light receive load makes the guess
  harmless, so it does not dock then.

No weaknesses -> `High`, one or two -> `Medium`, three or four -> `Low`.

### C interface additions (`shackbox_battery.h`, `battery_if.rs`)

- `sbx_batt_push_external(e, t_ms, mv, ma)` — 0 / -1 (NULL) / -2 (out of
  range).
- `sbx_batt_confidence(e)` — `SBX_BATT_CONF_LOW`/`MED`/`HIGH` (0/1/2), or
  `SBX_BATT_CONF_NONE` (-1) when there is no number; `INT32_MIN` if NULL.
- New `#define`s: `SBX_BATT_E_EXTERNAL 6`, the confidence codes, and
  `SBX_BATT_EXT_MIN_MV` / `SBX_BATT_EXT_MAX_MV`.

Integers only; no float crosses the ABI (`abi_guard` still passes). The
struct layout and `sizeof` (76) are unchanged, so an existing
`struct sbx_battery` holder keeps working.

## Sources

`docs/PROVENANCE.md` row for the external-DC range: the IC-705's external
input is 13.8 V ±15 % (Icom's published IC-705 specifications), USB-C is
~5 V; the 4.5/16.5 V bounds are our own plausibility limits around those.
The BP-272 figures, the generic Li-ion curve and the BU-903 note on the
flat middle are the existing rows from `cloud/battery-left`.

## Checks run (this session, no radio)

- `cargo test -p battery` — 19 integration + 1 unit test, pass (7 new:
  external DC reported not a pack time, the external voltage range, battery
  -> external -> battery, confidence High at the ends / Medium in the flat
  middle / Low with several weaknesses, and None when refused).
- `cargo clippy -p battery --all-targets` — clean (the no-panic workspace
  lints included).
- `cargo test -p shackbox-ffi --lib battery_if` — pass (layout, the
  existing discharge test with a confidence check, and the new external-DC
  C-interface test).
- `cargo test -p shackbox-ffi --lib abi_guard` — pass (no float across the
  C ABI).
- `make test_battery` in `crates/shackbox-ffi/c` — the C host test built
  and linked against the real release `libshackbox_modes.a` and run:
  `test_battery: ok` (now also exercises external DC and the confidence
  call).
- `cargo build --release -p shackbox-ffi` and
  `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf` — both
  build, so the radio library still links.

Synthetic data only, as before: every test voltage is the documented curve
inverted with an ohmic sag added, so the tolerances reflect the arithmetic
and smoothing, not real sensor error, temperature or ageing.

## What was not done

- **Pack health / identification** (the other half of the Ideas item) is
  still not built: no worn-pack flag from the keyed-vs-rest sag, and no
  full-to-empty mAh count to tell a BP-272 from a BP-307 or measure fade.
  The estimator still takes the capacity as a parameter and does not learn
  it.
- External DC does not estimate anything about the *supply* (e.g. a sagging
  vehicle battery): it only recognises that the radio is on external power
  and stops reporting a pack time. The external current is accepted but
  unused.
- Nothing is wired into the firmware and nothing ran on a radio; the
  sub-CPU's voltage/current readings, their units, and the power-source
  flag must be confirmed on the radio before any of this is believed.

## cloud-rest (2026-12-24)

Pack health is still not done: the estimator learns the pack's resistance
only from receive-to-transmit sag, and with receive-side loads only (never
keying) there is no load step big enough in the data to measure it.
