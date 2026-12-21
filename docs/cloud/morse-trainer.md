# cloud/morse-trainer: the Morse trainer and games library

Branch `cloud/morse-trainer` (cloud session, 2026-12-19). Library and C
interface only; nothing in firmware/, site/ or CLAUDE.md was touched. Not
merged into master. **Nothing ran on a radio. Nothing transmits.**

The aim (Ideas list, "Morse trainer and games"): the IC-705 does everything
Bruce's stand-alone Morse trainer does, so that can stay at home. The
feature-by-feature comparison is in `docs/cloud/morse-trainer-parity.md`.

## What was built

`crates/cw` (extended, each with tests):

- `keyer.rs`: `set_extra_gaps(char_dits, word_dits)` for stretched spacing
  (character gaps 3..45 dits, word gaps up to 7 + 42 + 98).
- `sidetone.rs`: `set_timing(wpm, char_wpm, weight, extra_char, extra_word)`
  (Farnsworth, weight, spacing) for the trainer's speaker sidetone.
- `paddle.rs` (new): paddle keyer ticked at 1 ms: iambic A, iambic B with
  dit and dah latch points (0..100 %), ultimatic, non-squeeze, straight key;
  latency (when the paddles are read in the gap), automatic character
  space, paddle swap, speed and weight. Its output is a tone on/off for the
  sidetone, not a key line.
- `keyin.rs` (new): keyed-input decoder: key on/off per tick to characters,
  prosigns and word spaces; fixed speed (paddle) or following the operator
  (straight key).

`crates/morse_trainer` (new, `no_std`, no allocation, no floating point):

- `settings`: 43 settings, each with range, step and default; refused (not
  clamped) out of range, plus two rules between settings (character speed
  not below speed, group minimum not above maximum); practice set, own call
  and name. File layout "MT", version, count, values, CRC-32: a damaged or
  newer file, or any bad value, loads as defaults; an older file with fewer
  values keeps them and takes defaults for the rest. Eight snapshots with
  their own CRC.
- `chars`: 56 characters (letters, digits, 14 punctuation marks, 6
  prosigns) with class masks; ShackBox's own Koch order (53 distinct sounds,
  52 lessons; the reasoning is in the source); a tokenizer that compares
  text by Morse sound (`+` and `<AR>` are the same).
- `content`: own word list (180+ common English words), ham abbreviations
  and Q-codes, first names, made-up town names (two syllable lists
  combined), US state and some Canadian province abbreviations, generic
  rigs/antennas/weather; call signs generated from ITU prefix blocks by
  region with a random suffix (never a list of real stations).
- `gen`: the generator, deterministic for a seed: random groups, words,
  abbreviations, call signs, prefixes, mixed, Koch (learned characters),
  Koch adaptive (missed characters more often), practice set, made-up QSOs
  (POTA, ragchew, contest; sometimes a repeat request), the user's training
  file (word by word, resume by line, optional random skips), the Koch
  lesson's new character; word limit, each word twice, Koch filter for the
  word modes, last item for "repeat".
- `file`: training files (\SHACKBOX\MORSE): up to 32 KB, 1024 items, 120
  characters a line; `#` comments and blank lines skipped; refused with the
  line and column for a non-text byte, a character with no Morse code or an
  unknown prosign. The file stays in the caller's buffer; only line offsets
  are kept.
- `echo`: echo trainer with repeats (0..6 or until right), adaptive speed
  (step and run length set), speed cap, statistics.
- `copy`: copy scoring: edit distance by sound, character error rate,
  per-character right/missed, longest right run.
- `qso`: QSO practice bot: POTA/SOTA, ragchew and contest; the bot or the
  operator calls CQ; beginner, intermediate and advanced levels (what it
  insists on, how soon it gives up); QRS/QRQ; AGN/? repeats.
- `game`: falling letters (state machine, events, levels: 10% faster and
  10% more often every 10 cleared; a landed letter costs a life and eases
  the speed 5%).
- `chain`: memory chain. `pileup`: callers with pitch offsets, speeds and
  delays; full call works one, `K1?` asks the matching ones again, QRZ asks
  everyone; the pileup grows every two rounds up to six.
- `progress`: tries and misses per character (halved when near full),
  Koch level, practice minutes, six high scores; "MP" layout with CRC-32;
  adaptive weights (never-tried characters come up, missed ones more).
- `book`: Morse audiobook: a plain-text book pushed in pieces of any size;
  sentences with their chapter and file offset; resume at a sentence
  (including at a heading), skip back up to 16 sentences, chapter list;
  curly quotes, dashes and ellipsis mapped, anything else unsendable
  skipped; long sentences split at a space.

C interface (`crates/shackbox-ffi/src/morse_if.rs`,
`include/shackbox_morse.h`, `sbx_morse_*`), plus
`sbx_cw_sidetone_set_timing` in `shackbox_cw.h`. Integers and pointers only
(both files are in the `abi_guard` lists).

## Never transmits

- The trainer crate gives text, timings and scores only; the paddle keyer
  gives a tone on/off for the speaker sidetone.
- `morse_if::tests::never_transmits` drives every part (keyer, generator,
  QSO bot, games) for 5 s of ticks and checks after every tick that the
  transmit keyer in `cw_if.rs` is idle with PTT released; it also checks
  that the interface's code names no `cw_if`, `sbx_cw_`, PTT, `tx_guard`,
  `txg_`, `radio_tx`, `gen_tx` or keyer, and that the trainer crate's code
  names no PTT, `tx_guard`, `radio_tx` or the transmit keyer.
- The host C test checks the transmit keyer is idle after each part.

## Static memory

Measured on the ARM build (`armv7a-none-eabihf`, `llvm-nm`):

| Symbol | Section | Bytes |
|---|---|---|
| `morse_if::G` (settings, snapshots, progress, generator, echo, paddle, decoder, QSO bot, games, book) | .data | 4056 |
| `morse_if::FILE` (training file line index) | .bss | 3076 |
| `morse_if::SCORER` (copy comparison table) | .bss | 4225 |
| `morse_if::CHAPTERS` (book chapter list) | .bss | 2056 |
| **Total** | | **13,413** |

A compile-time check keeps it under 24 KB. The training file itself is lent
by the caller (up to 32 KB), not held here. Stack: the largest frames are a
few hundred bytes (token arrays of 64 x 2 bytes, a 208-byte sentence copy);
not measured on the radio. The 4 KB in .data also adds about 4 KB to
APP.BIN.

## Tests that ran (all passed)

- `cargo test --workspace --release`: 1558 passed, 0 failed, 29 ignored
  (the ignored ones are other crates' real-recording tests).
- New tests: `crates/morse_trainer` 53 unit tests; `crates/cw` paddle 8,
  keyin 3, keyer +1 (extra gaps), sidetone +1 (timing); `shackbox-ffi`
  `morse_if` 5 and `cw_sidetone_if` +1.
- Relations, not constants: echo speed rises only after the set run of
  right answers and never rises after a miss; the falling-letters game is
  faster with shorter spawn times after levels and eases after a landing;
  a higher game speed setting falls faster; the pileup never shrinks and
  grows over rounds; copy error rate rises with each added error; missed
  characters are picked more often (about 9 to 1 for weights 9 and 1).
- Settings and progress: round trips; every single flipped bit of the
  settings file and every truncation give defaults; a good CRC over an
  out-of-range value gives defaults; an older 10-value file upgrades; a
  newer version byte is refused; every flipped byte of the progress file
  is refused, as are misses above tries.
- Fuzzing: 3000 random training files (some 40 KB) and 300 random books
  (random chunk sizes): no panic, every item and sentence within limits
  and sendable.
- Determinism: every generator kind gives the same 40 items for a seed and
  different ones for another seed; the same for call signs, games and
  pileups.
- Book: any chunk size from 1 to 19 bytes gives the same sentences as one
  push; resuming at any sentence (headings included) gives the rest the
  same.
- `cargo clippy --workspace --release --all-targets -- -D warnings`: clean.
- ARM build of `shackbox-ffi` for `armv7a-none-eabihf`.
- C tests: `make -C crates/shackbox-ffi/c test` (with Open705 develop cloned
  next to the repo), including the new `test_morse` (settings file,
  generator, a refused and a good training file, echo speed-up and
  slow-down, paddle read back, copy score, QSO bot, falling letters, high
  score, progress round trip, book with resume) and `test_cw_sidetone`.

## Not done

- Anything on a radio: timing at the 1 ms tick, sidetone sound and level,
  RAM and stack on the ARM.
- Gameplay of the reference's other games (not described in what was
  read); the reference's other club Koch orders; in-file tone/pause marks;
  "each word twice" timing variants; a rare-prefix switch; an echo log of
  reaction times.
- Mixing several pileup callers into one audio stream (the firmware plays
  them, e.g. with several sidetones or one after another).
- Real operators: the QSO bot's parsing is tested with typed text only, and
  the keyed-input decoder on synthetic keying only.

## What the firmware still needs

- The screens: trainer menu (generator, echo, Koch, head copy, QSO bot,
  games, audiobook, statistics), the falling-letters drawing from
  `sbx_morse_game_letter`, and touchscreen paddle keys.
- The Morse settings page, walking `sbx_morse_settings_count`,
  `sbx_morse_setting_name` and `sbx_morse_setting_range`; save and load
  the settings, snapshots and progress files on the card.
- The KEY-jack paddle/straight key input (read the contacts every 1 ms into
  `sbx_morse_key_tick`); until then touchscreen keys.
- The sidetone wiring: `sbx_cw_sidetone_start/set_timing/send/read` into
  the speaker path at the pitch, volume and edge settings, and the
  `sbx_morse_key_tick` tone on/off as a keyed sidetone.
- The \SHACKBOX\MORSE folder: list the user's files, read one into a
  buffer, `sbx_morse_file_lend`, show the error message and line when
  refused; upload over USB `put` and the Wi-Fi page; books pushed from the
  card in pieces with the resume point saved.
- A check on the radio that practice never asks tx_guard for anything.

## 2026-12-20: cloud/morse-extend (falling letters, QSO copy check, book)

Branch `cloud/morse-extend` (cloud session, from master 3a8156b1). Library
and C interface only; nothing in firmware/, site/ or CLAUDE.md was
touched. Not merged. **Nothing ran on a radio. Nothing transmits.**

### Built

- `util`: `Rng::state` / `Rng::from_state`, so a saved game continues the
  same random sequence.
- `game` (falling letters): accuracy rule: every 5 letters cleared in a
  row with no wrong key and no landing, the fall gets another 5% faster
  (`Event::Streak`); a wrong key (one character matching no falling
  letter) or a landing ends the run, a wrong key costs nothing else.
  Counters for hits, wrong keys and landings and an accuracy figure in
  thousandths. Fall speed capped at 2000 thousandths a second (keeps the
  arithmetic in range; never reached in play). Save/resume of a game in
  progress: 64 bytes ("MG", version 1, lives, score, cleared, hits, wrong,
  landed, base speed, speed, spawn interval, time to the next letter,
  pool, random state, level, run, game-over flag, padding, CRC-32);
  letters in flight are dropped and the screen starts clear; a damaged,
  short or newer record, or one with an impossible value (lives above 3,
  empty pool, speeds out of range, hits not equal to cleared...) is
  refused.
- `copy`: `Scorer::score_long` for texts up to 256 characters and spaces
  (a whole over). Error count and rate are exact (two-row edit distance);
  right/missed per character comes from lining up pieces of up to 48
  tokens with the best-matching stretch of the copy. Same answer as
  `score` for texts that fit 64.
- `qso`: the bot remembers the facts it actually sent (its call, the
  report, name, QTH or state, contest number) and which were in its
  current over (`fact` bits). `check_copy` takes what the operator wrote
  down and returns which facts were copied (by sound; cut numbers read, so
  5NN = 599, T = 0, and a serial with or without its leading zeros), plus
  the copy's score against the whole over; per-character statistics go to
  Progress when given. Wording varies a little (GM/GA/GE, three ways to
  thank for the call, HW?/HW CPY?, sign-offs), always the same for a seed.
  Calls are still made up from prefix blocks.
- `book`: paragraph starts (after a blank line, after a heading, a
  heading itself, the file's first sentence), kept in the history;
  `back_paragraph()` goes to the start of the current paragraph when
  inside one, or to the previous paragraph's start when already at a
  paragraph's first sentence (the oldest remembered sentence when further
  back than the 16 remembered); `set_paused` (no sentence given while
  paused; pushing stops at the next one); `current()`; `start_at_para`
  to resume with the saved paragraph flag (`start_at` unchanged:
  paragraph start only at offset 0). `Mark::to_bytes` / `from_bytes`: 20
  bytes ("MB", version 1, paragraph flag, offset, chapter, CRC-32);
  damaged, newer or unknown-flag records refused. `book::timing(&Settings)`
  gives the sidetone timing the book plays at (speed, character speed
  with Farnsworth or equal to the speed, weight, extra character and word
  spacing, pitch, edge time, volume).
- C interface (`shackbox_morse.h`): `sbx_morse_game_accuracy`,
  `_game_save_bytes/_save/_load`, `SBX_MORSE_EV_STREAK`;
  `sbx_morse_qso_facts`, `_qso_fact`, `_qso_check`
  (`sbx_morse_qso_check_t`, `SBX_MORSE_FACT_*`);
  `sbx_morse_book_start_para`, `_pause`, `_paused`, `_paragraph`,
  `_back_para`, `_mark_bytes`, `_mark_save`, `_mark_encode`, `_mark_load`,
  `_timing` (`sbx_morse_timing_t`). Integers and pointers only.
  `firmware/src/include/shackbox_morse.h` is a copy of the old header and
  was not touched (firmware/ is off limits here): copy the new header
  there when this merges.

### Tests that ran (all passed)

- New `morse_trainer` tests: Rng restored from its state continues the
  same sequence; an accurate run is faster than the same game with one
  wrong key, which gets no speed-up and lower accuracy; a wrong key costs
  no points, lives or speed; a landing ends the run and lowers accuracy;
  a saved game resumes with the same score, level, cleared, lives,
  speeds, spawn time and counters, a clear screen, the same bytes when
  saved again, and drops the same next letter as the original; every
  flipped bit and every truncation of a saved game refused, as are a
  newer version, too many lives, an empty pool and a speed past the cap
  under a good CRC. Long copy scoring: same as `score` for short texts,
  0 errors for a perfect copy of a ~100-character over, each added
  wrong letter raises the count by exactly one and is the one missed, a
  dropped word counts each of its characters and spaces. QSO copy check:
  every fact in the over is in it; a perfect copy gets all facts and no
  errors (statistics counted); a log-style copy of just the facts gets all
  facts and a high error rate; a wrong name misses that fact only;
  contest copies with 599/5NN and cut or plain serials match; wording
  differs across seeds and repeats for a seed. Book: paragraph flags for
  blank lines (also CR LF), indentation and headings, the same for every
  chunk size 1..11; `back_paragraph` checked after every sentence against
  the rule; resuming at a paragraph start with its flag replays the same
  sentences and flags; pause holds the next sentence and the place;
  every flipped bit and truncation of a mark refused; the timing for 500
  random allowed settings is accepted by `cw::sidetone::set_timing` and
  never has character speed below speed.
- `shackbox-ffi` `morse_if`: a new test through the C calls (game
  accuracy, save, resume, a refused record keeps the game; QSO check of a
  real over and of an empty copy, one fact at a time; book pause,
  paragraph flags, back a paragraph, mark save/encode/load and a damaged
  mark refused, timing). `never_transmits` now also drives the QSO copy
  check, game save/load and book pause, and still checks the transmit
  keyer idle with PTT released after every tick.
- `cargo clippy --workspace --release --all-targets -- -D warnings`: clean.
- ARM build of `shackbox-ffi` for `armv7a-none-eabihf`.
- C tests: `make -C crates/shackbox-ffi/c test` (Open705 develop cloned
  next to the repo), `test_morse` extended with the new calls.
- `cargo test --workspace --release`: 2016 passed, 0 failed, 31 ignored
  (the ignored ones are real-recording tests in other crates).

### RAM

Measured with `llvm-nm` on the ARM build: `morse_if::G` 4120 bytes
(.data; was 4056, +64: the game's counters, the QSO bot's facts, the
book's paragraph and pause state). `FILE`, `SCORER` and `CHAPTERS`
unchanged. Total static 13,477 bytes (was 13,413). Stack, not measured:
`score_long` holds two 256-token arrays, 256 flags and 64 more (about
1.3 KB) and its edit distance two rows of 257 (about 1 KB);
`check_copy` adds a 256-byte copy. Use it from a task with a few KB of
stack.

### Not done

- Nothing on a radio: the screens for game resume, copy check and the
  book's paragraph and pause keys; saving the game and the book's place on
  the card.
- The QSO copy check is per over; a whole-contact summary is left to the
  screen (keep the `CopyCheck` of each over).
- Real operators' copies: tested with typed text only.

