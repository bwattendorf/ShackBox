# Instant replay

The last seconds of receive audio, kept while it is on, played again
through the speaker with one key, or saved to the card. For the call sign
just missed.

## Using it

- **Turn it on:** SET > Function > **Instant Replay**. A touch steps OFF,
  10 s, 20 s, 30 s, 60 s and back to OFF; saved in the settings (byte 350).
  OFF by default.
- **Play:** the **SPEECH** key, pressed and let go, on the radio's screen.
  The speaker (or the headset, as the receive audio goes) plays what was
  kept, at the AF gain, and then the receive audio comes back by itself.
- **Stop:** SPEECH again, or **EXIT** (EXIT stops a replay wherever it is
  pressed, before it does anything else).
- **Save:** hold **SPEECH** for 1 s. What a replay would play is written as
  the next RECORD recording, `RECnnnnn.WAV` where recordings go
  (`\SHACKBOX\RECORD`, or `\IC-705\REC` on a card without it:
  `docs/SD_LAYOUT.md`; 16-bit PCM, mono, 8 kHz), dated from the GPS's clock; it shows in MENU > RADIO > RECORD's list.
- Each action shows a short note on the screen ("Replay: playing 30 s;
  EXIT stops", "Replay: saved REC00012.WAV, 30 s", or why not).
- The console: `replay [play|stop|save]`, and its state.

Refused, with a note: while it is OFF, before anything has been heard,
while the radio transmits (a replay playing ends at once if it does), and
in the digital voice modes (their vocoders use the same sound line). A save
is refused while MENU > RADIO > RECORD is recording, and no recording starts while
a save runs.

## What happens to the receive audio

While a replay plays, the speaker gets the replay instead of the receiver.
The receiver goes on into the store all the same (the DSP takes the feed
before the replay replaces it), so after a 30 s replay the store holds the
30 s that came while it played. The web page's audio and the decoders keep
hearing the receiver too. When the replay ends, is stopped, or is refused
on the way (transmit, a digital voice mode, the setting changed), the
receive audio is back at once.

Nothing in it can key the transmitter: it never asks for transmit, the DSP
plays it only while not transmitting, and `tools/test_tx_paths.py` holds
the code to that (see "Tests").

## How it is kept, and what it costs

| | |
|---|---|
| Rate | 8 kHz: the 16 kHz feed low-passed (48-tap FIR: flat to 2.5 kHz, -6 dB at 3.4 kHz, -32 dB at 4 kHz, -80 dB beyond 4.4 kHz) and halved |
| Coding | IMA ADPCM, 4 bits a sample: 4000 bytes a second |
| Blocks | 256 bytes (505 samples, 63 ms), each decodable on its own (the WAVE IMA ADPCM block layout) |
| Where | the FreeRTOS heap, taken when the setting turns it on, given back when it goes OFF |
| Cost, 10 / 20 / 30 / 60 s | 42120 / 83200 / 124540 / 248040 bytes for the ring, plus about 3 KB of buffers, in the same block; `test_replay` prints the exact sizes |
| Cost while OFF | nothing from the heap, the DSP's audio feed not asked for; a few hundred bytes of code-side state |

Why this form:

- **Not 16-bit 16 kHz:** 30 s would be 960 KB, more than the whole heap
  (576 KB), and RAM is the radio's tightest resource.
- **8 kHz:** the receive filters stop at 3 kHz or so (SSB 2.4-3 kHz, FM
  speech the same): 8 kHz keeps all of it.
- **ADPCM over mu-law:** half the size again (4 bits against 8) for speech
  20 dB or more over the coding noise (`test_replay`: 21.7 dB through the
  whole store on a 1.2 kHz tone, 23.2 dB for the coder alone on two tones),
  which is far above what a weak SSB signal brings. Integer only: it runs in
  the radio's task, which has no VFP.
- **In RAM, not on the card:** the card would need its own ring file
  rewritten in place all the time (the same few clusters, 345 MB a day at
  4000 B/s, wearing one spot of the card), its writes would share the
  remote task with RECORD, the log and the rest, and a removed card would
  lose it; and the card's write rate was not the limit (4 KB/s), so it was
  not measured.
- **From the heap, OFF by default:** while OFF it costs nothing; ON at 30 s
  it takes about 122 KB that SSTV's picture, the BBS or HOME might want
  (heap_size.h: with the BBS and HOME open there were 183 KB free). A page
  refused for room says so ("Not enough memory"); turning the replay down
  to 10 s or OFF gives the room back. A refusal for the replay itself is a
  note on the screen and "30 s: no room" on the FUNCTION row (page_mem_take
  asks first, so the malloc-failed hook is never reached): nothing is kept
  until the setting is changed.

## Where the code is

- `src/app/replay_buf.c` (`replay_buf.h`): the store, pure. The 16 to 8 kHz
  low-pass, the IMA ADPCM coder, the ring of blocks numbered as they
  finish. A reader takes a block only if its number is the one it wants
  before and after the copy (a block the writer has begun again is never
  decoded), and a replay starts two blocks after the oldest, so the writer,
  at the audio's own pace, never catches a playback. Also the 8 to 48 kHz
  interpolator (voc_up6.c's design, in integers).
- `src/app/replay.c` (`replay.h`): the store from the heap as the setting
  says, each sample of the feed (`main.c audio_sample`,
  `RADIO_AUDIO_REPLAY`), playback (the radio task, every 10 ms: 10 ms
  chunks, kept 40 ms ahead of the DSP through `drivers/play_tx.c`, the
  same sound line the vocoders use), the save (through RECORD's
  `rec_save`, in `rec.c`, so the folder and the names stay RECORD's one
  place: `REC_DIR` in `recfile.h`).
- `src/dsp/replay.c`: the SHARC's side. The word `69 00 00 0r` (r = 1
  on): the ARM's sound from DCR_PLAY in place of the receive audio, after
  the feed to the ARM is taken, never while transmitting, not squelched
  (what was kept was squelched as it came). Off at every start of the
  program.
- The SPEECH key and EXIT: `src/app/radio_ui.c`; the FUNCTION row:
  `src/app/menu_ui.c`; the console: `src/app/ui_cmd.c`.

## Tests

- `src/tests/test_replay.c`: the coder's tables against the IMA's rules,
  the coder and a sine through the whole store (level within 0.5 dB, SNR
  over 20 dB); the filters against their designs and on sines; the ring's
  size, its order across the wrap, blocks gone or being written refused, a
  playback-paced reader never overtaken; the SHARC's 69 word; with the
  radio stood in for: OFF takes nothing, ON takes exactly the store, a heap
  refusal is a note (never the malloc-failed hook) and not retried every
  poll; playing tells the DSP, plays it all at its level in its own time,
  keeps the store going, and gives the receive audio back when done,
  stopped, on transmit, in a digital voice mode, without a sound line, or
  when the setting changes; a save makes an 8 kHz WAV on a FAT card that
  reads back at its level, and the store is not given back under it.
- `src/tests/test_recfile.c`: `rec_save` on a FAT card: the file, its
  header parsed back, several turns, the GPS's date in its entry, refused
  while recording, nothing left on the card when there is nothing to save,
  the card gone, switching off in the middle.
- `tools/test_tx_paths.py`: replay.c names no transmit entry point and is
  refused and ended while transmitting; only radio.c sends the 69 word,
  and it sends nothing else; the SHARC's replay_out never plays while
  transmitting.
- The simulator: `sim/scripts/replay.txt` (the FUNCTION row, the notes).

**Not tested (needs the radio):** how it sounds (the level against the
live audio, the coding noise on real signals), the timing on the radio
(the 40 ms lead, gaps or clicks at the start and end), the SHARC's 69 word
and the DSP program built with it on real hardware, the heap's real room
with other pages open, and the save's speed on real cards.
