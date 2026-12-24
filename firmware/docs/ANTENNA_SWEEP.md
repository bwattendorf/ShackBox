# Antenna sweep: the SWR page's START (transmits)

Status 2026-12-18, branch `tx-sweep` (from `tx-all` 8f28fd9). Written and
tested on the PC only. **Nothing here has been on the air.** Locked by
`GEN_TX_BENCH_SWEEP 0` (app/gen_tx.h) until the bench checks below pass
on Bruce's radio.

The library's plan (shackbox-modes `docs/ANTENNA_ANALYZER.md`, option 1,
chosen by Bruce 2026-12-15) is the radio-only SWR sweep: step a carrier
across a band at low power and read the radio's own bridge at each step.
The radio gives FORL and REFL from two diode detectors on the ARM's own
10-bit ADC (AN2, AN3); no phase exists anywhere in that path, so the sweep
gives |Gamma| only: SWR, the lowest SWR and where, and the 2:1 bandwidth.
R + jX and a Smith chart need an external analyser (the library plan's
option 2).

## Bruce's decisions (2026-12-18), and where each is built

| Decision | Where | Test |
|---|---|---|
| The sweep alone may use up to 5 % power; everything else stays at Max TX Power (100 % by default) | tx_guard.c `tx_guard_sweep_ceiling` (the lower of `TX_GUARD_SWEEP_MAX_PCT` 5 and the build's `TX_GUARD_POWER_MAX_PCT`), `tx_guard_sweep_drive`, used by radio.c `tx_drive_of` only while `tx_guard_sweep_keyed()` | test_tx_guard `sweep_source`, test_sweep_tx `power_isolated`, `dummy_load`; test_tx_paths |
| A step over 5:1 unkeys at once, is marked "over 5:1", and the sweep goes on | tx_guard's trip as for anyone (2 passes, or the interrupt's 10 ms), or two readings over 5:1 in sweep_tx.c; `tx_guard_sweep_clear_swr` clears only a trip of the sweep's own keying | test_sweep_tx `antenna` (a dipole, an open line); test_tx_guard `sweep_source` |
| Into an antenna inside amateur bands only; short low-power carrier steps; the callsign in CW at the end of each sweep; no callsign, no start | sweep_tx.c `sweep_plan` (every step inside one allocation of the region's plan, checked by `tx_guard_freq`), again before every step, and tx_guard_may_key at key-up; CW mode carrier (the CW gate off: a steady carrier with the SHARC's 5 ms ramps); `cw_key_send_id` (TXG_SRC_SWEEP_ID) after the last step, on the lowest-SWR step | test_sweep_tx `plan`, `refusals`, `stops` (Japan's plan changed mid-sweep), `dummy_load` and `antenna` (the ID); test_cw_key `sweep_id` |
| Transmit ON and a real touch to start; its own tx_guard source and limits; bench lock; stopped by Transmit OFF, STOP, the page closing, any refusal, the watchdog | `sweep_start` (Transmit OFF first, then `gen_tx_arm(GEN_TX_SWEEP)`: the lock and a touch on the panel in the last 3 s); TXG_SRC_SWEEP / TXG_SRC_SWEEP_ID and `tx_guard_sweep_begin`; `GEN_TX_BENCH_SWEEP 0`; `sweep_poll` | test_sweep_tx `refusals`, `stops`, `limits`; test_gen_tx `locks` |
| The SWR page shows the plot, the minimum, the 2:1 bandwidth, the steps over 5:1 | swr_ui.c `sweep_update` | built for the radio and the simulator; not drawn on a radio yet |

## How one sweep goes

1. **START** (SWR page). Refused, with the reason as a note, unless:
   Transmit is ON (checked first); the sweep is unlocked (bench switch, or
   `gen_tx unlock sweep` on the USB console, not saved); the panel was
   touched in the last 3 s (the START press is that touch); the radio is
   up on ShackBox's DSP program and nothing else is transmitting or
   asked; SET > My Station has a callsign (`station_call`: the ID needs
   it); the dial is inside an amateur allocation of the region's plan.
2. **The plan**: 25 steps evenly from the allocation's low edge + 1 kHz to
   its high edge - 1 kHz (10 Hz steps), each checked as a CW carrier by
   `tx_guard_freq`; if any would leave the allocation the sweep is
   refused. So the sweep covers the band the dial is in: 20 m is 14.001 to
   14.349 MHz in 14.5 kHz steps, 2 m 144.001 to 147.999 MHz in 166.7 kHz
   steps. 60 m is not in the plan and is refused.
3. **The radio loop opens it** in tx_guard (`tx_guard_sweep_begin`):
   refused if an hour already had 6 sweeps (TXG_BUDGET), if the last
   sweep ended under 60 s ago (TXG_TOO_SOON), or nobody touched the radio
   for the watchdog's minutes. The dial and mode are kept to put back.
4. **Each step**: `radio_request(step, CW)`; once the radio is there and
   20 ms have passed, the band plan once more, then
   `radio_tx_ask(1, TXG_SRC_SWEEP)`. radio.c refuses a sweep step outside
   CW (TXG_NO_MODE), and tx_guard_may_key refuses it outside an open
   sweep, outside the plan, with no operator, or once the sweep has had
   20 s on the air. Keyed: the drive climbs from MIN to the sweep's 5 %
   point a DAC step per 10 ms (stock's slew), CW's steady carrier.
   From 40 ms on, each 10 ms reading (FORL, REFL through the band's SWR
   calibration) is checked: over 5:1 twice running, or tx_guard's own
   trip first: **over 5:1**, unkeyed at once; three readings in a row
   that agree (SWR within 0.1, FORL within 1/32): **steady**, that SWR
   kept, unkeyed at once. 600 ms with neither: unkeyed, marked unsteady
   (its last reading kept) or too weak (FORL never over the floor of 20).
   tx_guard cuts any step at 1 s whatever happens.
5. **After a step over 5:1** tx_guard's SWR latch is set (as for any
   trip); with the transmitter off the sweep clears it
   (`tx_guard_sweep_clear_swr`: only if the sweep's own keying set it) and
   goes to the next step.
6. **The ID**: after the last step, on the step with the lowest SWR
   (where the antenna takes it best; the plan checked again there),
   `cw_key_send_id(call, 20 WPM)`: the CW keyer's path, asked as
   TXG_SRC_SWEEP_ID, so at the sweep's 5 % and once per sweep (key-down
   20 s at most). If every step was over 5:1 no ID is tried (it would
   only trip; nothing usable went out: "every step over 5:1, so no CW
   ID"). An ID that trips is cut at once like a step, its trip cleared,
   and the sweep ends "the CW ID was refused or cut".
7. **The end**: the dial and mode put back, the sweep closed in tx_guard
   (the 60 s rest starts), disarmed.

## Every way it stops

All checked every 10 ms by `sweep_poll`, and each also by radio.c or
tx_guard on its own:

| Stop | What happens | Test |
|---|---|---|
| STOP (START while running) | stop written at the next poll; off at the radio task's next poll; no ID | `stops` |
| The page closing | `swr_ui_closed` calls `sweep_stop`: as STOP | `stops` |
| Transmit OFF | the sweep ends; radio.c cuts the step itself | `stops` |
| Locked or disarmed (`gen_tx lock sweep`, another mode armed) | ends | `stops` |
| Any refusal (the region hold, the band plan, the operator watchdog, the hour, the rest, the air time) | the sweep ends, tx_guard's note says why | `stops`, `limits` |
| The watchdog (no heartbeat: TXG_FAULT) | forced off by the interrupt; the sweep ends; the fault stays latched | `stops` |
| A step cut by a safeguard (time-out at 1 s, PA current) | ends (an automatic source that ran to its limit stops all automatic transmit until a touch) | test_tx_guard `sweep_source` |
| No SWR calibration on the band | the guard holds MIN; the sweep ends after its first step | `stops` |
| Too little power (3 steps in a row under the floor) | ends | `stops` |
| Another transmission, or the radio would not tune | ends | `stops` |

After a stop there is **no ID**: STOP means nothing more on the air.
That is a question for Bruce (see "Open").

## The 5 % and how it is kept to the sweep

- `tx_guard_sweep_keyed()` is 1 only while the transmitter is keyed
  (`st.keyed`), a sweep is open (`tx_guard_sweep_begin` .. `_end`), and the
  keying's source (the source tx_guard granted at key-up) is TXG_SRC_SWEEP
  or TXG_SRC_SWEEP_ID. Those two sources are refused by
  `tx_guard_may_key` unless a sweep is open; outside tx_guard only
  sweep_tx.c (its steps) and radio.c (its CW-only refusals) name
  TXG_SRC_SWEEP, and only cw_key.c (`cw_key_send_id`) and radio.c name
  TXG_SRC_SWEEP_ID (tools/test_tx_paths.py checks this, and that only
  sweep_tx.c calls `cw_key_send_id`, `tx_guard_sweep_begin/_end/_clear_swr`).
- radio.c `tx_drive_of` returns `tx_guard_sweep_drive` only under
  `if (tx_guard_sweep_keyed())`; everything else goes through
  `tx_guard_drive_target`, unchanged, capped by `tx_guard_ceiling()` (Max
  TX Power under the build cap). `tx_guard_sweep_drive` returns MIN when
  it is not the sweep's keying, so a wrong call can only lower power.
- The sweep's ceiling is `min(TX_GUARD_SWEEP_MAX_PCT 5, TX_GUARD_POWER_MAX_PCT)`:
  it never goes over the build's ceiling, and Max TX Power, RF POWER and a
  drive set by hand neither raise nor lower it. Folded back (SWR over 3:1)
  or powered down (temperature): MIN, as every transmission.
- Tests: test_tx_guard `sweep_source` and test_sweep_tx `power_isolated`
  key every other source while a sweep is open and check each is held to
  Max TX Power (1 %), by hand too; the sweep's keying gets the 5 % point;
  closed, nothing gets it.

## tx_guard's limits for the sweep

| Limit | Value | Where |
|---|---|---|
| A step's key-down | 1 s (sweep_tx.c lets go by 0.6 s) | `tx_guard_rules[TXG_SRC_SWEEP].key_s` |
| The sweep's time on the air (steps) | 20 s | `TX_GUARD_SWEEP_AIR_MS` |
| Sweeps an hour | 6 | `tx_guard_rules[TXG_SRC_SWEEP].per_hour` |
| Rest between sweeps | 60 s from the last one's end | `.gap_s`, `tx_guard_sweep_end` |
| Sweeps without an operator touch | 5 (every START is a touch anyway) | `.tries` |
| The ID | once a sweep, 20 s at most | `TXG_SRC_SWEEP_ID` |
| No operator | the watchdog's minutes (10 by default): refused | as every automatic source |

These numbers are mine, not Bruce's: change them in tx_guard.c (and
docs/TX_WATCHDOG.md) as the bench shows what a sweep needs.

## Bench checks (Bruce; in this order, each before the next)

Everything with Transmit ON, Max TX Power at 1 %, a callsign set, the
sweep unlocked from the USB console only for the session
(`gen_tx unlock sweep`), and the console log open (`log` shows each
step's "TX on" and "TX off after N ms: FORL ..."). Never into an antenna
before step 3.

1. **Dummy load, power and spectrum.** 50-ohm dummy load through a
   wattmeter; an SDR through about 50 dB of attenuation on the same line
   (a tap or a sampler; the SDR's input below its limit). 20 m first,
   dial 14.150 CW, START.
   - [ ] The wattmeter never shows more than the 5 % point (about 0.5 W on
         this radio's table; the reading at each step, peak hold if it
         has one). Compare: a mic-PTT carrier at Max TX Power 1 % shows
         about 0.1 W, and stays there while a sweep is open.
   - [ ] The SDR shows 25 short carriers stepping up the band, each with
         clean edges (CW's 5 ms ramp: no clicks wider than a few hundred
         Hz), nothing outside 14.000-14.350, no carrier between steps.
   - [ ] Then the callsign in CW at 20 WPM on the lowest-SWR step's
         frequency (on a dummy load: about anywhere; the page's ring
         shows which), readable (decode it), at the same power.
   - [ ] The page: every dot near 1.0:1 (the dummy load), "min" about
         1.0-1.2, 2:1 bandwidth ">348 kHz" (runs off both ends), no red.
   - [ ] Each step's key-down in the log: under 600 ms (note the typical
         value: the drive's slew from MIN to 5 % is most of it), the
         sweep's total under 20 s.
   - [ ] STOP mid-sweep: the carrier ends at once, no ID, the dial back.
         Transmit OFF mid-sweep: the same. Closing the page: the same.
   - [ ] A second START at once: refused "too soon after the last"; after
         60 s: allowed.
   - [ ] Repeat on 40 m, 10 m, 6 m, 2 m and 70 cm (the steps cross relay
         and filter changes on HF; each step is keyed afresh, so watch the
         SDR for anything at a step's start).
2. **A known mismatch** (a 2:1 load, e.g. 100 ohm or 25 ohm, then an open
   or a short, still with the wattmeter and the SDR).
   - [ ] 2:1 load: dots near 2.0, min about 2.0, "2:1" bandwidth shown or
         "none" (the meter's calibration at the 5 % point decides: write
         down what it shows against the known 2:1).
   - [ ] Open or short: every step red at the top, "over 5:1: 25", each
         step's carrier on the SDR only a few tens of ms (the trip), the
         sweep still runs to its end, and no ID is sent ("every step over
         5:1, so no CW ID").
   - [ ] The 2:1 load swapped for the open mid-sweep: the steps after
         the swap red; the ID (on an earlier step, now into the open)
         cut by the trip at once, the page "the CW ID was refused or
         cut", and a mic PTT afterwards not refused.
   - [ ] After it, a mic PTT is not refused "high SWR (latched)" (the
         sweep cleared its own trips).
3. **An antenna, inside a ham band** (Bruce's decision: antenna allowed,
   ham bands only). A resonant antenna for one band, the dial in that
   band.
   - [ ] The dip where the antenna is known to be resonant (compare a
         NanoVNA or the stock radio's SWR graph), within a step.
   - [ ] The steps on the SDR (a nearby receiver, or the SDR on a small
         antenna) all inside the band, the ID at the end.
   - [ ] Not before steps 1 and 2 have passed. Set `GEN_TX_BENCH_SWEEP` 1
         only after all three.

## Open

- **ID after a stop**: the ID goes out only after a sweep that ran to its
  end. A sweep stopped early (STOP, Transmit OFF, a refusal) sends no ID:
  the steps already sent were short carriers, but 97.119 asks for the
  call at the end of a communication. Bruce: is "stop means stop" right,
  or should STOP still send the ID?
- **Frequency held while keyed**: each step is its own key-up (radio.c
  holds the frequency while transmitting), so on HF each step switches
  the T/R relay (25 relay cycles a sweep). A retune while keyed inside
  one band record would be faster and quieter; it is a radio.c change
  for later (the earlier research, step 2).
- **The meter at the 5 % point**: |G| uses the radio's SWR calibration,
  made near full power; at the 5 % point the diode detectors are in their
  square-law region and directivity is poorer. Bench step 2 tells how far
  off it is; a scalar open/short/load calibration at the sweep's power,
  per band, is the cheap fix if needed.
- **The library's `antenna` crate** (`sbx_ant_*`) is not used: its sweep
  stops after three readings over its trip (10:1 by default), and its 2:1
  bandwidth is computed from the readings it took itself, so it cannot
  express Bruce's "over 5:1, mark it and go on". The firmware computes
  the plan, the minimum and the 2:1 bandwidth itself (sweep_tx.c,
  host-tested). Library change suggested (not made here): a
  mark-and-continue mode (`sbx_ant_set_trip` with "mark, don't stop", and
  an over-limit marker in `sbx_ant_reading`), or a call that summarises
  readings given to it (frequency, SWR x 10 or "over"), so both can share
  one analysis.
