# HF transmit: SSB's audio (MIC GAIN, COMP, TBW, the ALC)

Status: built and tested on the PC only. Nothing here has been on the air.
It changes how SSB's speech is shaped. It does not change when or how the
radio transmits. Every transmission still goes through the same safety
stack:

- SET > Function > Transmit (OFF by default);
- the Max TX Power ceiling (100 % by default) on the drive DAC;
- the SWR trip and fold-back;
- the time-out timer and the transmit watchdog (docs/TX_WATCHDOG.md).

## What there is

| Control | Where | Word | State |
|---|---|---|---|
| MIC GAIN | MULTI | `58 LL 00 vv`, `(vv/128)^2` on the microphone (dsp/main.c) | was already there, in every mode |
| TBW | the 22 word's low byte | WIDE 13, MID 19, NAR 1C (dsp/tx.c `tx_tbw`) | was already there |
| COMP | FUNCTION (on/off, second row), MULTI (level 0..10) | `6A 00 0E LL` (dsp/tx.c `tx_comp`) | from va3bpf's Open705 (develop bf75c78) |
| ALC | none: from the band and RF POWER | `6F 00 LLLL` (dsp/tx.c `tx_peak`; ARM drivers/alc_peak.c) | from va3bpf's Open705 (develop bf75c78) |

Both come from va3bpf's Open705 develop bf75c78 ("TX: an ALC for SSB and
AM, and COMP for SSB", MIT), measured by va3bpf into a dummy load. ShackBox
took them in with these changes (see docs/PROVENANCE.md):

- **One limiter.** Upstream's tx.c brought its own limiter. ShackBox keeps
  its look-ahead limiter (txlim.c, with its host-proven ceiling) and gives
  it upstream's peak as the ceiling: SSB's |z| at the peak, AM's audio at
  half the peak around a carrier of half the peak (never past 100 %).
- **The peak under Max TX Power.** The ARM's peak comes from RF POWER
  clamped to the Max TX Power ceiling (`alc_peak`, through
  `tx_guard_power`), as the drive DAC is. At the Max TX Power ceiling no
  RF POWER setting on any band gets a bigger peak than the ceiling's.
- **COMP on the microphone only**, USB and LSB only; never on the ARM's
  sound (FT8, the data modes, replay), nor on the 7E test tones. COMP is
  OFF by default (FUNCTION), level 5 when first turned on.

### COMP

- Upstream's compressor (tx.c `compress`): the gain follows the speech's
  peak (rises over 2 ms, falls over 150 ms), at most 2 dB a level (20 dB
  at 10), never below 0 dB, so it cannot make the speech quieter.
- It sits **before** the TBW filter (the Weaver stage), so its products
  are filtered like the speech, and **before** the limiter, so COMP raises
  the average power and never the peak.
- The COMP meter: while COMP is on and transmitting, the status word's
  type 1 subtype 1 carries the compression (dB x 10); "tx st" on the
  console prints it.
- Host test results (tests/test_ssb_comp.c): level 0 changes nothing; a
  -20 dB tone comes out at -17.9, -9.9 and 0.0 dB at levels 1, 5 and 10;
  random bursts never exceed the peak; two tones at COMP 10 put nothing
  above -79.9 dBc outside the TBW; the test tone and the ARM's sound pass
  through unchanged; AM and FM are never compressed.
- radio.c sends the 6A word (`comp_word`) only to our SHARC program
  (`dsp_from_sd`): at key-up and when FUNCTION or MULTI changes it.
  Console: `tx comp off|N` (not saved).

### The ALC

- Upstream's measurement [HW, va3bpf, 2026-12-18, dummy load]: below the
  radio's own ALC the RF follows the IF linearly, by a gain that depends
  on the band far more than on RF POWER (an IF of 1024/32768 gave 0.05 W
  at 24.9 MHz to 0.55 W at 3.6 MHz). `alc_level` (drivers/alc_peak.c, the
  table unchanged) picks the peak that puts the RF just into the radio's
  ALC for the band and RF POWER; radio.c sends it as `6F 00 LLLL` at
  key-up and when RF POWER changes.
- Upstream measured: a tone from 1x to 8x full scale gave 1.07-1.15 W at
  10 % and 4.1-4.3 W at 40 % on 3.6, 14.2, 24.9, 50.2 and 433.5 MHz, the
  ALC meter at 6-13 %. That was with upstream's limiter; ShackBox's
  limiter holds the same peak (host: 1x and 8x tones at 0.00 dB of the
  peak) but with its own attack and release, so the bench list below
  checks it again.
- Our earlier software ALC loop (compiled out, never run) was removed.

## Bench checklist (with Bruce)

Upstream's method, at ShackBox's power cap. Setup:

- the radio into a 50-ohm dummy load rated for the full power, with a
  wattmeter (PEP if there is one);
- SET > Function > Transmit ON, Max TX Power **1 %** (set for the bench);
- an SDR on the dummy load's sampler (or a tee) through **50 dB of
  attenuation**;
- the USB console open (`log`), with short key-downs.

Checks:

- [ ] **ALC, tone, at the cap.** USB, RF POWER 100 % (clamped to 1 %),
      the test tone `7E01xxxx` at full scale, then `7E04xxxx` (8x): on
      3.6, 14.2, 24.9, 50.2 and 433.5 MHz. The power is about 1 %'s
      (0.1 W) on every band, the same for 1x and 8x, the ALC meter low
      (upstream: 6-13 % at 10 %). Note each reading.
- [ ] **RF POWER under the cap.** At 14.2 MHz, RF POWER 1 %, 50 %,
      100 %: the power does not change (all clamped to 1 %).
- [ ] **AM.** 14.2 MHz AM, the tone at 1x and 8x: the carrier steady,
      the peak at most 4x the carrier's power (100 %), no splatter on the
      SDR.
- [ ] **COMP, speech.** 14.200 MHz USB, COMP OFF, MIC GAIN 50: speak
      "one, two, three". Then FUNCTION COMP ON at MULTI COMP 5 and 10:
      the voice sounds denser, the peak power stays the same, the average
      rises, the COMP meter (`tx st`) moves. No splatter: the waterfall
      stays inside the TBW. (Upstream measured COMP with a tone; ours
      leaves the test tones uncompressed, so use the microphone.)
- [ ] 7.100 MHz LSB, COMP 10: as above, on the lower sideband.
- [ ] TBW NAR, MID and WIDE, with COMP 10: the bandwidth on the SDR
      follows (about 500..2500, 300..2700 and 100..2900 Hz).
- [ ] FT8 at COMP 10: the FT8 tone's level is the same as at COMP OFF.
- [ ] CW (keyer and straight key) and RTTY: unchanged, at 1 %.
- [ ] Only then, if Bruce chooses: Max TX Power 10 %, the ALC tone check
      again against upstream's 1.07-1.15 W.

## Left out, and why

- No new screen text: COMP, ON and OFF already exist (STR_RADIO_COMP,
  STR_RADIO_ON, STR_RADIO_OFF, with Japanese).
