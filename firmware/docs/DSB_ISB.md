# DSB and ISB

ShackBox receives two more kinds of suppressed-carrier AM besides USB and
LSB. DSB also transmits (DSB-SC, #115; bench check pending, below); ISB
transmit is built but **locked**: every keying is refused while it is chosen.

- **DSB**, double sideband, suppressed carrier: the same audio on both
  sides of a carrier that is not sent. Heard on an SSB receiver it is
  half the signal (one side) or, tuned to the middle, a warble as the
  two sides beat. ShackBox demodulates both sides together, coherently,
  so the whole signal is used and nothing fades.
- **ISB**, independent sidebands: two different programmes, one in the
  upper sideband and one in the lower, on one suppressed carrier (used
  by some broadcast and utility stations). ShackBox separates them, the
  other side some 80 dB down.

## How to choose them

DSB and ISB are not modes of their own on the MODE screen: they are a
choice inside SSB, on the **QUICK MENU** in LSB or USB (the QUICK key):

| Row | Values (a touch steps them) |
|---|---|
| SSB RX | SSB (as before), DSB, ISB |
| ISB Listen | Both, USB, LSB: what ISB plays (see "Stereo") |
| ISB Other Side | Off, PC: what ISB transmits beside your voice (locked, below) |

The mode chip then shows DSB, ISB (both sides), ISB-U or ISB-L in place
of USB/LSB. LSB and USB behave the same in DSB and ISB (the sideband no
longer matters). Tune DSB and ISB to the suppressed carrier, as AM: the
dial sets where 0 Hz is.

Why a choice inside SSB and not two new modes: DSB and ISB use SSB's
front end, AGC, band plan and tuning steps; nothing outside the receiver
has a code for them (CI-V's mode codes, memories, CHIRP, the band
stacking register, the mode detector), so new modes would have touched
all of those, and their files, for a choice inside SSB. As a choice
inside SSB, a memory or a PC program still sees USB or LSB.

Not saved: every start is SSB. Not taken while transmitting. Needs
ShackBox's SHARC program (`DSPPROG.BIN` from the card): with stock's the
rows are greyed and a touch says "DSB/ISB: needs ShackBox's DSP
program (DSPPROG.BIN)".

In DSB and ISB the passbands are fixed: DSB +-3 kHz about the carrier,
ISB 300 .. 3000 Hz on each side. The FILTER key and PBT do nothing there
(the FILTER chip shows the fixed passband; SET > Tone Control's SSB RX
HPF/LPF do not apply). The SHAPE setting (SET > Function > SSB Filter
Shape) does: SHARP or SOFT, as in SSB.

## Transmit

**DSB transmits DSB-SC** (#115): with DSB chosen, a key-up in LSB or USB
sends what DSB receives: the same audio on both sides of a suppressed
carrier. What is heard is what is sent, so there is no second setting.
The SHARC (`src/dsp/tx.c`, DSB's mode code 0x30) runs USB's modulator
(COMP for the microphone, the Weaver stages with SSB's TX bandwidth, TBW:
MID 300..2700 Hz) and sends its real part as I with Q = 0: a 1 kHz tone
gives two equal lines at the carrier +-1 kHz, each half the amplitude,
about 5.4 kHz occupied in MID (WIDE 100..2900: 5.8 kHz). The peak (|z|,
the ALC's level from the 6F word) is SSB's, so DSB's PEP is SSB's at the
same RF POWER; its average power per sideband is lower (the two halves
share it). The limiter as SSB's. The IF is real, so the transmit IF's
spectrum inversion and the test FPGA's opposite-sideband question do not
apply to it. Host-tested (`src/tests/test_dsb_tx.c`): the lines equal
within 0.5 dB, carrier under -40 dBc, nothing beyond +-3.5 kHz above
-40 dBc, overdrive held at the peak.

tx_guard (`drivers/tx_guard.h`, `tx_guard_set_dsb`):
- the emission is counted both sides of the carrier, -3..+3 kHz, on
  every band (SSB is counted one side on V/UHF): a DSB carrier within
  3 kHz of a band edge is refused ("outside the amateur band"), on HF as
  for SSB, on 6 m and up where USB alone would go;
- the data modes are refused in DSB (FT8, WSPR, PSK, the ARM's sound and
  every other `digital` request: "DSB/ISB: voice only (data in SSB)",
  `TXG_DSB_DATA`): their frequencies assume one sideband, and a mirror
  image 2 x the audio away would land on other stations;
- everything else as SSB: Transmit, the power ceiling, the SWR trip, the
  watchdog, the region plans. DSB is phone, to be used where SSB and AM
  are: with the US plan tx_guard keeps its whole emission, both
  sidebands, inside a phone segment of 47 CFR 97.305(c) when the
  microphone keys it (`tx_guard_seg_why`, #266); the other plans keep it
  inside the band only.

**ISB: built, LOCKED until its bench check** (#65, `ISB_TX_BENCHED` 0,
src/drivers/ssb_rx.h). What it sends:

- your voice on the mode's own sideband: the upper in USB, the lower in
  LSB, with TX EQ and COMP as in SSB;
- on the other sideband, **ISB Other Side** says: Off, nothing (it is then
  SSB); PC, what the computer plays into the radio's USB sound card.
  Anything the PC plays goes out, so turn its notification sounds off;
- with both, each sideband at half the voltage (6 dB down on SSB's), so the
  peak power is SSB's. The limiter holds the sum.

The TBW's passband on each side, voice only (`TXG_DSB_DATA`), counted
+-3 kHz at the band edges as DSB. No CESSB, no wide TBW.

While it is locked, **every** keying in LSB and USB with ISB chosen is
refused, whoever keys, with the note "mode is receive only (ISB)"
(tx_guard's `TXG_RX_ONLY`), and a transmission under way is cut. The SHARC
has its own lock: its transmitter makes nothing in the ISB codes unless the
7B word's bit 5 is set at the key-up, and `ssb_rx_isb_bits()` never sets it
while locked. The console's `isb unlock` (USB only, not saved) opens it for
the bench; `isb` says how it stands; `isb pc` and `isb off` set the other
side.

Tested by `src/tests/test_tx_guard.c` and `src/tests/test_ssb_rx.c`
(ISB: every source refused, the other modes not; DSB: voice allowed,
data refused, the band edges +-3 kHz) and `tools/test_tx_paths.py` (the
rules' places in `tx_guard_may_key()` and `tx_guard_emission()`, the
choice sets them first, the radio task cuts an ISB transmission).

Bench check before DSB is used on the air (Bruce, 1 %, dummy load, the
tinySA through the 50 dB attenuator, RBW 200 Hz): USB with DSB chosen,
`dsp w 7E017FFF` (1 kHz, 7D default): two lines at the carrier +-1 kHz
within 0.5 dB, the carrier's spot at least 40 dB under them, nothing
beyond +-3.5 kHz within 40 dB; then speech, the -26 dB width about
5.4 kHz (MID).


Bench check before `ISB_TX_BENCHED` becomes 1 (Bruce there, dummy load, 1 %,
the tinySA through the 50 dB attenuator, RBW 200 Hz, HF):

1. Locked: PTT with ISB chosen is refused.
2. `isb unlock`, USB, Other Side Off, `dsp w 7E017FFF`: one line at +1 kHz;
   -1 kHz and the carrier at least 40 dB under it.
3. LSB: the same at -1 kHz.
4. USB, Other Side PC, the PC playing 1.7 kHz: +1 kHz and -1.7 kHz, neither
   sideband's tone within 40 dB on the other side; nothing beyond +-3.5 kHz
   within 40 dB; the peak power no more than step 2's.
5. The DSP's load while it sends (`frame_max`): under 5120 cycles a frame
   with TX EQ and COMP on. The PC cannot count this.
6. Speech and music on the two sides, on a second receiver in USB, then
   LSB: each heard alone.

## How it works

The SHARC (our `DSPPROG.BIN`) demodulates; the ARM only sends the words.
radio.c sends, in LSB or USB with DSB or ISB chosen, our own mode codes
in the 22 word (`src/dsp/rx.h`; stock's program does not have them):

| 22 word code | What | 20 word (passband) |
|---|---|---|
| `30` | DSB | `20019078`: -3000 .. +3000 Hz |
| `31` | ISB, both sides mixed (each at half) | `20829878`: 300 .. 3000 Hz |
| `32` | ISB, the upper side alone | the same |
| `33` | ISB, the lower side alone | the same |

- **DSB** (`src/dsp/dsb.c`): the IQ low-passed to 3 kHz (both sides), then
  turned by a Costas loop's phase (second order, 12 Hz, holding tuning
  errors to +-60 Hz) so the in-phase part is the audio; a DC blocker and
  the AGC, as AM's. The loop's error is divided by the signal's power,
  held through pauses (up in 10 ms, down by e in 1 s), so a pause in
  the speech moves it little.
- **ISB** (`src/dsp/isb.c`): SSB's Weaver demodulator twice, one for each
  side, sharing one oscillator. The AGC follows the side heard (or the
  louder of the two).

## Stereo

ISB is made for stereo (one programme in each ear), but **the audio to
the headphone/speaker jack is one channel** as far as this firmware
knows:

- the SHARC writes the same sample to both slots of the speaker codec
  (`src/dsp/main.c`, "both slots the same (mono)"; the comment there
  notes that the speaker codec plays the left slot);
- the speaker codec (IC251: an AK4951, or on later radios a codec at I2C
  0x18) is set up as stock sets it (`src/dsp/board.c`): on the AK4951 the
  line output; where its two outputs go after it (the AF amplifier, the
  internal speaker, the SP jack's tip and ring) is in the service
  manual's audio pages, which nobody has read for this yet;
- the USB codec's two slots are the Bluetooth headset (left) and the
  PC (right), not a stereo pair; USB audio to the PC is 16 kHz mono
  (docs/USB_AUDIO.md); broadcast WFM is mono too (the FPGA's output has
  no stereo difference signal, docs/ic705/DSP.md).

So ISB offers **ISB Listen**: Both (mixed, each at half level), USB alone,
or LSB alone.

What stereo would need, exactly:

1. The schematic: whether the speaker codec's left and right outputs
   reach the SP jack's tip and ring through two amplifier channels (and
   not one mono or bridged amplifier). If not, stereo is not possible
   without hardware changes and the rest does not apply.
2. If they do: which slot is which side of the jack (a test tone in one
   slot, headphones on), and whether the internal speaker takes one of
   them (it should then get the mix while it is on).
3. In `src/dsp/main.c`, a different sample to each of `buf_s[wr]` and
   `buf_s[wr + 1]` in ISB stereo: the receive machine giving two samples
   (`isb_side()` already has both sides), each side with its own AGC;
   squelch, instant replay and the remote audio fed the mix.
4. A fourth ISB Listen value, Stereo, and its 22 word code (`34`).
5. A bench test with headphones and a two-programme ISB signal (two
   tones from a signal generator's ISB, or a recording).

## What is tested, and what is not

Tested on the PC (`make test`):

- `src/tests/test_dsb_isb.c`, the SHARC's own C in float32: DSB of a
  synthetic DSB-SC tone at any transmitter phase and up to 20 Hz of
  tuning error comes out at its own frequency within 1 dB of the
  coherent level, steady (within 1 dB over 0.5 s with the AGC on), with
  no carrier (DC and the tuning error 40 dB and more down); speech-like
  audio with pauses in noise 10 dB under the signal comes out with a
  correlation of 0.97 (a perfect demodulator: 0.976); the passband: 300
  .. 2500 Hz within 1 dB, 4.5 kHz and up 70 dB down. ISB: a tone on one
  side, 400 .. 2800 Hz, is 70 dB and more down in the other (the
  requirement: 30); 3.6 kHz and up 70 dB down; two programmes at once
  each in its own side; Both at half each.
- `src/tests/test_ssb_rx.c`: when the choice is taken, the words, the
  names, the refusal for every source.
- `tools/test_tx_paths.py`: the refusal's place in the transmit path.

Not tested, needs the radio:

- Any of it on the air or with a signal generator: a real DSB station
  (some amateurs, some military and utility transmissions) or ISB
  (broadcast feeders, some utilities); the Costas loop with real speech,
  fading and a drifting transmitter.
- The SHARC's time: ISB runs four low-pass filters a sample (SSB two),
  DSB two and a sine and cosine. `dsp st` (DB000021, the most cycles a
  machine took a frame, of 5120) should be read in both.
- The S-meter in DSB/ISB (the whole passband's power, as AM's).
- How loud each is against SSB.

Card: this changes `DSPPROG.BIN` (the new receive machines: 53916 to
56704 bytes) and `APP.BIN`; both go on the card together (the ARM sends
the new codes only with our program loaded).
