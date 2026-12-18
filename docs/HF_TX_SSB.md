# HF transmit: SSB's audio (MIC GAIN, COMP, TBW, the ALC)

Status: built and tested on the PC only. Nothing here has been on the air.
It changes how SSB's speech is shaped. It does not change when or how the
radio transmits. Every transmission still goes through the same safety
stack:

- SET > Function > Transmit (OFF by default);
- the Max TX Power ceiling (1 % by default) on the drive DAC;
- the SWR trip and fold-back;
- the time-out timer and the transmit watchdog (docs/TX_WATCHDOG.md).

## What there is

| Control | Where | Word | State |
|---|---|---|---|
| MIC GAIN | MULTI | `58 LL 00 vv`, `(vv/128)^2` on the microphone (dsp/main.c) | was already there, in every mode |
| TBW | the 22 word's low byte | WIDE 13, MID 19, NAR 1C (dsp/tx.c `tx_tbw`) | was already there |
| COMP | MULTI, 0 (OFF) .. 10 | `6A 00 00 LL` (dsp/txcomp.c) | **new** |

### COMP

- In USB and LSB only, and only on the microphone's audio. It does not act
  on the ARM's sound (FT8 and the other digital modes) or on the bench's
  7E test tones.
- The gain follows the speech's envelope: it rises in 1 ms and falls over
  150 ms. It is never more than the level's gain (1.5 dB a step, 15 dB at
  10) and never pushes the envelope past 0.5 of full scale. It never drops
  below 1, so it cannot gate the speech or make it quieter.
- It sits **before** the TBW filter (the Weaver stage), so its products
  are filtered like the speech. It also sits **before** the peak limiter
  (txlim.c, |z| at most 0.03), so COMP raises the average power and never
  the peak. Power is still set only by the drive DAC, under the Max TX
  Power ceiling.
- Host test results (tests/test_ssb_comp.c):
  - level 0 changes nothing;
  - a -20 dB tone comes out at -18.4, -12.4 and -5.8 dB at levels 1, 5
    and 10;
  - random bursts from -40 to +10 dB never exceed the ceiling (within
    1e-7);
  - two tones at COMP 10 put nothing above -80 dBc outside 300..2700 Hz;
  - the test tone and the ARM's sound pass through unchanged.
- radio.c sends the 6A word together with MIC GAIN (`mic_word`), and only
  to our SHARC program (`dsp_from_sd`): before each transmission, when
  MULTI turns, and while receiving.
- **Changed default.** A fresh COMP is now 0 (OFF); it used to show 5
  and do nothing. If the MULTI values were ever saved, the saved COMP
  value now takes effect. The MULTI popup shows OFF at 0.

### The ALC

The software ALC loop that was built here but compiled out (`TX_ALC_LOOP
0`, drivers/tx_alc.c, the SHARC's `6A 01` trim word) was never run and has
been removed: va3bpf's Open705 now has an ALC measured on the radio
(develop bf75c78), which ShackBox takes instead. Our limiter keeps SSB's
|z| at 0.03 until then.

## Bench checklist (with Bruce)

Setup:

- the radio into a 50-ohm dummy load rated for the full power;
- SET > Function > Transmit ON, Max TX Power **1 %**;
- an SDR on the dummy load's sampler (or a tee) through **50 dB of
  attenuation**;
- the USB console open (`log`), with short key-downs.

Checks:

- [ ] 14.200 MHz USB, COMP OFF, MIC GAIN 50: speak "one, two, three". The
      SDR shows the voice inside about 300..2700 Hz above the carrier
      frequency and nothing on the other sideband. Note the Po meter.
- [ ] Same with COMP 5, then COMP 10. The voice sounds denser in the SDR's
      audio. The **peak** power on the wattmeter stays the same as with
      COMP OFF (to within the meter's reading), and the average rises.
      No splatter: the SDR's waterfall stays 3 kHz wide with no new
      sidebands more than about 3 kHz away.
- [ ] 7.100 MHz LSB, COMP 10: as above, on the lower sideband.
- [ ] TBW NAR, MID and WIDE, with COMP 10: the bandwidth on the SDR
      follows (about 500..2500, 300..2700 and 100..2900 Hz).
- [ ] FT8 at COMP 10: the FT8 tone's level is the same as at COMP OFF
      (COMP does not touch the ARM's sound).
- [ ] The ALC meter while speaking at COMP 10: it should stay low,
      because our limiter is below the analog ALC. Note its reading.

## Left out, and why

- No COMP meter: the backend has no compressor reading. The COMP meter
  stays "not read", as before.
- No new screen text: OFF already exists (STR_RADIO_OFF, with Japanese).
