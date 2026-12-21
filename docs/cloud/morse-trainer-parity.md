# Morse trainer: feature parity with the Morserino-32

Bruce wants the IC-705 running ShackBox to do everything his Morserino-32
does, so it can stay at home. This table lists every user-facing feature
and setting found in that device's **public user manual** and says where
ShackBox stands on each. The Morserino-32 is named here only as the
reference; it is not named anywhere in code, identifiers, the UI or the
site, and ShackBox's trainer is its own design, not a clone. Its firmware
source was not read. Feature descriptions below are in our own words.

Sources read (2026-12-19, manuals and manual excerpts only):

- M32 User Manual, version 10.x (December 2026), Pocket / Accessibility
  Edition: https://www.morserino.info/manuals/Morserino-32_User_Manual_Pocket_Accessible_EN.pdf
  (read through a summarising fetch; the section describing how each game
  plays was not in the parts that came through).
- An older edition of the user manual on manuals.online and ManualsLib
  (keyer, generator, echo, Koch, LoRa, decoder chapters).
- Long Island CW Club handout on the Koch trainer with the LICW carousel.

Status words: **Built** = in `crates/morse_trainer` or `crates/cw` with
host tests (PC only; nothing has run on a radio). **Firmware** = needs the
ShackBox firmware (a screen, the KEY jack, the speaker, the card), the
library part is ready where noted. **Not possible** = the IC-705 lacks the
hardware. **Not wanted** = left out on purpose (mostly: the trainer never
keys the transmitter).

## Keyer

| Feature / setting | Status | Where / why |
|---|---|---|
| Iambic A | Built | `cw::paddle` (`PaddleMode::IambicA`) |
| Iambic B | Built | `cw::paddle` |
| Ultimatic | Built | `cw::paddle` |
| Non-squeeze (single-lever feel on a dual paddle) | Built | `cw::paddle` |
| Straight key | Built | `cw::paddle` Straight; `cw::keyin` follows the operator's speed |
| Iambic B latch points (dit % and dah %) | Built | `set_latch_pct`; settings `LATCH_DIT_PCT`, `LATCH_DAH_PCT` (0..100 in 5s) |
| Latency (when the paddles are read in the gap) | Built | `set_latency`, 0..7 eighths of a dit |
| Automatic character space (min 2/3/4 dits) | Built | `set_autochar` |
| Paddle polarity (dit/dah swap) | Built | `PADDLE_REVERSE` |
| External paddle polarity | Firmware | the same swap, once the KEY jack input exists |
| Touch paddles vs. external paddle | Firmware | touchscreen keys until the KEY jack driver exists (CLAUDE.md) |
| Speed (WPM) | Built | `WPM` 5..60 |
| Weight | Built | `WEIGHT` 25..75 (not in the reference's list; kept from ShackBox's keyer) |
| Memory keyer (8 memories) | Firmware | memories exist in `crates/kmem` (contest keyer); playing them through the sidetone for practice is a screen job |
| CW keyer output to a computer (USB keystrokes, MIDI, WinKeyer emulation) | Not here | USB device roles belong to the firmware's USB work (CI-V/USB audio); WinKeyer keys a transmitter, which the trainer never does |
| Bluetooth keyboard output / BLE remote control | Not possible now | the radio's Bluetooth module runs its own firmware, no raw HCI or HID role known (CLAUDE.md) |
| Serial output of keyed/decoded text | Firmware | the console could echo `sbx_morse_key_read` text |

## Sound and display

| Feature / setting | Status | Where / why |
|---|---|---|
| Tone pitch | Built (setting) | `PITCH_HZ` 300..1200 Hz in 10 Hz steps; the reference uses a musical scale of about 233..932 Hz |
| Tone softness (edge time) | Built | `TONE_RISE_MS` 1..9; `cw::sidetone` raised-cosine edges |
| Volume | Built (setting) / Firmware | `VOLUME` 0..10; the AF level is the radio's |
| Farnsworth / longer character spacing | Built | `CHAR_WPM`, `EXTRA_CHAR_GAP` (3..45 dits in all); `sbx_cw_sidetone_set_timing` |
| Longer word spacing ("Wordsworth") | Built | `EXTRA_WORD_GAP` (word gap up to 7 + 42 + 98 dits) |
| Tone shift up/down a half tone (for its radio link) | Not wanted | only meaningful for its LoRa link |
| Encoder click | Firmware | a UI sound, if wanted |
| Display off / by character / by word | Built (setting) | `DISPLAY`; the drawing is the screen's |
| Upper or lower case | Built (setting) | `UPPER_CASE` |
| Colour themes, flip screen | Not wanted | ShackBox has its own themes |
| Spoken menus (accessibility edition) | Not built | a firmware question for Bruce |

## Practice text (generator)

| Feature / setting | Status | Where / why |
|---|---|---|
| Random character groups | Built | `gen::Kind::Groups` |
| Character sets (letters, digits, punctuation, prosigns and combinations) | Built | `CHARSET` bit mask (any combination) |
| Group length fixed 1..6 or random range | Built | `GROUP_MIN`, `GROUP_MAX` |
| CW abbreviations, max length | Built | own list (`content::ABBREVS`), `ABBREV_MAX` |
| Common English words, max length | Built | own list (`content::WORDS`, 180+ words), `WORD_MAX` |
| Call signs, max length | Built | generated from prefix patterns (`content::callsign`), `CALL_MAX` |
| Call sign region | Built | `CALL_REGION` (all, EU, NA, SA, AF, AS, OC) |
| Common-only vs. all prefixes | Partly | prefix blocks are weighted by how often they are heard; there is no switch for rare prefixes |
| Prefixes (prefix + area digit) | Built | `Kind::Prefixes` |
| Mixed | Built | `Kind::Mixed` |
| Random QSO text (POTA/SOTA, standard, contest), with repeat requests | Built | `Kind::Qso` (two made-up stations; sometimes "PSE AGN") |
| Practice set (pick characters) and boost (more often) | Built | `set_practice_set`, `BOOST_PRACTICE` 0..2 |
| Max number of words | Built | `MAX_WORDS` 0 or 5..250 |
| Stop / next / repeat after each word | Built (logic) / Firmware | `STOP_NEXT_REPEAT`, `Generator::last()`; the key presses are the screen's |
| Each word twice | Built | `EACH_TWICE` (the reference's two timing variants of it are not built) |
| File player (the user's text file, resume, loop) | Built | `file::FileIndex` + `Kind::File`, resume by line |
| File player: randomize (skip words) | Built | `RANDOMIZE_FILE` skips 0..n lines |
| File player: several parts, comment lines, in-file tone/pause marks | Partly | comment lines (`#`) built; several files picked from \SHACKBOX\MORSE is the screen's; in-file tone/pause marks not built |
| Upload the file over Wi-Fi or USB | Firmware | ShackBox's `put` and Wi-Fi page (CLAUDE.md) |

## Echo trainer

| Feature / setting | Status | Where / why |
|---|---|---|
| Echo: it sends, you key it back, repeat on a miss | Built | `echo::Echo` |
| Repeats 0..6 or until right | Built | `ECHO_REPEATS` 0..7 (7 = until right) |
| Adaptive speed (+1 right, -1 wrong) | Built | `ECHO_ADAPTIVE`, `ECHO_STEP` 1..5 WPM, `ECHO_AFTER` 1..10 right in a row |
| Maximum echo speed | Built | `ECHO_MAX_WPM` |
| Think time before the answer | Built (setting) / Firmware | `ECHO_THINK_S` 0..20; the wait is the screen's |
| Prompt by sound, screen or both | Built (setting) / Firmware | `ECHO_PROMPT` |
| Confirmation tone | Built (setting) / Firmware | `CONFIRM_TONE` |
| Echo log with reaction times (browser page) | Not built | per-character statistics are kept (`progress`); timing logs could be added |

## Koch trainer

| Feature / setting | Status | Where / why |
|---|---|---|
| Lessons, one new character each | Built | own order, 52 lessons (`chars::KOCH`) |
| Learn the new character | Built | `Kind::KochNew` |
| Preview any character | Built (data) / Firmware | `sbx_morse_char`, `sbx_morse_koch_new` + the sidetone |
| Generator and echo with learned characters only (groups, words, abbreviations, mixed) | Built | `Kind::Koch`, `set_koch_filter` |
| Adaptive random (missed characters more often) | Built | `Kind::KochAdaptive` with `progress` weights |
| Other published Koch orders (from other trainers and clubs) | Not built | ShackBox's own order plus a custom set (`KOCH_ORDER` 1 = the practice set); other clubs' orders could be added from their public lesson lists if Bruce wants them |
| Custom characters | Built | the practice set |
| Practice statistics (time per lesson, error rate per character) | Built | `progress` (minutes, tries and misses per character, Koch level) |
| Statistics web page | Firmware | the Wi-Fi page |

## Head copy and copy tests

| Feature | Status | Where / why |
|---|---|---|
| Head copy (word at a time, then check) | Built | stop/next/repeat + `copy::Scorer` |
| Score a copy test | Built | character error rate by edit distance, per-character right/missed, best run |

## QSO practice

| Feature / setting | Status | Where / why |
|---|---|---|
| QSO bot (sidetone only, never on air) | Built | `qso::QsoBot` |
| Kinds: POTA/SOTA, standard, contest | Built | `QSO_KIND` |
| Difficulty: beginner, intermediate, advanced | Built | `QSO_LEVEL` |
| Contest exchange: zone or serial | Built | `CONTEST_EXCH` |
| QRS / QRQ change the bot's speed | Built | |
| Own call sign and name | Built | `set_call`, `set_name` |
| Either side calls CQ | Built | (an addition) |
| Check the operator's copy of the bot's over (facts and error rate) | Built | `QsoBot::check_copy`, `sbx_morse_qso_check` (an addition, 2026-12-20) |
| Reset game scores | Built | `sbx_morse_reset_scores` |

## Games

The reference manual names seven games (Morse Invaders, Fight the Pileup,
Radio Cave, Morsel, Trailblazer, Fox Hunt, Memory Chain); the parts read did
not say how they play. ShackBox's games are its own designs:

| Game | Status | Where |
|---|---|---|
| Falling letters (key each letter before it lands; faster with each level and with accurate runs; accuracy counted; a game in progress saved and resumed) | Built | `game::Falling` (accuracy and save added 2026-12-20) |
| Memory chain (repeat a growing string) | Built | `chain::Chain` |
| Pileup (several callers at once at different pitches and speeds) | Built | `pileup::Pileup` (the firmware plays the callers) |
| Others named in the manual | Not built | gameplay unknown from what was read; new ideas can be designed later |
| High scores | Built | `progress` best slots |

## Radio link, decoder, device

| Feature / setting | Status | Where / why |
|---|---|---|
| Morse over its own LoRa radio | Not possible | no LoRa radio in the IC-705 (and the trainer never transmits) |
| Morse between two units over Wi-Fi / ESP-Now | Not built | "practising with another ShackBox over Wi-Fi is a later maybe" (CLAUDE.md) |
| Key an external transmitter from the trainer, line-out keying, internet CW | Not wanted | the trainer never keys; real CW goes through ShackBox's CW keyer and tx_guard |
| Remote keyer / remote rig over the network | Not wanted here | a transmit feature, not training |
| CW decoder from audio | Exists | `crates/cw` decoder (sbx_cw_*), audio from the firmware's feed |
| CW decoder from a straight key or paddle (check your own sending) | Built | `cw::keyin` |
| Decoder bandwidth wide/narrow | Firmware | a setting for the existing decoder |
| Settings snapshots (8) | Built | `settings::Snapshots` |
| Wi-Fi setup, firmware update, file upload | Not wanted / Firmware | ShackBox has its own Wi-Fi page and `put` |
| Sleep, time-out, quick start, battery, hardware menu | Not wanted | the radio's own power and start-up |

## Added beyond the reference

- Morse audiobook (`book::Book`): a plain-text book sentence by sentence,
  chapters, resume and skip back (Bruce's request); paragraphs, skip back a
  paragraph, pause, a saved place with a CRC and the sidetone timing from
  the trainer's settings (2026-12-20).
- Copy-test scoring by sound (+ and `<AR>` count the same).
- Every setting refused, never clamped, out of range; the settings file has
  a version and CRC and loads damaged data as defaults.
