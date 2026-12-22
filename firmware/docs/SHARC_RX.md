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

`5D` is not one of the words the stock firmware sends at start
(`drivers/dsp.c` startup_words) nor one upstream's SHARC program takes
(Open705 numbers its own words from `7F` down, ShackBox's other words are
`64` and `65`); `tools/test_dsp_words.py` checks both, that the SHARC
takes `5D` in `rxopt_word()` alone, and that only `drivers/rx_dsp.c`
makes the word. An unknown `kk` changes nothing, so an older ARM build
with a newer DSP program, or a newer ARM with an older program (stock's
included, which ignores `5D`), stays as it was.

**The ARM's side** (`src/drivers/rx_dsp.c`, `rx_dsp.h`): the tasks set
what they want (`rx_dsp_deemph50`, by `app/voice_radio.c` from the
settings); the radio task sends a word when its option changes and all of
them again after a mode change (`radio_key_poll`, beside the 66 word, and
only to our own DSP program: `dsp_from_sd`, receiving, not held). Host
test `tests/test_voice_set.c` (`test_deemph`).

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
