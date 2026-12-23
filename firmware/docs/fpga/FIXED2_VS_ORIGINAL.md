# fixed2 vs VA3BPF's original Open705 FPGA: what changed, and what the tinySA should show

Date: 2026-12-23. A read-only review for the evening's bench test
(docs/BENCH_TINYSA.md). Nothing was built, simulated, keyed or loaded for
it. The numbers come from reading the RTL and doing the maths, or from the
12-20 build reports. The cocotb simulation was not re-run for this review.

Labels:

- **CONFIRMED**: read in the code or the files.
- **DERIVED**: worked out by maths from code that was read.
- **PLAUSIBLE**: an inference not checked.

## Sources

| What | Where |
|---|---|
| ShackBox master | `firmware/fpga`, unchanged since the import a1a222d3b (2026-12-16). Its only upstream commit is VA3BPF's 992620cf9 ("Our own FPGA ..."). |
| fixed2 source | Branch `fpga-fixed2` b25c55f8e (pushed). Only 12 files change, all under `firmware/fpga`: 3 RTL and 9 simulation files. |
| Upstream | va3bpf/Open705 tag v0.3.0 = 5c13e93. v0.3.0 through v0.7.0 all have the same `fpga/` tree. |
| Builds | Quartus 25.1std.0 Lite logs and timing summaries of the original, fixed, fixed2 and sportpair builds (kept off the repo) |
| Signal source and keying order | `firmware/src/dsp/tx.c` (tx_frame), `firmware/src/drivers/radio.c` (tx_on, tx_off), `firmware/src/drivers/alc_peak.c` |

### Is master's `firmware/fpga` the source of VA3BPF's FPGATEST.BIN (v0.3.0, 64aeef0a)?

**Yes. CONFIRMED.**

- **Same source as the release.** All 92 files under master's
  `firmware/fpga` have the same git blob hash as upstream `5c13e93:fpga`.
  The v0.3.0 release notes say it was "built from commit 5c13e93 with
  fpga/build.py trx".
- **The binary has been reproduced.** ShackBox's 2026-12-20 rebuild of
  the original produced trx.rbf with sha256 79b6e4e0, which, bit-reversed
  byte by byte, is exactly 64aeef0a.
- **The other builds match the same way:**
  - fixed2: 6b4b77ea → 32ef3025;
  - sportpair: → 0f5750e1;
  - fixed: → 52095cb9.
- **fixed2's source:** commit b25c55f8e records a rebuild byte-identical
  to 6b4b77ea, which is 32ef3025 on the card.

### A correction to earlier notes

VA3BPF's original **never clears** its transmit CICs. The line "tx.sv
cleared the CICs on any glitch while keyed (low FORL)" describes
ShackBox's own intermediate build, fpga-fixed (52095cb9): the one that
read FORL 1-4.

Compared with the original, fixed2's tx.sv makes two changes:

1. **txcic:** the CIC ticks come from fixed2's own frame counter, not
   from the frame toggle crossing clock domains.
2. **dropout fix:** re-phasing and clearing happen only while unkeyed.

## Differences (RTL only)

| # | File: lines (master → fixed2) | What changed | Why |
|---|---|---|---|
| D1 | `sport_in.sv` 34-37 → 43-46 | Slots taken at `count == 131` instead of `count == 3`; the halves of `sr` swapped (slot0 = sr[63:32], slot1 = sr[31:0]) | At count 3 the register holds the FRM-high word then the FRM-low word after it, so I(k) was paired with the Q sent before it (Q one frame late). At count 131 it holds FRM-low then FRM-high: the pair the SHARC writes (I, then Q). CONFIRMED by tracing the counts. |
| D2 | `cic_interp.sv` 18-22 → 25-30; 30-42 → 38-58 | New `clr` input that zeros every z, c and a register and ignores tick. Otherwise unchanged: gain 1344^4/2^42 = 0.742, SHIFT 42. | Lets tx.sv start each transmission from zero |
| D3 | `tx.sv` 42, 57, 67-68 → 64-68, 84-90, 104-105 | The CIC tick is no longer `tick1` (the toggle through two flip-flops). It is `ctick`, from an 11-bit counter `ph` (0..1343): exactly 1344 X_T9 clocks apart, at ph = 671, half a frame after the samples arrive. | The MCLK→X_T9 toggle crossing is untimed (trx.sdc). A tick gap of 1343 or 1345 while the signal changes leaves a permanent integrator error growing as t³ (DERIVED, F2). |
| D4 | `tx.sv` 78, 95-98 (new) | While **unkeyed**, a toggle more than 2 clocks from ph's 0 re-phases ph (ph <= 1) and clears the CICs for that clock. `near` = ph ≥ 1342 or ph ≤ 2. | Locks the counter to the frames: at configuration, while the PLL locks, and if frames stop and come back. Never done while keyed. |
| D5 | `tx.sv` 67-68, 86-90 (new) | `offc` counts clocks since the transmit bit dropped and stops at 1023. `clr` is held once the bit has been off for 1023 clocks (15.9 µs). Power-up value `clr = 1`. | Every transmission starts from zero. Nothing while keyed clears the CICs: a short drop only mutes the DAC, as in the original. |
| D6 | `tx.sv` comment 24-43 (new) | Documentation only | |
| unchanged | `tx_mix.sv`, `trx.sv`, `audio_clocks.sv`, `sport_out.sv`, `trx.sdc`, the live/idle gating, `vu_ok` = 1, HF_FILS | | Same NCO (12-bit phase table), same 12-bit DAC code (y[17:6]), same 25 MHz rule, same 1 ms idle watchdog |
| sim | Makefile; `test_sport_in.py` reframed; new `tb_sport_loop`, `tb_tx_path`, `tb_tx_link` and their tests; 2 new tests in `test_tx.py` | Not in the bitstream | These model the SHARC sending FRM-low first, plus toggle jitter, PLL-lock gaps and bit blips. 45/45 pass (12-20). Opposite sideband: fixed2 -110.1 dB, the original -14.0 dB (3 kHz tone). |
| build | Placement only | 9,762 vs 9,721 LEs. DAC bus clock-to-output, slow 100 °C corner: 8.27..9.79 ns (spread 1.52) vs 7.54..8.58 (spread 1.04). Fast corner: 4.76..5.63 vs 4.31..4.91. DAC outputs are unconstrained in every build. | See F4 |

## Findings, most important first

**F1. The sideband fix assumes the SHARC sends its FRM-low word first.
The bench is the only real check, and one reading on the original and
fixed2 answers it.** CONFIRMED (code), DERIVED.

- **The assumption.** D1 and every new simulation test assume SPORT2A
  sends I in the FRM-low half and Q in the FRM-high half after it. No
  capture proves it.
- **The error it causes.** With Q one sample out of step, the image of a
  baseband component at offset f is tan(πf/48 kHz) of it. It is the same
  on every band and mode.
- **If the assumption is right** (expected):
  - the original shows the tone plus a copy on the other side, at the
    levels in the 2c table below;
  - fixed2 shows the tone with the copy at the instrument floor.
- **If the SHARC sends the other way round:**
  - the original shows a clean tone with no copy, but on the wrong side;
  - fixed2 shows the wrong side and a copy at the tan level.
- **How to read it.** Whichever build shows the clean single tone gives
  the real word order. Repeat on fixed2 after at least one restart.

**F2. The original ticks its CIC straight from the untimed crossing and
has no reset.** CONFIRMED (code); the effect DERIVED.

- **How an error stays:**
  - a tick gap 1 clock long or short leaves a constant offset in the
    last integrator;
  - that offset shows at the output as e·t³/6, modulo 2^60;
  - it grows into a full-scale sweeping chirp, then noise, until the
    FPGA is reconfigured.
- **When it can happen:** crossing jitter, or the first frames while
  `pll_mclk` locks, with a changing signal at that moment.
- **12-20 evidence:** 72 steady key-ups and FORL matching the 0.742
  gain, so it likely did not happen then (PLAUSIBLE).
- **Signature on the tinySA:** a raised broadband floor or smear across
  the whole sweep, on the original only. It is there from the first
  key-up after a start and gone after a restart.
- **fixed2 is immune while keyed:** its own counter makes the ticks, and
  the CICs are held clear from configuration and again 16 µs after each
  unkey.

**F3. The FM/DV "mirror" is not a separate effect.** DERIVED.

- **What it does to an FM tone.** For z = e^{j(φ0 + β sin ωt)}, the lines
  at ±m follow |L±m|² = J_m²·(1 ± (−1)^m·sin(2πm·f_m/48k)·sin 2φ0). The
  carrier line is untouched.
- **Deviation is unaffected.** The Bessel-null reading and the width are
  the same on both builds.
- **The visible sign is unequal line pairs on the original.** It depends
  on the random start phase at each key-up:
  - 1 kHz tone: up to 1.1 / 2.3 / 3.5 dB on lines 1 / 2 / 3;
  - 2600 Hz tone: up to 3.0 / 6.4 / 11 dB.
- fixed2's pairs should be equal.
- **Read single sweeps:** MAX HOLD hides it.
- **DV with random data:** the error is an in-band distortion about
  13 dB down. A second radio's decoding shows it; the tinySA does not.

**F4. fixed2's DAC bus timing is about 0.5-1.2 ns later and 0.5 ns wider
at the hot corner, and no build constrains it.** PLAUSIBLE, low to medium
risk.

- **What it would cause:** if a bit's data edge comes near the AD9706's
  latch edge, codes are taken wrong. That means spurs or a raised floor
  on fixed2 only, worst at 21 and 24.9 MHz and when warm.
- **FORL cannot see it.**
- **Check:** the close-in floor (±50..500 kHz) and the wide sweep on all
  three FPGAs, again after about 10 min warm-up.

**F5. Many readings must be identical between the original and fixed2.**
CONFIRMED (code).

- **What must match:**
  - FM carrier level and FORL;
  - the FM carriers' harmonics and spurs;
  - carrier suppression;
  - AM, CW and RTTY (no Q);
  - the key-up and key-down edges;
  - the 25 MHz rule and the idle watchdog.
- **Why the edges match:** radio.c sets the transmit bit about 10 ms
  before the PA bias and clears it about 9 ms after cutting it, so
  fixed2's clear and refill always happen with the PA unbiased.
- **How to read it:** a difference in any of these points at placement
  (F4) or the set-up, not the RTL.

**F6. The 1 ms "frames stopped" watchdog cannot see a stopped SHARC, in
either build.** CONFIRMED (code).

- `got` comes from the FPGA's own `count`.
- A SHARC stopped with its line high gives about -1 LSB (practically no
  RF), and the watchdog never trips.
- Not testable on the bench.

**F7. SSB at 1 % drives the DAC at only about 25-80 LSB peak of 2048,
against about 380 for the FM carriers.** Same in both builds. PLAUSIBLE
that it matters.

- Quantization products are about 15-23 dB worse relative to the signal
  in SSB.
- Step 2b sweeps only FM carriers.

## What to expect at each bench step

The sideband figures assume F1 holds. Stock is the reference throughout.

**2a. Carrier and power, FM carriers (all three FPGAs)**

- Carrier dBm is equal on the original and fixed2 within about ±0.5 dB.
- FORL is as on 12-20: a few units below Stock, because the IF is 0.742
  of full scale (about 2.6 dB).
- A difference on fixed2 only → F4. A random high floor on the
  original → F2.

**2b. Harmonics and spurs**

- The two builds should match spur for spur.
- DAC images of the direct-synthesis HF bands sit at 64.512 ∓ f MHz.
  They are the same on both builds, must be taken out by the band LPF,
  and fall under -43 dBc:

  | Band | Images (MHz) |
  |---|---|
  | 160 m | 62.60 / 66.42 |
  | 80 m | 60.61 / 68.41 |
  | 40 m | 57.26 / 71.76 |
  | 30 m | 54.39 / 74.64 |
  | 20 m | 50.26 / 78.76 |
  | 17 m | 46.36 / 82.66 |
  | 15 m | 43.16 / 85.86 |
  | 12 m | 39.56 / 89.46 |

- Aliased DAC 2nd and 3rd products (PLAUSIBLE, low level):
  - 15 m: 2f at 21.81 MHz, about 460 kHz from the carrier and inside the
    band filter: take a narrow look;
  - 20 m: 3f at 21.76;
  - 17 m: 2f at 28.21;
  - 12 m: 2f at 14.61 and 3f at 10.34.

**2c. SSB 1500 Hz tone**

| Reading | Original (64aeef0a) | fixed2 (32ef3025) | Stock |
|---|---|---|---|
| Opposite sideband, 1500 Hz (copy 3 kHz away) | **-20.1 dBc**, the same on every band | at the tinySA floor | ≥ 50 dB (Icom) |
| 2600 Hz (copy 5.2 kHz away) | -15.3 dBc | floor | |
| Other tones | 300 Hz -34.1; 700 -26.8; 1000 -23.7; 1900 -18.1; 3000 -14.0 dBc | floor | |
| Two-tone 700 + 1900 Hz | copies at -26.8 and -18.1 | floor | |
| Wanted tone level | within 0.1 dB of fixed2 | reference | |
| Carrier suppression | same as fixed2 | same | ≥ 50 dB |

How to read 2c:

- A copy at the tan level on fixed2 and none on the original → F1 failed.
- A copy whose level changes with the band → analog, not this pairing
  fault.
- A smeared tone → F2 (original) or F4 (fixed2).

**2d. FM deviation**

- The Bessel null is at the same setting on both builds, with the same
  width.
- Unequal line pairs show on the original only. Read single sweeps (F3).

**Step 3 (fixed2)**

- It passes 2a, 2b and 2d like the original, and 2c at the floor, still
  clean after at least 2 restarts.
- If it shows noise, the sportpair-only build (0f5750e1) separates the
  cause:
  - noise there too → F2;
  - fixed2 only → F4.
- Do not use "fixed" (52095cb9).

**Steps 4, 5:** the FPGA is not in these paths. They should give the same
results on all three FPGAs.

**Step 8:** no RF.

## Risks in fixed2 a reading could reveal

1. **F1, reversed word order:** the copy shows on fixed2 instead of on
   the original.
2. **F4, DAC bus timing:** spurs or a raised floor on fixed2 only, when
   hot or at high frequencies.
3. **A counter never phased while unkeyed** (PLAUSIBLE, low risk): only
   if frames start while keyed. Normal starts phase it first.
4. **The CICs cleared by a long drop while keyed** (CONFIRMED, minor): a
   drop of the bit longer than 16 µs clears them and the output refills
   over about 104 µs. The ARM drops the bit only after the PA bias is cut.

## Worth measuring, not in the plan (both builds)

1. A wide sweep during the SSB tone at 1 % (F7), including the 15 m
   21.81 MHz spot.
2. The close-in floor ±50..500 kHz on all three FPGAs, cold and warm (F2,
   F4).
3. The FM pair balance in single sweeps with a 2600 Hz tone (F3).
4. The sideband check after a second restart on fixed2 (F1).
5. A zero-span envelope at key-up and key-down (97.307(a) clicks). The
   PA bias steps set the edges on every FPGA. Also look for a low
   pre-burst in the ~10 ms before bias.
6. A zero-span 10 s carrier, looking for dropouts while keyed.
7. DV or speech decoded by a second radio, original vs fixed2 (F3).
8. AM on an Open705 build: symmetric sidebands, no copy.
9. Not bench-testable: the stopped-SHARC case (F6).
