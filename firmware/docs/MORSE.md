# MENU > DIGITAL > MORSE: the Morse trainer

A Morse trainer and game on the radio, so practice needs nothing else. It
plays the speaker's side tone only and **never keys the radio**.

Built in phase 1 (2026-12-19): the generator, echo trainer, Koch lessons,
the falling-letters game and the settings. The audiobook player (BOOK)
came on 2026-12-21 (cloud/morse-pages-sim, PC and simulator only). Not
built yet (on the list): head copy, the QSO practice bot, the memory
chain and pileup games, copy scoring on the screen, the decoder on
received audio, and the Wi-Fi page's file upload. The library has most of them
(`include/shackbox_morse.h`).

## The page

```
 [GEN] [ECHO] [KOCH] [GAME] [BOOK] [SET]              START
 GROUPS  20 WPM                                        KIND
 KMRSU TAEIN OSHRD ...   (each group shown once played) FILE
 keyed: ...
 note
 [      DIT      ] [      DAH      ]                   RETURN
```

- **GEN**: practice text: GROUPS (random groups of the character set
  setting: letters, digits, signs, prosigns), KOCH (the lesson's
  characters), CALLS (made-up call signs from the ITU prefix blocks, never
  real stations), WORDS (common words), ABBREV (abbreviations and Q-codes),
  FILE (your training file). Each item is shown once it has played.
- **ECHO**: it sends an item; you key it back. A right answer counts, and
  after the set run of them (Echo: right in a row to step) the speed rises
  by the step; a wrong one is sent again (up to Echo repeats), then the
  answer is shown. The answer is in at the word gap after your last
  character (or 1.5 s after it).
- **KOCH**: the lesson, its new character, the characters learned and the
  level reached; LESSON + and - (or MULTI); START plays the lesson's
  characters.
- **GAME**: falling letters. Each letter is played as it appears; key it
  before it reaches the red line. Cleared letters score; every ten the
  letters fall faster and come more often; a landed one costs a life.
- **BOOK**: a book played in Morse, sentence by sentence (the text of
  the sentence playing is shown, up to 200 characters). BOOK picks the
  next `.TXT` in the MORSE folder (the same files as FILE's; a book may be
  any size, it is read 512 bytes at a time); PLAY / PAUSE (pause is at
  once, and PLAY goes on from the start of that sentence); BACK, the
  sentence before (up to 16 back). A line starting "CHAPTER" (or `#`, or
  a form feed) starts a chapter, shown on the info line. At the end:
  "The end of the book", and PLAY starts it again. Where the book stopped
  is kept in `BOOK.MRK` (below) and taken up when the page opens again or
  that book is picked again. A PDF or EPUB is made into text on the PC
  first. No keys on the screen in this view: a book is listened to.
- **SET**: the settings below; touch a row, then MULTI or + / -.

Keys: DIT and DAH on the screen (held as long as touched), or one KEY when
the keyer is STRAIGHT; the paddle (or straight key) on the KEY jack works
too, in any mode, while the page is open.

## Never transmits

- Sound goes the way instant replay's does: the DSP plays the ARM's sound
  in place of the receive audio (`radio_replay_audio`), on the speaker or
  headset at the AF gain. It stops while transmitting (and the DSP refuses
  the line then), and does not start over instant replay.
- While the page is open the KEY jack's paddle is the trainer's: radio.c
  passes it through `morse_play_paddle()`, which gives the DSP's keyer 0.
  So upstream's keyer makes no side tone or key envelope of its own, and
  BK-IN (which needs the paddle) never asks for a transmission. Closing the
  page gives the paddle back.
- The trainer's files name no transmit entry point; tools/test_tx_paths.py
  checks that, and that radio.c hands the paddle over before BK-IN looks.
  `src/tests/test_morse.c` links them with nothing of the transmitter's
  stood in for, and checks the library's own transmit keyer stays idle.
- **The start-up greeting** (SET > Display > Start-up Morse, docs/MENUS.md,
  `src/app/startup_cw.h`) uses the same line with the page closed
  (`morse_play_greet`): "HAPPY HOLIDAYS DE {MYCALL}" at power-up on Dec 24
  and 25 only. It does not take the paddle from the DSP's keyer (the
  paddle, like the PTT, only ends it: `morse_play_cut`), and opening the
  page ends it. `src/tests/test_startup_cw.c` runs it with the real
  tx_guard linked and checks tx_guard is never asked (no note, nothing
  keyed), `radio_tx_ask` is never called and the library's transmit keyer
  stays idle; tools/test_tx_paths.py holds `startup_cw.*` to the trainer's
  rules.
- `src/tests/test_morse_notx.c` runs every view (GEN with each kind,
  ECHO, KOCH, GAME, BOOK, SET) with the touch keys and the paddle worked,
  with Transmit ON and again OFF, with tx_guard's real code linked and
  every way into it counted (`-Wl,--wrap`): no may_key, keyed, ptt or
  auto_reply call, no source's tries or hourly key-ups used, nothing given
  to the library's transmit keyer, nothing handed to the DSP's keyer.

## Settings

Saved in the trainer's own file, `\SHACKBOX\MORSE\TRAINER.SET`
(shackbox-modes' layout: "MT", a version, the values, CRC-32), not in
SETTINGS.BIN: **no SETTINGS.BIN byte is used**, so nothing there needs
renumbering at the int16 merge, and an old SETTINGS.BIN loads as before.
A missing, damaged or newer TRAINER.SET loads as the defaults (a note says
so when it was damaged); an older one keeps its values and takes the
defaults for settings added since. Written when you leave SET and when the
page closes.

| Row | Range |
|---|---|
| Keyer | IAMBIC A, IAMBIC B, ULTIMATIC, NON-SQUEEZE, STRAIGHT |
| Speed | 5..60 WPM |
| Farnsworth (characters) | OFF, or Speed..60 WPM |
| Weight | 25..75 (50 standard) |
| Pitch | 300..1200 Hz |
| Tone volume | 0..10 |
| Koch lesson | 1..52 |
| Group length, shortest / longest | 1..6, shortest not above longest |
| Characters | letters, digits, signs, prosigns (any mix) |
| Echo repeats | 0..6, or until right |
| Echo speeds up | ON / OFF |
| Echo step | 1..5 WPM |
| Echo: right in a row to step | 1..10 |
| Game speed | 1..10 |

The library has more settings (latch points, latency, extra gaps, call
regions, ...): they keep their defaults, or what a later page sets, and
are saved in the same file.

## Files (`\SHACKBOX\MORSE`, `\IC-705\MORSE` on a card without it)

- `TRAINER.SET`: the settings, above.
- `PROGRESS.BIN`: tries and misses per character, the Koch level, minutes
  practised, high scores ("MP", CRC-32).
- `SCORES.TXT`: the same as text for you to read, written whole each time,
  never appended, at most 2048 bytes.
- `NAME.TXT`: your training files, one item a line, `#` comments and
  blank lines skipped. FILE lists them (16 at most) and steps through them.
  A file over 32 KB is refused before it is read; one with a byte that is
  not text, a character with no Morse code, an unknown prosign, a line
  over 120 characters or more than 1024 lines is refused with the line,
  e.g. "CALLS refused, line 3: not plain text". Nothing crashes. Copy them
  with a card reader (USB `put` and the Wi-Fi page: later).
- `BOOK.MRK`: where the book stopped, one line "NAME OFFSET CHAPTER"
  (the sentence's byte offset in NAME.TXT). One book's place only: the
  last one played. Written when you pause, every 10 sentences, when you
  leave BOOK and when the page closes. A line of another shape is ignored
  (the book starts at its beginning).
- Each is written as `MORSE.TMP` first, then renamed, so a power cut
  leaves the old file or the new one.

## RAM

The library's trainer: its whole state (settings, progress, the games,
the training file's index, the copy scorer, the book's chapters; about
9.3 KB, `sbx_morse_work_size()`) is a work area lent from the heap while
the page is open (morse_run.c: `sbx_morse_work_init` as it opens,
`sbx_morse_work_done` and back to the heap as it closes), no static
memory; with no area lent every `sbx_morse_*` call that needs the state
refuses. If the heap has not the room as the page opens, the page says
so ("Not enough memory for the trainer: close the page, try again") and
nothing runs, is read or is saved. The start-up greeting needs none of
it (the side tone in morse_play.c alone). The poll's key buffers (1.5 KB)
come in the same heap block. The page: the rings and buffers in
morse_play.c, morse_run.c and morse_card.c (about 6.5 KB with BOOK's
sentence, history and 512-byte card piece; ARM .bss measured with
arm-none-eabi-gcc 13.2 on the four files: 6578 B, 1372 B more than
before BOOK); from the heap
only while in use: the settings and progress files' buffers (about 4 KB,
while a load or save runs) and a training file (up to 32 KB).

## Checked

On the PC only (src/tests/test_morse.c, test_morse_notx.c, the
simulator's sim/scripts/app_morse.txt and tools/test_sim_all_pages.py, which
shoots each view). Not yet on a radio: the side tone's sound and
level, the keyed tone's lag (about 30 ms of sound kept ahead, plus a GUI
poll), the paddle in other modes, and RAM and stack on the ARM.
