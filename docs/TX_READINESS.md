# TX readiness: can every transmit source key once Transmit is ON?

A read-only scan of master (9da56adcc), `firmware/src`, 2026-12-23. Bruce
asked: "can you do a scan to make sure we can transmit everywhere when it
is turned on for testing and release". It is the reverse of the safety
reviews: it looks for paths that are blocked by accident, and lists the
deliberate locks so Bruce can decide which come off for the release.

Nothing was changed, built or keyed for the scan. CONFIRMED means read in
the code; PLAUSIBLE means inferred and not checked.

**Update 2026-12-26 (cloud/b4-rc-next, rc1-03, read-only):** several items
below moved since the scan. The app dead path (A1), the missing Auto TX
minutes setting (A2) and the short CW macro buffer (A3) are fixed on this
branch (A1: `tx_enable_carry` + `handover_tx_take` and `gen_tx` in XARA;
A2: SET > Function > Auto TX minutes, `tx_guard_auto_min`; A3:
`CW_KEY_TEXT` is 256). The build power cap `TX_GUARD_POWER_MAX_PCT` is now
100 and Max TX Power defaults to 100 %, `TX_AUDIO_ARM_ENABLED` is 1, and
the `GEN_TX_BENCH_*` and `DV_TX_BENCH_*` switches are all 1 (so B2, B3, B5,
B6 and B7 below are updated to the RC values). The rest of (A) and the
other (B) rows are unchanged from the scan; the on-air bench checks in
`firmware/docs/TX_STATUS.md` and `src/dsp/TX_AUDIO.md` are still to be done.

**Update 2026-12-29:** A4 to A9 are fixed as well, each with a test that
failed first (A4 3a122a88 and d7c73981, A5 f824bbc9, A6 7ed1a8f1, A7
3125573c, A8 e77c404f, A9 5453b976). Section (A) below is kept as the scan
found it; nothing in it is open any more.

## In short

- **The shared gate is sound.** In APP.BIN, with Transmit ON and the
  right unlock, every built source reaches `tx_guard_may_key`.
- **The FPGA makes no difference.** Once "TX on Test FPGA" is allowed,
  nothing in the transmit path treats fixed2 or VA3BPF's FPGA
  differently.
- **The US plan covers the IC-705's bands**, except three deliberate
  gaps: 60 m, 420-430 MHz, and a 3 kHz margin at the HF band edges.
- **Power can be raised to full.** Since the release candidate (Bruce,
  2026-12-24) the build cap `TX_GUARD_POWER_MAX_PCT` is 100 and Max TX
  Power defaults to 100 %; the user may lower it from the menu.
- **The app dead path is fixed (#109).** The Transmit switch and the
  TX-on-Test-FPGA allowance now carry into an app (XARA.BIN, FREEDV.BIN)
  in RAM (`tx_enable_carry` / `handover_tx_take`), and XARA's console has
  `gen_tx`, so an app can key once Transmit is ON. See the update note
  below for the other blockers listed in A.

## (A) Accidental blockers: fixes for branch bench-1223 (issue #109)

Each fix needs a test that fails first.

### A1. Nothing inside an app can key (XARA.BIN, FREEDV.BIN). CONFIRMED.

- **Transmit is forced OFF.** `apps/kit/app_kit.c:290` calls
  `tx_enable_load`, which forces Transmit OFF. Only APP.BIN's menu turns
  it ON, and the handover block does not carry it.
- **The test FPGA is refused for good.** `app_kit.c:233` resets the
  test-FPGA allowance, and nothing under `apps/` can allow it again.
- **XARA cannot be unlocked.** XARA.BIN's console has no `gen_tx`.
- **The tests miss it.** The FreeDV tests turn Transmit ON themselves.
- **Fix (Bruce to decide):** carry the Transmit switch and the test-FPGA
  allowance through the handover. Both are RAM only, so power-on still
  starts OFF. Add `gen_tx` to XARA's console.

### A2. "Auto TX minutes" has no setting. CONFIRMED.

- **No caller.** Nothing calls `tx_guard_set_auto_min`, so the
  operator-idle stop is fixed at 10 minutes. The docs (BBS.md,
  TX_STATUS.md, TX_WATCHDOG.md) tell users to set it in a menu row that
  does not exist.
- **The timed APRS beacon dies after its first 1-2 beacons** if nobody
  touches the panel. Its own 10-beacon and 12-an-hour limits can never be
  reached. FT8, WSPR and web PTT need a touch every 10 minutes.
- **The test misses it.** `test_aprs_tx timed` never runs the real
  watchdog.

### A3. CW macros of 96-160 characters are refused with the wrong reason. CONFIRMED.

- `CW_KEY_TEXT` is 96, but macros may be 160 characters.
- The screen blames KEY SPEED.

### A4. PSK TX disarms whatever else was armed, then fails. CONFIRMED order.

- It arms before checking that it can send, so it stops BBS AUTO or the
  APRS timer.
- FT8 and WSPR arm before checking too.

### A5. FT8/FT4/JT65 CQ with no GPS time says "waiting" and never keys. CONFIRMED.

- WSPR refuses honestly in the same case.
- PLAUSIBLE: FT8 and WSPR use only GPS time, not TIME SET or the network
  clock.

### A6. The hotspot in D-STAR is refused by the operator's saved R1 route. CONFIRMED path.

The route check runs for every source, but the hotspot sends its own
RPT1/RPT2.

### A7. A D-STAR R1 typed in CS but not in the repeater list can never be "chosen".

The only workaround is DIRECT. Duplex repeaters are always refused (a
missing feature, B21).

### A8. The page's mode and the sender's mode disagree. CONFIRMED.

- **RTTY:** the receive page accepts RTTY mode, but the sender wants USB
  or LSB.
- **SSTV:** send is USB only, although receive works in LSB and FM.

### A9. Docs that are now wrong

- SETTINGS_TX_MATRIX.md: the region default.
- app_kit.h and APPS.md: "Transmit as ShackBox left it".
- Every Auto TX reference (A2).

## (B) Deliberate locks after Transmit ON: Bruce decides for the release

**Decided for the release candidate (Bruce, 2026-12-25): everything on,
100 % power.** B2, B3, B5, B6, B7, B8, B9, B11 (its bench lock), B13 and
B20 (its lock; the sweep's own 5 % ceiling stays) are open at power-on;
`gen_tx lock NAME`, `dvtx lock NAME` and `hotspot lock` on the console
shut one until the next start. None of this was measured on the air: the
bench checks in `firmware/docs/TX_STATUS.md` and `src/dsp/TX_AUDIO.md` are
still to be done, into a dummy load. As before: Transmit OFF until
turned on (B1; remembered since 2026-12-26), the band plans (B4), B12, B14 to B18 and B22.

| # | Lock | What it refuses | How to lift |
|---|---|---|---|
| B1 | Transmit OFF until the operator turns it on (then remembered, 2026-12-26) | everything | SET > Function > Transmit (APP.BIN only, A1) |
| B1a | No touch on the radio since the start (2026-12-26) | everything but the mic PTT, the BT PTT and the key | a key, the screen or a dial |
| B2 | Build power cap 100 % (`TX_GUARD_POWER_MAX_PCT`, 2026-12-24) | nothing above full (10 % / 25 % / 50 % builds still cap there) | build flag |
| B3 | Max TX Power 100 % default (2026-12-24) | nothing; the user may lower it | SET > Function > Max TX Power 1/2/5/10/25/50/100 |
| B4 | Narrowest plan on every radio but Bruce's | US: 160 above 1.825, 80 above 3.540, 40 above 7.100, 6 m above 52, 2 m 146-148, 70 cm 431-432 and 440-450 | USB `tx region us`, Transmit OFF |
| B5 | ARM/USB transmit audio ON (`TX_AUDIO_ARM_ENABLED 1`, 2026-12-25) | nothing; PSK, Feld Hell, voice memory, ARDOP/Winlink over it, XARA and PC TX reach the audio path (on-air bench checks in `src/dsp/TX_AUDIO.md` still to do) | build flag to turn off |
| B6 | Bench locks `GEN_TX_BENCH_*` (21 kinds) all 1 (2026-12-25) | nothing: ft8, ft4, jt65, wspr, rtty, fskhell, feld, psk, olivia, sstv, dtmf, vmem, aprs, tbeacon, bbs, sweep, ardop, usbaudio, xara, webptt, freedv may key with Transmit ON | USB `gen_tx lock NAME` shuts one until a restart |
| B7 | DV TX settings honored (`DV_TX_BENCH_*` all 1, 2026-12-25) | nothing; the operator's DMR TG/CC, YSF, P25 NAC, NXDN RAN and M17 CAN are used | USB `dvtx lock MODE` shuts one |
| B8 | D-STAR DV memory and auto reply | memory SEND (also not wired), auto reply | `dvtx unlock reply` / `mem` |
| B9 | Hotspot net → RF | relayed calls | USB `hotspot unlock`, plus DV GW SETUP RF TX ON |
| B10 | Network Terminal | never RF (by design) | `netterm unlock` for the network side |
| B11 | Web PTT | the page's PTT | Web PTT ON, `gen_tx unlock webptt`, CONSOLE_PASSWORD; touch every 10 min |
| B12 | TX on Test FPGA | everything on an `FPGATEST.BIN` that is not the release's (SHA-256) | SET > Function > TX on Test FPGA, every start (APP.BIN only, A1) |
| B13 | FreeDV | not in APP.BIN; FREEDV.BIN not on the card | build it, `gen_tx unlock freedv`, then A1 |
| B14 | HF sideband not checked (`TX_GUARD_HF_SIDEBAND_CHECKED 0`) | SSB/data within 3 kHz of an HF band edge (e.g. 14.348 USB, 3.999 LSB) | build flag after the tinySA sideband step |
| B15 | 60 m | all of 5.3 MHz; in Canada's plan locked, `TX_GUARD_60M_CHECKED 0` (2027-01-02, #299) | Canada: the bench check, firmware/docs/TX_60M.md, USB `tx bench60m on [PCT]`. Every other plan: no |
| B16 | 420-430 MHz | 420-430 | build flag (no stock plan allows it) |
| B17 | 4 m | 70.0-70.5 (UK plan only) | USB `tx bench4m on` |
| B18 | Automatic-source limits | per-source tries, hourly counts, gaps; idle 10 min | code change (tested numbers) |
| B19 | KEYER and CW macros counted as automatic | a second SEND within 60 s is "too soon" | code change; probably too strict for contests |
| B20 | Sweep | sweep (own 5 % ceiling) | `gen_tx unlock sweep` |
| B21 | Not built | digipeater, fox and emergency beacons, satellite uplink (mic only), web mic, AllStar/EchoLink, Winlink over packet, DV memory SEND, dPMR TX, D-STAR duplex, VOX/AUTO TUNE, CTCSS encode | new code |
| B22 | Safeguards to keep | PTT Lock, TOT, SWR latch, no-calibration fold, battery, region hold, 470 MHz and up | as is |

## US band plan (Bruce's radio; any other radio after `tx region us`)

| Band | Range | Note |
|---|---|---|
| 160 m | 1.800-2.000 | |
| 80/75 m | 3.500-4.000 | |
| 60 m | refused | B15 |
| 40 m | 7.000-7.300 | |
| 30 m | 10.100-10.150 | |
| 20 m | 14.000-14.350 | |
| 17 m | 18.068-18.168 | |
| 15 m | 21.000-21.450 | |
| 12 m | 24.890-24.990 | |
| 10 m | 28.000-29.700 | |
| 6 m | 50-54 | |
| 2 m | 144-148 | |
| 70 cm | 430-450 | B16 for 420-430 |

- **Matches 97.301** for the bands the 705 covers. Every band has a
  calibration group.
- **Sub-band rules: the US plan only (since 2027-01-01, #266; PC-tested,
  radio check pending).** tx_guard checks that the whole emission stays in
  the band, in the licence class's segments when US License Class is set
  (97.301), and, with the US plan, that voice and pictures stay in
  97.305(c)'s phone and image segments and data in its RTTY and data
  segments (`tx_guard_seg_why`; CW anywhere). Sound from a PC (MOD Input at
  USB, PC TX, the console's `tx on`) is not judged: the operator keeps it
  in its segment. The other plans have no sub-band rules.
- **Margins at the band edge:**
  - CW and RTTY ±1 kHz;
  - AM ±5 kHz;
  - FM and DV ±8 kHz;
  - SSB and data 3 kHz, on both sides below 30 MHz (B14).

## Max TX Power and RF POWER

- **The ceiling** is the lower of the menu value and the build's 10 %.
  The menu row shows it, for example "25% (10% max)".
- **RF POWER** is clamped to the ceiling, then set through the radio's
  calibrated drive table. So it is not stuck at 1 %: it works up to the
  ceiling.

## (C) Paths with no "keys when allowed" test

1. **The radio-side gates.** No host test includes `drivers/radio.c`, so
   these are untested in it: Transmit OFF, battery, 200-400 MHz, DV My
   Station, the D-STAR route, the CW/sweep mode checks and the hotspot
   DV check. A small `tx_poll` harness would cover mic PTT, BT PTT,
   BK-IN, console `tx on`, and A6.
2. **The per-mode tests stub `radio_tx_ask`.** They prove the request,
   not the keying.
3. **`allowed_when_on` leaves sources out:** TBEACON, HOTSPOT, SWEEP and
   SWEEP_ID. It also tests only 146.52 FM.
4. **No keying test at all:** XARA, the digipeater (not built), and DV
   memory.
5. **Tests that hide a blocker:**
   - `test_aprs_tx timed` (A2);
   - the FreeDV tests (A1);
   - there is no app-kit transmit test.
6. **No per-band keying test** for the operator's own sources.

## Tonight's bench, in order (from the code)

1. SET > Function > FPGA: Open705 (test), then restart.
2. SET > Function > Transmit ON. Max TX Power up to 10 % takes effect.
3. An `FPGATEST.BIN` that is not the release's: TX on Test FPGA: Allow,
   after every restart. Any other: a touch on the radio after every restart.
4. On the USB console, unlock what is under test:
   - `gen_tx unlock NAME` for each data mode (`ft8`, `ft4`, `jt65`
     separately);
   - `dvtx unlock MODE`;
   - `hotspot unlock`;
   - `gen_tx unlock webptt`.
5. Set what each mode needs:
   - call and grid;
   - DV IDs;
   - a GPS fix for FT8, WSPR and APRS;
   - the radio mode: USB for FT8, WSPR, SSTV and Olivia; USB or LSB
     (not RTTY mode) for RTTY; CW for KEYER.
6. Touch the panel at least every 10 minutes for any automatic source.
7. These cannot key tonight whatever is unlocked:
   - PSK, Feld, VMEM, ARDOP, XARA and PC TX (B5);
   - anything inside an app (A1);
   - 60 m;
   - 4 m.
