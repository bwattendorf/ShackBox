# Review: V/UHF deaf after a POWER-button cold start (report only)

Branch `cloud/b4-review-coldstart`. **No code changed. Nothing tried on a
radio: this is a read of the source and the docs only.**

## The symptom (as given)

- 25 MHz and up is nearly deaf after a POWER-button power-on.
- Normal after a console `restart` that keeps power on.
- HF (below 25 MHz) is fine both ways.
- Seen on beta.3 and beta.4.
- The log looks the same both ways: the sub-CPU is reset first, then ONE
  V/UHF oscillator set-up, and the lock line reads low (= locked).
- Earlier field note already in the tree (`drivers/sublink.c:271`, HW
  2026-12-18): "every V/UHF signal gone after a cold start, back after a
  warm one; 28 and 50 MHz, also on the LO, noisier".

## One fact that frames everything

The 64.512 MHz TCXO **X411** is "the reference of **every synthesizer**"
and its fine trim comes through a PWM → low-pass → VCONT (REFV, P8_14)
(`drivers/radio.c:110-118`). From 25 MHz up the sub-CPU's LMX2571 makes the
first LO from that reference; below 25 MHz the LO is **off** (FP = f, LO = 0)
(`docs/ic705/SUBCPU.md` §5.2; `drivers/radio.c:1137` returns "not bad" when
`hz < 25000000`). So "25 MHz and up deaf, HF fine" is exactly "the LMX LO /
its reference is wrong, the no-LO HF path is not". The 25 MHz boundary and
"28 and 50 MHz also affected" match this line for line.

The lock line (UNLK, P0_4; `drivers/radio.c:1123-1126`) is a **coarse PLL
lock**: a fractional-N PLL reads "locked" as long as it tracks its reference,
whatever the reference's absolute frequency or noise. So a reference that is
present-but-wrong or still settling still shows "locked". That is why **the
log looks the same both ways** and the firmware cannot currently tell the two
apart.

## Every difference between a cold start and a warm restart

Across `boot/main.c`, `drivers/power.c`, `drivers/lcd.c`,
`drivers/sublink.c`, `drivers/dsp.c`, `drivers/radio.c` and
`docs/ic705/SUBCPU.md`. "Cold" = POWER button, the radio rails PWRS (P7_15)
were off. "Warm" = console `restart`, PWRS left on.

| # | Area (file:line) | Cold start | Warm restart | Does it bear on V/UHF? |
|---|---|---|---|---|
| A | Radio rails PWRS — the TCXO X411, the LMX2571, the flash, FPGA, SHARC and RF front end all run on them (`power.c:27,40-50`; `main.c:921-926`; `lcd.c:127-130`) | PWRS were OFF; switched on in APP.BIN `main()` (`power_rails_on()` returns 1, `power_rails_were_off()` true). The TCXO and every analog supply are **cold and settling** | PWRS already ON (left by BOOT.BIN / the run before); `power_rails_on()` returns 0. TCXO and supplies **already warm and settled** | **Yes — this is the root difference.** |
| B | Image flash / FPGA / SHARC boot (`dsp.c:965-997`; `flash_wait.h`) | Waits for the rails: `flash_settle_left` (`FLASH_RAILS_SETTLE_MS` 50 ms) + the ID re-read loop; log says how long | Flash answers at once ("rails on from before") | Only the DSP boot. Already fixed (int16.2/.3); HF working proves it. **Not the V/UHF cause** — but note the pattern: the flash path *is* cold-aware, the LMX path (C) is **not**. |
| C | REFV + the one LMX init (`radio.c:148-159` `ref_start`; `radio.c:1121` `LMX_SETTLE_MS 100`; `radio.c:1165-1174` `sub_lmx_init`; `sublink.c:272-278` `sublink_radio_init` = reg 13 bit 0; `SUBCPU.md` §5.1/5.4/5.5) | `ref_start()` first drives the REFV PWM here, so the low-pass cap and the TCXO frequency are **just starting to settle**; `sub_lmx_init()` then waits a **fixed 100 ms** and does the single full LMX table write + R0 FCAL_EN (the VCO auto-calibration) against a reference that is **not settled yet** | Same 100 ms, but the reference is already settled, so the one FCAL calibrates correctly | **Yes — the mechanism.** No cold/warm allowance here, unlike (B). |
| D | When the LMX is re-calibrated (`SUBCPU.md` §5.5/5.7; `radio.c:1935-1936` `sub_lmx_again`; `radio.c:744,1929` `radio_set`→`radio_sub_apply`) | The first frequency gives one more LMX retune + R0 FCAL, still within ~a few hundred ms of `radio_init` — **still too early**. After that, FCAL re-runs **only** on an LMX register change (a band/MHz change) or a sub-CPU reset. **Nothing re-FCALs after the TCXO warms.** | Reference already settled, so no re-cal is needed | **Yes — explains why it stays deaf** until the user changes frequency or does a warm restart. |
| E | Sub-CPU reset + stock start block (`lcd.c:239` `sublink_start`; `sublink.c:227-261`; the early reg 13 = 03 init) | Sub-CPU is on a standby rail, warm both ways; SCRES pulse resets it the same way. Relative task timing (gui's splash/card wait vs dsp's `dsp_files_wait`) can differ, so the reset can land after `sub_lmx_init` → handled by `sub_lmx_again` (`radio.c:1935-1936`) | Same | **Mostly no.** The task says the order and the single init look identical both ways (again-count 0), so the race is not the cause. Worth one confirming read. |
| F | UNLK / P0_4 lock detect (`radio.c:1123-1126`; logged in `main.c:515-517,746-751`) | Reads "low" (locked) even though the reference is wrong/noisy | Reads "low" (locked), correctly | Explains why the bug is **invisible in the log**. |

## Ranked likely causes

### 1 — (most likely) The one LMX FCAL runs against a not-yet-settled TCXO reference on a cold start

Files/lines: `radio.c:110-159` (REFV / `ref_start`), `radio.c:1121`
(`LMX_SETTLE_MS 100`), `radio.c:1165-1174` (`sub_lmx_init`),
`sublink.c:263-278` (`sublink_radio_init`, reg 13 bit 0), `SUBCPU.md`
§5.1/5.3/5.4/5.5; the cold/warm supply split at `power.c:40-50` and
`main.c:921-926`.

Why: on a POWER-button start PWRS were off, so the TCXO X411 and the REFV
low-pass are cold and only just being driven (`ref_start()` is the first
thing to drive REFV, inside `radio_init`). `sub_lmx_init()` then waits a
**fixed 100 ms** and does the single LMX full-table write + R0 FCAL_EN. The
LMX VCO auto-calibration (FCAL) therefore picks a calibration against a
reference that is still moving / low → the first LO ends up off-frequency and
noisy → V/UHF deaf. On a warm restart the reference is already settled, so
the identical 100 ms and single FCAL come out right. HF is untouched because
it uses no LO. The coarse UNLK still reads "locked", so the log is the same.
This single mechanism explains **all** of the symptoms, including "noisier"
and "the log looks the same both ways".

The gap vs the already-fixed flash bug (B): `dsp.c` waits longer on a cold
start using `power_rails_on_ms()` / `flash_settle_left()`; `sub_lmx_init()`
has **no** such cold-start allowance — the only wait is the fixed
`LMX_SETTLE_MS`, and a grep of `radio.c` finds no `power_rails_*`/cold/warm
awareness at all.

### 2 — (plausible; really the tail of #1) The bad calibration is never redone after the reference warms

Files/lines: `SUBCPU.md` §5.5/5.7; `radio.c:1935-1936` (`sub_lmx_again` only
on a sub-CPU reset), `radio.c:1929` (`radio_sub_apply`). After the two early
FCALs, FCAL re-runs only when the LMX registers change (a band/MHz change) or
on a sub-CPU reset — not on a plain cold-start settle. So the wrong
calibration persists until the operator retunes or does a warm restart.

### 3 — (plausible, lower) V/UHF front-end / first-LO analog settling

Files/lines: `SUBCPU.md` §7.2 + open point 4 (RESPL, PC12, "goes to MAIN
UNIT 1/8 and the PA unit; what it resets is not known"); `radio.c:343-348`
(`rf_pins`/`rf_init`/`stock_outputs`/`tx_calibration`/`rx_calibration`),
`radio.c:686` (`front_end`). The software is identical both ways, but a
cold V/UHF analog chain (mixer/preamp bias, RESPL-reset blocks) could need
more settle than warm. `rx_calibration` only reads persistent EEPROM
(`radio.c:493-521`), so it is not itself a cold/warm difference. Secondary
to #1; a test (3a below) separates it.

### 4 — (low) Task-order race, sub-CPU reset vs the LO init

Files/lines: `lcd.c:239`/`sublink.c:227-261` (gui task) vs
`radio.c:349,1165-1174` (dsp task), reconciled by `sub_lmx_again`
(`radio.c:1935-1936`). The task reports the order and single init look the
same both ways, so this is unlikely; included only to be ruled out.

## Smallest receive-only bench tests (nothing transmits in any of these)

All are receive only. None keys the radio; none changes `tx_guard`, power,
the band plan or any limit. Use a steady known V/UHF signal: NOAA weather
162.550 MHz FM, a known 2 m / 70 cm FM repeater's output, or a bench signal
generator into the antenna port at a safe receive level.

**T1 — reproduce and bound (for cause #1/#2).** Supply/battery off ≥ 60 s,
then POWER on. Tune NOAA 162.550 FM; note the S-meter and audio. Then console
`restart` (power kept on) and re-check the same channel. Expect: deaf cold,
fine warm. This is the baseline.

**T2 — does it self-heal? (separates #1 pure warm-up from #2 stale cal).**
On a cold start, deaf on 162.550, **wait 2–5 minutes without touching
anything**, re-check.
- Comes good on its own → the TCXO was simply warming and the LMX tracked
  it (pure #1, slow reference).
- Stays deaf → the early FCAL is stale and not re-done (#2): the fix must
  re-calibrate, not just wait.

**T3 — force a re-FCAL by retuning (confirms #1+#2).** On a cold start, deaf
on 162.550, after ~30 s change frequency by > 1 MHz and back (e.g. to
146.000, then back to 162.550) so the sub-CPU rewrites the LMX registers and
re-runs R0 FCAL (`SUBCPU.md` §5.5). If it comes good → a single late FCAL
against a now-settled reference fixes it → points squarely at #1/#2.

**T4 — wideband vs narrowband (separates #1 reference-offset from a total LO
failure, touches #3).** On a cold start, compare a **WFM broadcast** station
(88–108 MHz, which also uses the LMX LO, ±75 kHz wide) against a **narrow**
2 m/70 cm FM or DV signal.
- WFM broadcast fine but narrow FM/DV deaf/noisy → a few-ppm reference
  **frequency offset** (tolerable wideband, fatal narrowband): strong
  support for #1.
- WFM broadcast also dead → a bigger LO failure (lean toward #3 / a gross
  reference fault).

**T5 — read the instruments, cold vs warm (read-only, confirms #4 is not it
and times #1).** Over USB console right after each start:
- `coldstart` — compare the reported rails state, the sub-CPU-start vs
  LO-init **order**, resets, "LO init asked again" count
  (`ui_cmd.c:585-619`). If identical and again-count 0 both ways, the race
  (#4) is ruled out.
- `info` — the "V/UHF LO: UNLK (P0_4) …" line (`main.c:515-517`): expect
  "low" (locked) both ways, which demonstrates the lock detect cannot see
  the fault.
- On a cold start, repeat `info` every ~30 s for 5 minutes on a steady
  carrier and watch the S-meter: a slow rise over minutes = TCXO warm-up
  (#1); no change = stale cal (#2).

**T6 — reference-offset size (optional, needs a signal generator).** On a
cold start vs warm, in USB or CW mode on a 2 m frequency, feed a known
carrier and read the audio beat / where the signal centres. If cold needs a
different dial offset to centre it, the reference is off by that amount
(ppm × frequency) — a direct measure of the #1 offset. Receive only.

## What would a fix look like (NOT done here)

Out of scope for this report, but to steer the bench work: make the LMX
reference path cold-aware the way the flash path already is — i.e. on a cold
start (`power_rails_were_off()`) give the TCXO/REFV a much longer settle
before the one FCAL, and/or re-run the LMX calibration (another
`sublink_radio_init`, reg 13 bit 0, which the sub-CPU answers with a full
table + R0 FCAL) after the reference has warmed, gated on the cold case so a
warm restart is unchanged. Any such change must not touch `tx_guard`, the
power cap, the SWR trip, the PA protection, the band plan, the watchdog or
any stack/RAM margin, and must keep `test_tx_paths` as strict. T2/T3 above
decide whether "wait longer" or "re-calibrate later" is the right fix.

## Done / tested / NOT tested

- **Done:** read the start-up path end to end — `app/main.c` (task order,
  the dsp-task reference-trim → `radio_init` → `radio_set` sequence),
  `drivers/power.c` (the cold/warm rail split), `drivers/lcd.c`
  (`lcd_on`/`sublink_start`), `drivers/sublink.c` (sub-CPU reset, the early
  vs the later radio init), `drivers/dsp.c` (the cold-aware flash wait),
  `drivers/radio.c` (REFV, `sub_lmx_init`, `sub_lmx_again`,
  `radio_sub_apply`, UNLK), `boot/main.c`, and `docs/ic705/SUBCPU.md`.
  Produced the cold-vs-warm difference table, a ranked cause list with
  file:line, and receive-only bench tests. No source changed.
- **NOT tested:** nothing was run on a radio (no radio in this session), no
  build, no simulator, no host tests — this task changed no code, so none
  were needed, but equally none were run. Every ranking is from reading the
  code and the docs; the bench tests (T1–T6) are what would confirm or rule
  out each cause on the real radio with Bruce.
