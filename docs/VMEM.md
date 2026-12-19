# Voice memories (MENU 2 > DIGITAL > VOICE MEM)

Eight short clips of what you hear, kept on the card and played again
through the speaker: a net's opening, a contest exchange heard, a beacon.

## The page

- Eight rows, one a memory: its number, its length (m:ss) and the
  frequency and mode it was recorded on, or "(empty)". Touch a row, or
  turn MULTI, to pick one.
- **REC** records the receive audio into the memory picked (a memory in
  use is recorded over). **STOP** ends it; it ends by itself at 20 s, and
  when the radio transmits (what came before is kept). It is written to
  the card once, when it ends.
- **PLAY** plays it through the speaker (or the headset, as the receive
  audio goes), in place of the receive audio, at the AF gain, as instant
  replay does; **STOP** ends it. Refused while transmitting, in the
  digital voice modes and while instant replay plays; it stops if the
  radio transmits.
- **DELETE**, touched twice within 3 s, removes the memory's file.
- **SEND** sends the picked memory on the air, once, in USB, LSB, AM or
  FM (`app/vmem_send.c`, on the shared transmit path `gen_tx`): the clip
  is read and its check proved first (a damaged or silent clip is
  refused, nothing keyed), then keyed with 100 ms of silence, the clip
  raised to a fixed peak, 50 ms of silence, and let go. SEND again (it
  shows STOP) or closing the page ends it. It keys through the transmit
  guard (Transmit OFF first, its own limits `TXG_SRC_VMEM`: 23 s, 5 clips
  with no touch, 60 an hour; the power cap, SWR trip and watchdog apply).
  **It cannot transmit in this build**: it needs the ARM's transmit audio
  (`TX_AUDIO_ARM_ENABLED 0` until `src/dsp/TX_AUDIO.md`'s bench checks
  pass), and then `GEN_TX_BENCH_VMEM` 0 locks it until its own bench check
  (docs/TX_STATUS.md). The page says which.
- **The law (for the operator, before it is unlocked):** the clips are
  recorded from the *receive* audio. Sending another station's
  transmission again is retransmission, which the FCC's rules limit
  (47 CFR 97.113(e) for non-amateur stations' signals, (f) for automatic
  retransmission of amateur ones; other administrations have their own:
  check the rules where you operate). Until the radio can record from
  the microphone, every clip is received audio, so SEND's plain lawful
  use is a test clip into a dummy load on the bench. The firmware cannot
  tell whose voice a clip holds; the operator must.
- Recording from the microphone is not offered: the DSP sends the ARM the
  receive audio only.

## The files

`VMEM1.SBV` .. `VMEM8.SBV` where recordings go (`\SHACKBOX\RECORD`, or
`\IC-705\REC` on a card without it: `sd_paths.h` `SDP_RECORD`). The record
format is the library's (shackbox-modes `crates/voicemem`,
`shackbox_voicemem.h`): a 40-byte header (the length, the name, a CRC-32),
then IMA ADPCM at 8 kHz, 4000 bytes a second; 20 s is about 80 KB. A file
whose check fails plays what it holds and the page says it is damaged;
one that is not a voice memory is refused. RECORD is private:
`tools/release.py` and `shackbox_setup.py` already leave it out.

## Memory and tasks

While the page is open it borrows about 81 KB from the heap (one clip's
room, the slots' headers, a few buffers); none while closed. Closing the
page stops a recording (not saved) or a playback, and the radio task gives
the memory back once the card is done with it.

- The radio task (`main.c` `dsp_task`): `vmem_sample` takes the 16 kHz
  receive audio down to 8 kHz with instant replay's filter
  (`replay_dec_put`) and codes it (the library); `vmem_poll` every 10 ms
  plays (the library's decoding, `replay_up6` to 48 kHz, `play_audio_put`,
  `radio_replay_audio`). It is the only task that calls the library.
- The remote task (`vmem_card_poll`): the slots' headers when the page
  opens, then a whole clip read or written when asked.
- The GUI task (`vmem_ui.c`): the page.

## Tests

`src/tests/test_vmem.c` (a FAT16 image in RAM; the library stood in for):
memory lent and given back (also closed mid-recording, mid-playback and
with a card job pending), the slots read at open, a clip recorded and
saved once at its end, played in place of the receive audio and the
receive audio back, the refusals, recording and playback ended by the
radio keying, the 20 s limit, delete, a damaged file, a file that is no
voice memory, no card, no heap; SEND's part (readied, pulled at its level,
stopped, refused damaged, silent or transmitting, the page closed while it
is read). `src/tests/test_vmem_send.c`: the 8 to 12 kHz resampler (flat,
images 60 dB down), SEND's refusals, a clip and the longest clip sent,
refused at the start, stopped. `tools/test_tx_paths.py`: vmem.c and
vmem_card.c name no transmit at all; the page only SEND's refusals; the
keying only through `vmem_send.c` on gen_tx.

## Recording the microphone

MIC records the radio's microphone into the slot picked (STOP or MIC
again ends it; 20 s at most). The DSP is asked to stream the transmit
audio's source to the ARM (`radio_src_stream`, its 7C probe word, slot 1:
the microphone unless the headset or the PC's USB sound is chosen), one
sample a 48 kHz frame; three are averaged to 16 kHz and then go the
receive audio's way to 8 kHz. While it runs the probe takes the place of
the DSP's other slot-0 words, so the web page's audio and the decoders
pause. No probe word in the first second: it stops, "no microphone audio
from the DSP". Refused in DV modes (the microphone is DV's) and while
transmitting.

Each clip says where it came from: byte 7 of its header is `M` for the
microphone (its CRC made again over the header as stored and the data),
0 for the receive audio and for every clip made before. The page marks
each row MIC or RX. **SEND sends only MIC clips**: a clip of the receive
audio is another station's signal, and sending it again is not the
operator's own transmission (47 CFR 97.113(e), (f)). It is refused at the
key and again when the clip is read.

## Not yet tried on a radio

All of it has run on the PC only. To check: the page opens and closes
with the heap back where it was; REC then PLAY sounds right (level, speed,
no clicks at the ends); PLAY and instant replay do not fight over the
sound line; the radio keyed during REC or PLAY stops it; a clip survives
a restart; the files appear in the RECORD folder and the RECORD page still
lists only its own recordings; MIC records your voice (whether the
microphone's ADC runs while receiving is not known yet: docs/TX_STATUS.md
has the check). SEND's own bench check is in
docs/TX_STATUS.md (transmit phase 3).
