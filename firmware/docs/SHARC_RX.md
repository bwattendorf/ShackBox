# The SHARC's receive options (branch sharc-rx)

Receive-side processing that ShackBox adds to our SHARC program
(`src/dsp`), set from SET > Voice Modes. Every option here is receive
only: none of them touches the transmit chain (`src/dsp/tx.c`), tx_guard,
the FPGA words that key the radio, or the power path.

## The word: `5D kk vv vv`

One ShackBox word carries every option (`src/dsp/rxopt.h`,
`src/dsp/rxopt.c`); `kk` says which, `vv vv` its value:

| kk | Option | vv vv |
|---|---|---|
| `01` | WFM's de-emphasis | `0000` 75 us, `0001` 50 us |
| `02` | RTTY's twin peak filter (MULTI > TPF) | bit 15 on, bits 11..0 the shift, Hz |
| `03` | the transmit monitor (MULTI > MONITOR), to the headphones | bit 15 on, bits 7..0 the level, 0..100 % |
| `04` `05` `06` | the FILTERS page's notch, CW peak, bass and treble | see that section below |

The noise blanker and the noise reduction take stock's own words instead
(below): the 00 word's NB and NR bits, `24 DD WW LL` (read in `nb.c`) and
`46 00 00 LL` (read in `nr.c`).

`5D` is not one of the words the stock firmware sends at start
(`drivers/dsp.c` startup_words) nor one upstream's SHARC program takes
(Open705 numbers its own words from `7F` down, ShackBox's other words are
`64` and `65`); `tools/test_dsp_words.py` checks both, that the SHARC
takes `5D` in `rxopt_word()` alone, and that only `drivers/rx_dsp.c`
makes the word. An unknown `kk` changes nothing, so an older ARM build
with a newer DSP program, or a newer ARM with an older program (stock's
included, which ignores `5D`), stays as it was.

**The ARM's side** (`src/drivers/rx_dsp.c`, `rx_dsp.h`): the tasks set
what they want (`rx_dsp_deemph50`, `rx_dsp_nb`, `rx_dsp_nr`, `rx_dsp_tpf`, `rx_dsp_mon`, `rx_dsp_notch`, `rx_dsp_peak`, `rx_dsp_tone`, by `app/voice_radio.c` from the
settings); the radio task sends a word when its option changes and all of
them again after a mode change (`radio_key_poll`, beside the 66 word, and
only to our own DSP program: `dsp_from_sd`, receiving, not held). Host
test `tests/test_voice_set.c` (`test_deemph`, `test_nb`, `test_nr_level`, `test_tpf`, `test_monitor`).

## WFM de-emphasis (75 or 50 us)

Broadcast FM pre-emphasises its audio with a 75 us (the Americas, South
Korea) or 50 us (everywhere else) time constant; the receiver undoes it
with the RC low-pass 1 / (1 + j 2 pi f tau): -3 dB at 2122 Hz (75 us) or
3183 Hz (50 us). Our WFM machine (`src/dsp/wfm.c`) had 75 us only; with
the wrong one, European stations sound dull or American ones shrill.

- **On the SHARC**: one pole on each of the L+R and L-R channels at 48 kHz,
  y += k (x - y), with k = 1 - exp(-1 / (48 kHz tau)) (the RC's impulse
  response sampled): 0.2425 for 75 us, 0.3408 for 50 us. `wfm_deemph()`
  sets k; a mode change (the machine's reset) keeps it. The DSP program
  starts on 75 us, as before.
- **Setting**: SET > Voice Modes, the key right of "WFM on phones":
  AUTO (the default), 75 us, 50 us. AUTO goes by the radio's transmit
  region (`app/radio_region.c`): 75 us on the US plan, and while the
  region is not known yet (start-up); 50 us on every other plan. The key
  shows what AUTO chose ("AUTO 75us" / "AUTO 50us"). Saved in byte 864
  (`vs_wfm_deemph`: 1 75 us, 2 50 us, anything else AUTO); every older
  settings file reads 0, AUTO.
- **Test** (`tests/test_wfm_deemph.c`): the whole WFM machine (DC blocker,
  de-emphasis, the 15 kHz elliptic low-pass), fed real tones in float32 as
  the SHARC runs it; the response is the steady output against 200 Hz.
  Measured: 75 us -3 dB at 2169 Hz (RC 2122 Hz, +2.2 %), 15 kHz
  -15.6 dB (RC -17.1); 50 us -3 dB at 3284 Hz (RC 3183, +3.2 %), 15 kHz
  -12.2 dB (RC -13.7); 5 kHz -7.9 dB against -5.1 dB. Checked: the corner
  within 5 % of the RC's, 15 kHz within 2 dB, 50 us at least 2 dB above
  75 us at 5 kHz, 75 us at the start, each word switches it, another
  option's word does not. The sampled pole is a little wide of the RC near
  half the sample rate, and the low-pass's 0.1 dB ripple moves the corner
  about 2 % more. On the old `wfm.c` the 50 us checks fail (3 of 9).
- **Cost**: a multiply by a variable instead of a constant, about 2 cycles
  a sample of the 5120 a sample has; 32 more instructions (the word's
  handler), 1 data word.
- **Radio check (not done)**: a broadcast station in WFM, AUTO on the US
  radio shows "AUTO 75us"; 50 us sounds brighter; the console's word
  trace shows `5D010000` / `5D010001` once, and again after a mode change.

## Noise blanker

Impulse noise (ignition, power lines, electric fences) is short and far
stronger than the signal while it lasts; once the receive filters have
spread it, it is a loud click that also pulls the AGC down. The blanker
(`src/dsp/nb.c`) gates it off in the main receiver's IQ at 48 kHz,
before the receive machine's filters, where it is still short.

- **Method** (textbook, our own code): each frame's power against the
  average power (one pole, about 5 ms, learnt only from frames below the
  threshold, so pulses do not raise it). A frame above the threshold
  shuts the gate: a 4-frame delay line (the look-ahead) lets the gain
  ramp down in 4 steps before the pulse comes out, the gate stays shut
  WIDTH frames after the last frame above, and opens in 4 steps. A run
  above the threshold longer than any pulse (2 WIDTH + 4 frames) is a
  signal that came on: the average jumps to it and the gate opens. While
  nothing is gated, the output is the input 4 frames (83 us) late, bit
  for bit.
- **Words** (stock's, docs/ic705/DSP.md "NB and NR levels"): the 00
  word's bit 14 turns it on (as before: the FUNCTION screen's NB,
  `radio.c` func_word; turned on, it learns its average afresh);
  `24 DD WW LL` sets DEPTH (DD + 1: the gate's floor 6 dB a step, 1..10,
  -6..-60 dB), WIDTH (WW: 2 to 34 frames held after the pulse, 0.04 to
  0.7 ms) and LEVEL (LL: a frame 40 to 8 times the average power, 16 to
  9 dB, sets it off; linear in LL). The SHARC's start and stock's default:
  24077F80 (DEPTH 8, WIDTH 50, LEVEL 50 %). How stock's own blanker
  uses these numbers is not known; the ranges are ours.
- **Where it runs** (`main.c`): only while receiving, not in loopback, not
  in WFM (its audio is the FPGA's own demodulator) nor the digital voice
  modes; on a copy of the frame, so the calibration's IQ (`fcal.c`) and
  the WFM samples stay as they came. The ARM sends the NB bit only in the
  modes where NB is offered (not FM, WFM, DV: `radio_func_ok`).
- **Setting**: SET > Voice Modes, the NB row: LVL (LEVEL, 10 % a touch,
  100 then 0), WID (WIDTH, 10 a touch), DPT (DEPTH, 1 a touch, 10 then
  1). Saved in bytes 865..867 (LEVEL and WIDTH + 1, DEPTH 1..10; 0 and
  anything out of range read stock's defaults). The radio task sends the
  24 word on a change and after each mode change (`rx_dsp_words`), to our
  DSP program only. The ARM's byte for LEVEL is stock's exactly for the
  four values read off stock's screen (50..53 %: 80 83 85 88); WIDTH's
  matches stock's at 48, 49, 50 and 52, one less at 51 and 53.
- **Test** (`tests/test_nb.c`, float32 as on the SHARC; made-up IQ: a
  tone 40 dB under full scale, noise 30 dB under the tone, three-frame
  pulses 34 dB over it 20 times a second). Measured with the default
  word: the IQ's error against the clean tone 21.9 dB lower, the peak
  0.503 down to 0.011 (the tone's 0.010), the tone -0.15 dB (it loses
  the 1 % of frames gated), 494 frames of 48 000 gated. The tone and
  noise alone: nothing gated, the output bit for bit the input, also at
  the most sensitive LEVEL. DEPTH 1 halves a pulse (6.0 dB), DEPTH 10
  takes it to the tone's level; WIDTH 255 gates each pulse 28..34 frames
  longer than WIDTH 0 (measured 30.4); a pulse 11 dB over the average is
  left at LEVEL 0 and gated at LEVEL 255; a signal 29.5 dB stronger
  that comes on is gated 41 frames at most (limit 46), then left alone.
  Through the SSB machine (USB 300..2700 Hz, AGC 0.3 s), a weak station
  (20 dB over the noise in the passband): tone against the rest of the
  audio 20.5 dB without pulses, -5.9 dB with them (the clicks, and the
  AGC held down 19.5 dB), 18.1 dB with the blanker (the tone within
  0.1 dB of the pulse-free level); the checks ask for 10 dB better and
  the tone within 1 dB. With a strong station the gate's own holes are
  heard (a carrier 30 dB over the noise: the holes' products about 20 dB
  under it at 20 pulses a second), as with any blanker: keep it OFF on
  strong signals. The test does not build without `nb.c`.
- **Cost**: about 100 SHARC cycles a frame (counted from the compiled
  assembly's longest path: no gate or a gate, about 80 instructions and
  the jumps' delays; not measured on the SHARC) of the 5120 a frame has,
  only while NB is on; 290 more instructions (10 673 of 21 376), 19 more
  data words (11 954 of 28 640). The ARM side: the 24 word in the radio
  task, 4 bytes of RAM.
- **Radio check (not done)**: an AM or SSB station with a noise source
  nearby (a car, a mains-powered switcher): NB ON with the default
  settings should take the clicks out; LEVEL 100 % should not chop a
  clean strong SSB station badly (if it does, the LEVEL range needs
  moving); the console's word trace shows `24077F80` once after start,
  and the new word after each touch.

## Noise reduction

The textbook short-time Wiener filter (`src/dsp/nr.c`, our own code, #145).
Up to v1.0.0-rc.2 a small LMS predictor was here; it lives on in the auto
notch below.

- **Method**: at 12 kHz (the audio low-passed to 4.5 kHz and taken one in
  four, back the same way), a 256-point FFT every 128 samples under a sine
  window. The noise in each bin is twice the smoothed power's minimum over the
  last 1.5 to 3 s (the first 12 hops are averaged, so it works at once); the
  signal is the "decision directed" estimate; the gain is x / (1 + x), never
  under the level's floor. One hop's work is spread over its 512 frames: at
  most eight butterflies or two gains a frame. About 33 ms late.
- **Words** (stock's): the 00 word's bit 13 turns it on, afresh; `46 00 00 LL`
  the level, 0..15: noise is turned down by at most 4 + 1.5 LL dB (10 dB at
  stock's default 4, 26.5 at 15).
- **Where it runs** (`main.c`): on the receive machine's audio, after its AGC,
  so the decoders hear it too: keep NR OFF for data modes, as with stock.
- **Setting**: FUNCTION > NR, the FILTERS page, and SET > Voice Modes' NR LVL.
- **Against the old one** (made-up speech in noise, 12 s): noise in the pauses
  -9.4 dB (was -2.5) at level 4 and -21.3 (was -16.2) at 15; the voice at 0 dB
  SNR -2.0 dB (was -1.8) and -2.4 (was -8.7); the SNR 0 -> 5.0 dB (was 0.5).
- **Test**: `tests/test_nr.c`. Its limits: a carrier that never stops is taken
  for noise after a few seconds and turned down (that is what NOTCH is for).
- **Radio check (not done)**: a weak SSB voice in band noise at 4, 8 and 15;
  `dsp load` with NB, NR, NOTCH AUTO and the FILTERS page all on (well under
  5120 a frame).

## Auto notch (NOTCH AUTO)

`src/dsp/anf.c`, the 00 word's bit 12, which our program ignored until now
(#159). A slow normalised LMS predictor at 12 kHz (64 taps, from 64 samples
back) learns only what is steady, and takes it away. On what is heard alone,
not on the decoders' audio. Made-up audio: a steady tone -23 dB after 3 s, a
speech-like sound -0.8 dB (`tests/test_rxf.c`). Radio check not done.

## The FILTERS page's filters

`src/dsp/rxf.c` (#145), on what is heard alone (speaker, headphones, headset),
after the ARM's, the PC's and the web page's audio is taken: a decoder never
hears them. Never while transmitting.

| Word | What | Modes |
|---|---|---|
| `5D 04` | manual notch: bit 15 on, bits 13..12 width (300, 150, 70 Hz), bits 11..0 100..3500 Hz | SSB, DSB, ISB, CW, AM |
| `5D 05` | CW peak: bit 15 on, bits 13..12 width (320, 160, 80 Hz), at CW PITCH | CW, CW-R |
| `5D 06` | bass and treble, a signed byte each, -5..+5, 2 dB a step, shelves at 400 and 1600 Hz | all |

The settings are bytes 1004..1006 (`app/rx_filter.h`); `app/voice_radio.c`
sends the words. Tests: `tests/test_rxf.c`, `tests/test_rx_filter.c`. Radio
check not done.

## RTTY twin peak filter (MULTI > TPF)

MULTI > TPF in RTTY was saved but read by nothing ("not yet" since
6cc2bab4a); it is live now. Two textbook resonators (`src/dsp/tpf.c`, our
own code), one on the mark tone and one on the space tone, summed: the
tones pass, the noise round and between them is cut, as stock's TPF does
for listening and for the decoders on the ARM (they hear the same audio).

- **Where**: on the RTTY machine's audio (RTTY and RTTY-R only), before
  NR, only while receiving and not in loopback. The mark is the 11
  word's BFO (2125 Hz); the space is the mark + the shift in RTTY (lower
  sideband: lower on air, higher in the audio) and the mark - the shift
  in RTTY-R. Each peak is 80 Hz wide at -3 dB; the two are designed again
  when the mark, the shift or the mode change. In every other mode the
  audio passes untouched.
- **Words**: `5D 02 vv vv`, bit 15 on, bits 11..0 the shift (50..1000 Hz
  taken, anything else ignored). The ARM (`app/voice_radio.c`) sends it
  from MULTI > TPF (ON only once MULTI's values are saved, as the popup
  shows it) and the RTTY page's SHIFT (`dig_cfg_rtty_shift_hz`: 170, 200,
  425 or 850 Hz), when either changes and after each mode change.
- **MULTI**: TPF shows ON or OFF and turns ON to the right, OFF to the left
  (`app/radio_ui.c`); `app/multi_place.h` marks it live;
  `tools/test_multi_live.py` checks that something outside the menu reads
  it (`voice_radio.c`).
- **Test** (`tests/test_tpf.c`, float32, made-up audio): steady mark and
  space tones within 1 dB for every shift in RTTY and RTTY-R (+0.58 and
  +0.66 dB at 170 Hz, +0.02 / +0.04 at 850: the other peak adds a little);
  a tone half-way between (2210 Hz) -9.0 dB, one at 1500 Hz -20.8 dB,
  noise low-passed to 3 kHz -10.3 dB; a 45.45 baud 170 Hz RTTY signal in
  that noise at 0 dB SNR: the signal +0.13 dB, the SNR 0.0 -> 10.5 dB;
  every other mode's audio bit for bit; the words through `rxopt_word()`
  (4 of the 34 checks fail on the old `rxopt.c`, which had no `02`).
  `test_voice_set` (`test_tpf`): the word follows the settings and the
  shift, OFF until MULTI's values are saved, nothing else changed.
- **Cost**: about 120 SHARC cycles a frame in RTTY with TPF on (two
  biquads and the checks, counted from the assembly, not measured); 237
  more instructions (11 189 of 21 376), 18 more data words (12 250 of
  28 640). The ARM side: the 5D 02 word, 8 bytes of RAM, no settings
  byte (`tpf` was there).
- **Radio check (not done)**: an RTTY station (or the RTTY page's own
  test signal on a second radio) in RTTY with FIL2: TPF ON should sound
  like two clean tones with the hiss between them gone, and the RTTY
  decoder's copy should not get worse (better in noise); try the 850 Hz
  shift too; the console's word trace shows `5D0280AA` after MULTI > TPF
  ON.

## Transmit monitor (MULTI > MONITOR)

MULTI > MONITOR was saved but read by nothing ("not yet" since
6cc2bab4a). It is built now, on the receive side only: while
transmitting, the transmit audio's source is played into the headphones.

- **What you hear**: the source `tx_frame()` takes (the microphone, the
  USB codec or the ARM's sound, chosen by the 7B word) as MIC GAIN sets
  it, before `tx.c`'s compressor, filter and modulator: a check of the
  microphone and its level, not of the processed signal (stock monitors
  the processed audio; ours cannot without reading the transmitter's
  internals, which stays untouched). At the monitor's level (MULTI >
  MONITOR, 0..100 %, stock's 50 % until MULTI's values are saved) and
  the AF gain.
- **Nothing reaches the transmitter**: `main.c` reads the source again
  with `src_word()` (a plain read of the same sample `tx_frame()` reads
  that frame) and adds the monitor to the speaker codec's two slots
  (`buf_s`) alone, after the web page's audio and the USB codec's slots
  are made; `tx_frame()`, `buf_x`, `buf_o` and `link_audio()` are as they
  were. `tools/test_dsp_words.py` checks that the monitor's sample is
  only made and added to `l` and `r`, and that no `tx_frame`, `buf_x`,
  `buf_o` or `link_audio` statement names it (a mutation that added it to
  `buf_o` failed two checks). Only with headphones in (the 66 word): from
  the speaker the microphone would hear it, feeding the monitor back into
  the transmitter; with headphones the speaker is off. Not in CW or CW-R
  (the side tone is their monitor) nor in loopback.
- **Words**: `5D 03 vv vv`, bit 15 on, bits 7..0 the level (above 100:
  100). Like the other receive options it is sent only while receiving
  (on a change and after each mode change), so the SHARC is set up
  before the next transmission; a change made while transmitting goes
  after it.
- **Setting**: SET > Voice Modes, MON OFF / MON ON on the SSB TX bandwidth
  row; byte 869, exactly 1 ON (old files: OFF). The level stays MULTI >
  MONITOR's (now live: shows the % and turns 1 % a step).
- **Test**: `tests/test_mon.c` (59 checks: off by default; the level times
  the source only while transmitting with headphones in, in every
  non-CW mode tested, 0 when receiving, without headphones, in CW/CW-R
  and in loopback; the words through `rxopt_word()`);
  `test_voice_set` (`test_monitor`: the byte, the level from MULTI, the
  word, requests kept and refused, Transmit, Max TX Power and RF POWER
  untouched); `test_settings` (byte 869, old files OFF);
  `tools/test_multi_live.py` (MONITOR live with its reader in
  `voice_set.c`).
- **Cost**: about 40 SHARC cycles a frame while it is on (the source read
  and one call; from the assembly, not measured); 86 more instructions
  (11 275 of 21 376), 2 more data words (12 252 of 28 640).
- **Radio check (not done; Bruce at the bench, dummy load, 1 %)**:
  headphones in, MON ON, key up in USB and FM and speak: the voice in the
  headphones, louder with MULTI > MONITOR and the AF gain; nothing with
  the headphones out; FORL and the SDR's picture the same with MON ON and
  OFF (the transmit chain must not change); CW keys with only the side
  tone.
