# SSB transmit audio: limiter, TBW, source 4 (the ARM's sound)

What our SHARC program (`src/dsp`) does to transmit audio in USB and LSB,
the words that control it, its levels, and the bench checks that must
pass before the ARM may use source 4 (`TX_AUDIO_ARM_ENABLED`).

**Status: groundwork. Host-tested only. Nothing here has been run on a
radio or on air.** The limiter and TBW change microphone SSB too; source 4
is reachable only by hand (`dsp w 7B000004`) until the define is 1.

Evidence tags as in `docs/ic705/DSP.md`: [HW] measured on a radio, [VM]
seen in the emulator, [host] measured by `src/tests/test_ssb_tx.c`,
[inferred], [open].

## The chain

```
 source (7B) ── high-pass 40 Hz ── x MIC_GAIN (10) or DATA_GAIN (1, source 4)
   ── Weaver: shift by -fa, low-pass (hi - lo) / 2 on I and Q, shift by +fa
   ── x 2 PEAK ── peak limiter on |z| (txlim.c) ── LSB: conjugate
   ── 5 ms raised-cosine key ramp ── conjugate (the FPGA's IF is mirrored) ── SPORT2A
```

`fa = (lo + hi) / 2`, lo and hi from the TBW. A full-scale audio tone gives
`|z| = peak`: `PEAK = 0.03` of full scale until the ARM sends the ALC's
peak for the band and RF POWER (the `6F` word, upstream's ALC, va3bpf/Open705
bf75c78; `drivers/alc_peak.c`, under Max TX Power), which is then also the
limiter's ceiling. docs/HF_TX_SSB.md has the ALC and COMP.

## The words

| Word | Who sends it | What it does |
|---|---|---|
| `22 aa aa tt` | ARM, with every mode change | `tt` = TBW for the next transmission (below) |
| `7B 00 00 ss` | ARM (`bt_audio_words`) | transmit source: 0 microphone, 2 USB codec slot 0 (Bluetooth headset), 3 slot 1 (PC USB sound card [inferred]), **4 the ARM's sound on DCR_PLAY** (new); 1, 5-7 microphone |
| `6F 00 LLLL` | ARM at key-up and when RF POWER changes (`alc_word`); by hand for the bench | the ALC's peak = the limiter's ceiling, `LLLL / 32768`, at most `0.5`; `6F000000` back to `PEAK` (0.03). (Was `7E 10 LLLL` before upstream's ALC) |
| `6A 00 0E LL` | ARM at key-up and when it changes (`comp_word`) | COMP on (E 1) at level LL 0..10 (upstream's) |
| `7E 01/02/03 LLLL`, `7D` | by hand | test tone, two tones (700 + 1900 Hz), IF tone (unchanged) |
| `75 00 00 01` | by hand | loopback: the transmitter into our own receiver, nothing to the FPGA (unchanged) |
| `7C 01 0001` | by hand | stream the selected source to the ARM (`scope dv`); for source 4 the faded sample |
| `DB000070` | by hand (status poll) | the limiter's least gain since the last ask, `x 32768 + 0x10000` (`0x18000` = no limiting, `0x14000` = -6 dB) |
| `DB000071` | by hand | the limiter's level-guard hits `+ 0x10000`; must stay `0x10000` |
| `DB000072` | by hand | source 4's state `+ 0x10000`: 0 off, 1 idle, 2 fading in, 3 live, 4 fading out |

DCR_PLAY's sound word (unchanged, `drivers/play_tx.c`): bits 31..16 a
16-bit sample, bits 15..8 = 1, one per 48 kHz frame.

## Levels

* **Ceiling**: the ALC's peak from the ARM (the `6F` word), `LIM_CEIL = 0.03`
  of full scale (`txlim.h`) until one comes. Provenance: upstream's
  measured gains per band (va3bpf, into a dummy load, 2026-12-18; see
  docs/HF_TX_SSB.md).
* **Microphone, sources 0/2/3**: as before: MIC GAIN (`58`), `76` for the
  headset, then `MIC_GAIN` 10 (a guess). Speech now drives the limiter
  instead of the radio's ALC.
* **Source 4**: fixed. ARM full scale (Q15 `32767`) = a full-scale tone,
  `|z| = PEAK` = the ceiling; no MIC GAIN. A single tone at full scale just
  touches the ceiling (the Weaver filter's +0.5 dB ripple: least limiter
  gain 0.984 [host]); keep single tones at about -1 dBFS or below.
  Multi-tone signals (VARA: about 9 dB peak to average) are held at the
  ceiling by the limiter.

## The limiter (`txlim.c`)

Look-ahead on the complex baseband, after the Weaver stage. On `|z|`, not
the audio, because an SSB envelope's peaks are not the audio's (the
filter makes new ones); a real gain on I and Q keeps the phase and adds
only the spectrum of its own changes.

* Gain each sample needs `r = min(1, C / |z|)`; held at its minimum over
  95 samples; released towards 1 with a 100 ms time constant; averaged
  twice over 48 samples (a 2 ms triangular attack); `z` delayed 94 samples
  (1.96 ms) to meet it. By construction `|out| <= C`.
* Level guard after it: rounding above `C` scaled back, non-finite input
  zeroed and counted.

Host figures [host]:

| Test | Result |
|---|---|
| 1 kHz burst +12 dB over | peak out = C to +2e-8; at C from the first sample (look-ahead) |
| random tones and jumps, -10..+20 dB | worst `|out| / C - 1` = +1.4e-7 |
| release after the burst | follows `1 - 0.75 e^(-t / 100 ms)` to 1e-4 (0.7242 at 100 ms) |
| two tones 700 + 1900 Hz, +6 / +12 dB PEP over | IM3 -131 dBc, IM5 -147 dBc (the gain does not move: the 0.83 ms beat is inside the 2 ms window) |
| two tones 1000 + 1300 Hz, +6 / +12 dB over | IM3 -58 / -50 dBc, IM5 -70 / -61 dBc |
| either pair, -6 dB (not limited) | IM3 below -114 dBc |
| anything else, -24..+24 kHz | at or below the Weaver filter's own floor, -80 dBc (opposite sideband) |
| hard clip of `|z|` at C instead, +6 dB | IM3 -13 dBc (for comparison) |

## TBW (`tx_tbw`, `22` word low byte)

Stock's ARM sends WIDE `13`, MID `19`, NAR `1C` [VM, DSP.md "NB and NR
levels, TBW, COMP"]. Read as bits 3..2 = low edge index (100, 200, 300,
500 Hz), bits 1..0 = high edge index (2500, 2700, 2800, 2900 Hz)
[inferred: DSP.md's reading; the IC-705 menu's defaults WIDE 100-2900,
MID 300-2700, NAR 500-2500 are as recalled, not checked against the
manual or the radio's menu]. A byte without bit 4: MID. The ARM sends
`radio_ssb_tbw` (default **MID**, the 300-2700 Hz Open705 always
transmitted; no UI sets it yet). Taken at each transmission's start.

| TBW | Edges | at the edges | flat | -6 dB | stopband | opposite sideband |
|---|---|---|---|---|---|---|
| WIDE `13` | 100-2900 | 0.00 dB | 0.50 dB | 65 / 2936 Hz | -81 dB at 3390 Hz, -80 at 3400 | **-35 dBc at 100 Hz, -50 at 200**; -80 from 350 Hz |
| MID `19` | 300-2700 | 0.00 dB | 0.50 dB | 269 / 2732 Hz | -82 dB at 3120 and 3200 Hz | -94 dBc at 300 Hz; -80 from 550 Hz |
| NAR `1C` | 500-2500 | 0.00 dB | 0.47 dB | 474 / 2526 Hz | -82 dB at 150 and 2850 Hz, -95 at 3000 | -96 dBc at 500 Hz; -80 from 750 Hz |

[host; tone at half the ceiling, levels against the passband's centre.]
WIDE's lowest audio is a Weaver limit: audio `f`'s image sits `2 lo` from
the low-pass's edge, too close for its transition band at `lo = 100 Hz`.

## Source 4 (`txsrc.c`)

* Delay 288 samples (6 ms): fade 240 (5 ms, raised cosine) + stale 48 (1 ms).
* Start (a sample after silence): faded in over its first 240 samples.
* Stop (48 frames with no sample): the 240 samples up to the last one are
  still in the delay and are faded out there; the sound reaches 0 on its
  last sample. A gap of up to 47 frames passes unfaded (zeros).
* Deselected: silent at once, delay cleared. **Change the source only
  between transmissions**: a switch while transmitting is a step.
* Cost: a few operations a frame; 240 multiplies in the frame a stop is
  seen; a 240-word table made once.

ARM API (`drivers/radio.h`): `radio_tx_audio_source(src)`
(`RADIO_TX_AUDIO_AUTO` -1, `MIC` 0, `HEADSET` 2, `USB` 3, `ARM` 4) and
`radio_tx_audio_feed(s, n)` (48 kHz int16, about 20 ms ahead through
`play_audio_put`). Both return -1 and do nothing unless
`TX_AUDIO_ARM_ENABLED` is 1 (default 0). Neither keys the transmitter.

## Bench checks before `TX_AUDIO_ARM_ENABLED` = 1

From the SSB transmit-path research (`docs/SSB_TX_PATH.md` in
shackbox-modes, section 4). Into a dummy load, RF POWER 10 % or less, an
attenuator to an SDR. The SWR, power and duty-cycle checks of the transmit
safety notes apply to every step. Record band, RF POWER, source and level
for each result.

Before RF:

* **B0** `test_ssb_tx` passes (opposite sideband >= 60 dB from lo + 250 Hz,
  no carrier: -195 dBc with a tone, `|z|` 4e-24 with silence; TBW edges;
  limiter never over its ceiling). Done [host]. The modulator makes no
  carrier; any on the radio comes from the FPGA or DAC (B4).
* **B1** Loopback (`75000001`) and the probe (`7C010001`, `scope dv`) with
  `7B000004` and an ARM tone: the source reaches the modulator at the
  expected level; with `7B000003`: which IC301 slot the PC's audio is in.
  `DB000072` goes idle, fading in, live, fading out, idle as the ARM starts
  and stops; `DB000071` stays `0x10000`.

On the dummy load, at least one low, one middle and one high HF band,
then 6 m, 2 m and 70 cm:

* **B2** HF basics: the right LPF (harmonics at least 43 dB down), relays
  back to receive after, FORL / REFL / IDL plausible.
* **B3** Orientation: USB 1 kHz tone (`7E01xxxx`, `7D0003E8`) at dial
  +1 kHz, LSB at -1 kHz. HF has never been checked.
* **B4** Carrier: source silent with PTT on, then a full-drive 1 kHz tone:
  carrier at least 50 dB below PEP (stock's figure as recalled: check the
  manual; measure stock the same way).
* **B5** Opposite sideband at 300, 1000, 2500 Hz: at least 50 dB down, for
  each TBW (expect WIDE's 100-200 Hz to be the worst). Passband: the -6 dB
  edges per TBW match the table above, flat to 0.5 dB.
* **B6** Two tones (`7E02LLLL`): step the level from well below to above the
  point where ALCL starts to rise, with `6F00LLLL` by hand raising the
  ceiling as needed. Note PEP, IM3 and IM5 at each step; find the `|z|`
  where IM3 is about -30 dBc, and compare it with the ALC's peak for that
  band (`alc_level`). Repeat at 10, 50 and 100 % RF
  POWER and on HF (only 10 % UHF is measured). Compare stock's two-tone
  from the PC at the same power.
* **B7** ALC: source 4 playing speech, then a VARA-like signal (noise or
  multitone, about 9 dB peak to average): the limiter's gain
  (`DB000070`) moves without pumping splatter on the SDR, ALCL stays in its
  normal zone, average power sensible.
* **B8** Power: average and PEP against RF POWER (PEP meter, or the SDR
  through a calibrated attenuator); compare stock.
* **B9** Transients: key up and down (no clicks); the ARM stream stopped
  mid-transmission (a 5 ms fade, then the ARM unkeys); stream restarted;
  PTT released during a fade; source changed between transmissions.
* **B10** Duty cycle: long data transmissions (SSTV about 2 min, VARA ARQ):
  IDL, temperature, power droop, the time limits.
* **B11** Only then a short on-air test at low power on a clear frequency,
  monitored on a second receiver.

Then, and only with the maintainer's agreement on the word numbers and the
ceiling, set `TX_AUDIO_ARM_ENABLED` to 1 and give a UI the API.

## CESSB (`cessb.c`)

Controlled-envelope SSB after David L. Hershberger W9GR's published method
(QEX, November/December 2014 and January/February 2016), our own code. It
clips the envelope, filters, takes out the overshoot and filters again, in
the Weaver stage's baseband at 12 kHz. The peak limiter after it still sets
the peak. The 6A word's bit 9, the microphone in USB and LSB only; 18.8 ms
of delay.

Sound far over full scale is turned down first, to about 3 dB over, by its
peak 2 ms early (#217). Without that hold loud speech was clipped flat. On the
bench (2026-12-30, 14.200 MHz USB, 1 %, speech-like PC sound with a gap in it,
MIC GAIN 50 %) the gap filled to -9.1 dB of the sound, -26.5 without CESSB. On
the PC (tests/test_cessb.c), 12 to 30 dB over: -17.9 to -20.8 dB before, below
-23 now. With the hold on the same radio: -19.1 dB with full PC sound (-27.2
without CESSB), -18.9 at a quarter of it; the load in mid-over 85 % of a frame
on average, 88 % with COMP 5 (69 % without CESSB), with single late frames as
many and as long as without it.

On the PC with a made-up voice (tests/test_cessb.c), at the same peak: 1.1 dB
more average power with COMP off, 1.6 dB with COMP 5; 3.1-6 kHz from the
carrier below -110 dB of the signal; the other sideband below -100 dB.

**Bench, 2026-12-30** (14.200 MHz USB, 1 %, 50 dB attenuator, tinySA at 200 Hz):
as first written it took 107 to 112 % of a frame's time, samples were lost and
a plain tone had products 20 dB down. Its low-pass now reads a straight run,
and the wide bandwidths' second filter is left out with it. Then: 92 % at most
(microphone, TX EQ, COMP 5, with the 3 and the 5 kHz bandwidth); two tones give the
same peak as without it, nothing outside -0.3 to 3.3 kHz above -68 dBm (-68
without) at -35 dBm a tone; the 5 kHz bandwidth passes 4.5 kHz and holds 6.5 kHz 35 dB
or more under it. `TX_CESSB_BENCHED` is 1. Points 3 and 4 below, by ear, are open.

The checks:

1. The DSP's load while it sends (`frame_max`, `load_max`): under 5120
   cycles a frame with TX EQ, COMP and a wide TX bandwidth all on. 92 % measured.
2. Two tones (7E 02) with CESSB off and on: the peak power the same, the
   intermodulation outside the TX bandwidth no higher.
3. The microphone: the average power up by about what the PC says, the peak
   and the supply current no higher than a carrier's.
4. The end of an over: the last 19 ms of speech are cut at the key's
   release; listen that no word sounds clipped.
