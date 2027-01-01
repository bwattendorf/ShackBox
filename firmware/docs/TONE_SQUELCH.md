# FM tone squelch: CTCSS, DCS and the 1750 Hz burst

ShackBox's DSP program sends and decodes FM's sub-audible signalling:
the 50 CTCSS tones (67.0 to 254.1 Hz), the 104 DCS codes (023 to 754,
normal or reversed) and the 1750 Hz tone burst. Built 2026-12-23 (branch
`ctcss`). Host-tested only: **not yet on a radio, not on the air**.

## Using it

- **FUNCTION > TONE** (in FM, where COMP is in SSB): each touch steps
  OFF -> TONE -> TSQL -> DTCS -> OFF, as stock's TONE setting.
  - TONE: the CTCSS tone is sent; the audio opens as without it (a
    repeater's access tone).
  - TSQL: the tone is sent, and the audio opens only when the same tone
    is heard.
  - DTCS: the DCS code is sent, and the audio opens only on that code.
- **MULTI**, third place in FM: the tone (88.5 Hz by default) or, in
  DTCS, the code (023 N by default; the 104 N codes, then the 104 R
  codes).
- The main screen shows a tag in FM: `T 88.5`, `TSQL 88.5`, `DTCS 023N`.
  While DUP-/DUP+/SPLIT or RIT/dTX shows on the same row, TSQL and DTCS
  show the mode alone (`TSQL`, `DTCS`) so the tags do not print over
  each other; TONE's `T 88.5` fits as it is.
- Saved in SETTINGS.BIN bytes 888..895 (docs/SETTINGS_MAP.md; 952..959
  on the ctcss branch, moved after duplex's at the integration). An older
  file reads OFF.
- Console (USB only): `tone` shows the state, the 5C word sent and the
  DSP's reading. `tone off|tone|tsql|dtcs`, `tone ctcss 100.0` and
  `tone dcs 023 n|r` set and save. `tone burst [MS]` sends 1750 Hz for MS
  ms (1 s if no MS given, 3 s at most) on an FM transmission that is
  already going. It starts no transmission.
- Tone scan (#120, console, USB only): `tone scan` listens for the CTCSS
  tone a repeater or station sends (FM, any tone mode but DTCS: the
  SHARC's CTCSS decoder is turned on as well, what is transmitted does
  not change); `tone scan` again says the tone heard once the same one
  has been read for 300 ms; `tone scan set` makes it the tone TONE and
  TSQL use (saved, the mode left as it is) and ends the scan; `tone scan
  stop` ends it. Leaving FM ends it. CTCSS only: no DCS scan yet. It
  never transmits. Not on FUNCTION: FM's popup already has 8 tiles.
- One CTCSS tone is used for both TONE and TSQL. Stock keeps a repeater
  tone and a T-SQL tone apart; ShackBox has only one for now.

## What it changes, and what it does not

- **Transmit:** the tone only changes the sound of an FM or FM-N
  transmission that tx_guard has already let start (the microphone's
  sound). Nothing here keys the radio or asks to. The tone is added to
  FM's phase after the speech's 3 kHz low-pass, with no pre-emphasis. It
  is phase-continuous and starts with the transmission.
  - Deviation: 600 Hz on FM and 350 Hz on FM-N (about 12-14 % of the
    channel's peak).
  - DCS: 134.4 bit/s NRZ through a 300 Hz low-pass, peaks at the same
    deviation.
  - The burst: 3.5 kHz deviation on FM and 1.75 kHz on FM-N (70 %).
  - No reverse burst or turn-off code is sent at the end.
- **No tone on data:** APRS, packet, DTMF send, the BBS and every other
  sound the ARM makes (the SHARC's source 4) send no tone, also when that
  source is chosen in the middle of a transmission. Neither do the
  digital voice modes. DTMF send has its own CTCSS-under-DTMF
  (app/dtmf_tx.c), which is not changed.
- **Receive:** the decoder listens to FM's discriminator before the
  audio low-pass and de-emphasis. With TSQL or DTCS on, the audio opens
  after the asked tone or code has been heard for 150 ms. It shuts 200 ms
  after the tone or code is lost, or at once on a CTCSS reverse burst or
  DCS's turn-off code.
  - Shutting the squelch also shuts the audio feed the data decoders hear
    (APRS, packet, the web page), as it does for the speaker.

## How it works

- SHARC: `src/dsp/tonesq.c` / `tonesq.h`, a C port of `crates/tonesq`
  (ours, MIT). Its algorithm and thresholds:
  - front end: 300 Hz low-pass, then down to 2 kHz;
  - CTCSS: 50 detectors over 40 ms blocks in a 160 ms window;
  - DCS: a target-code correlator with Golay (23,12) correction and a
    turn-off detector.
- The ARM sends the **5C word** (`5C cc cc cc`, bits in tonesq.h). The
  SHARC sends back what it hears in its own status word, `2C 00 rr rr`
  (type 2, tag C; bits 14..0 as tonesq.h has them), in place of every
  4th S-meter answer, and only while a decoder is on (integration
  2026-12-23: the S-meter word's bit 14 and bits 7..0 are FM's noise
  squelch reading, #116). A reading older than 250 ms counts as none.
  With stock's or an older DSP program no reading comes, and TSQL and
  DTCS then never open; OFF and TONE are as before.
- ARM: `src/drivers/tone_sql.c` builds the word, reads the reading and
  times the squelch. `src/drivers/radio.c` sends the word (`tone_send`)
  and runs the squelch gate (`squelch`). The settings, the UI and the
  console are described above.
- DSP cost, measured in the upstream SHARC simulator (one cycle an
  instruction; 600 frames of FM with a 1 kHz tone; the frame budget is
  5120):

  | | average | busiest frame |
  |---|---|---|
  | FM receive, no decoder | 1768 | 1833 |
  | FM receive, TSQL 100.0 | 1977 | 2139 |
  | FM receive, DTCS 023 | 1840 | 2028 |
  | FM transmit, no tone | 2415 | 2611 |
  | FM transmit, CTCSS 100.0 | 2563 | 2762 |
  | FM transmit, DCS 023 | 2487 | 2687 |

  - DCS's 2048-entry Golay table is made once, at the DSP program's
    start (tsq_start). Made at the first DTCS word, as first built, 93 of
    600 frames in the simulator ran late and were caught up.
  - With TONE OFF the decoder costs nothing.
  - DSPPROG.BIN: 87884 bytes, 13785 instructions (bench-1223 c8ca4d76:
    74860, 11651).

## Tests (host)

- `test_tone_dsp` (546 checks): tx.c's FM and nfm.c's receiver on the PC.
  - All 50 tones come out within 0.0001 Hz, at 600 ± 0.3 Hz deviation.
  - Every tone is found under a 1 kHz voice at 3 kHz deviation, down to
    C/N 6 dB in 15 kHz, and never read as another tone.
  - Nothing is read half-way between two tones, on voice alone or on
    noise alone.
  - DCS 023 is read from our own transmitter, and also as 047 inverted.
  - 20 published normal/inverse DCS code pairs give the same stream.
- `test_tone` (118 checks): the word, the reading, the gate's timing and
  the saved bytes.
- `test_settings` `test_tone_bytes`: older files read OFF, and each
  setting is saved and read back.
- `tools/test_tone_wiring.py`: radio.c's wiring, and that nothing in it
  keys the radio.

## Bench checks (Bruce, before anything on the air)

All at 1 %, into the dummy load, with the tinySA through the 50 dB
attenuator:

1. **CTCSS on FM:** first measure the plain carrier: `tone off`, FM,
   146.520, no audio on the microphone, `tx on 3`. Then `tone tone`,
   `tone ctcss 100.0`, `tx on 3` again. Set the tinySA to span 2 kHz,
   RBW 10 Hz, centred on the carrier. Expect a line every 100 Hz.
   - 600 Hz deviation on a 100 Hz tone is β = 6, a wide FM index, so it
     spreads to about ±800 Hz. Against the plain carrier, expect Bessel
     J(n, 6):

     | Line | Level |
     |---|---|
     | Carrier | -16.4 dB |
     | ±100 Hz | -11.2 dB |
     | ±200 Hz | -12.3 dB |
     | ±300 Hz | -18.8 dB |
     | ±400 Hz | -8.9 dB |
     | ±500 Hz | -8.8 dB |
     | ±600 Hz | -12.2 dB |
     | ±700 Hz | -17.7 dB |
     | ±800 Hz | -25 dB |

   - The carrier line is the sharpest check, because it is near a null
     (J0 is 0 at β 5.52, 552 Hz). At 540 Hz deviation (-10 %) the carrier
     is -27.7 dB and ±100 Hz is -9.2 dB. At 660 Hz (+10 %) the carrier is
     -11.2 dB and ±100 Hz is -18.1 dB. So a carrier between about -25 and
     -12 dB means the deviation is within 10 %.
   - FM-N, 350 Hz (β = 3.5): carrier -8.4 dB, ±100 Hz -17.2 dB, ±200 Hz
     -6.8 dB, ±300 Hz -8.3 dB, ±400 Hz -13.8 dB.
   - The two sides must match (no AM), and nothing should show past
     ±1 kHz above the tinySA's floor.
2. **TSQL with the AnyTone 878:** ShackBox on FM receive, `tone tsql`,
   `tone ctcss 100.0`, SQL as usual. The AnyTone sends with 100.0 Hz CTCSS
   on the same frequency: the audio opens within about 0.3 s. On 103.5 Hz,
   or with no tone, it stays shut. Unkey: it shuts within about 0.2-0.3 s.
   `tone` shows the reading (`reading d`: index 12 + 1 for 100.0 Hz).
3. **DTCS with the AnyTone:** `tone dtcs`, `tone dcs 023 n`, the AnyTone
   on D023N: it opens. Then set the AnyTone to D023I.
   - If it only opens on D023I, our DCS sense is the other way round.
     The polarity choice in tonesq.c (a 1 bit as the higher frequency) is
     unverified: report it.
4. **ShackBox sending, the AnyTone receiving:** the AnyTone on TSQL
   100.0, and ShackBox at 1 % into the dummy load beside it, with `tone
   tone` and `tx on 3`. The AnyTone opens. Then the same with DCS.
5. **The burst:** `tx on 3`, then `tone burst 1000` at once. The tinySA
   shows 1750 Hz sidebands for about 1 s.

## Not done (later)

- No reverse burst or turn-off code is sent at the end of a
  transmission.
- No tone scan.
- There is no separate repeater tone and T-SQL tone.
- No 1750 Hz burst from a key on the radio: console only.
- There is no SET > Voice Modes row; the setting is in FUNCTION and
  MULTI.
- D-STAR through a repeater with an input offset is locked until its bench
  check (`app/dr.h` `DR_DUP_TX_BENCHED`, DR.md).
- Memory channels keep no tone (`app/memory.h:18`). CHIRP import still
  drops the tones.
