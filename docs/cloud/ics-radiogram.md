# cloud/ics-radiogram: ICS-213 and ARRL radiogram texts

Cloud session, 2026-12-20 (Bruce's task of the same day). No radio;
everything below ran on a PC. Not merged: the laptop session reviews and
merges. User-facing description: `docs/EMERGENCY.md` ("ICS-213 general
message", "ARRL radiogram"). Sources: `docs/PROVENANCE.md`.

## Where it lives, and why

In `crates/emergency`, not a new crate: the ICS-213 form, its checks, the
fixed-size `Text` and the buffer writer already lived there, so the
ICS-213 parts extend the existing form (no second ICS-213 type) and the
radiogram reuses the same helpers. Winlink, the BBS and the screen can call
it from there (`emergency` is `no_std`, no allocation, no float; its only
dependency is `logbook`).

## What was built

- `ics213` (extended): message and reply hold line breaks (`text::Body`,
  printable ASCII plus LF, CR LF stored as LF); typed signatures for
  blocks 8 and 10 (`approved_sig`, `replied_sig`) standing in for the
  paper form's signature boxes; the screen rendering keeps the message's
  own lines. The old C call `sbx_emg_ics213_render` and its struct are
  unchanged (it now also accepts line breaks in message and reply).
- `ics213_text` (new): a layout that reads back. `ICS-213 GENERAL MESSAGE`,
  one `LABEL: value` line a field (18 labels), `MESSAGE:` ... `END
  MESSAGE`, `REPLY:` ... `END REPLY`, `END ICS-213`. Empty optional fields
  are left out; label lines at most 80 characters, message lines at most a
  chosen 40..120 (longer refused, `wrap_body` re-wraps first), printable
  ASCII only: fits the BBS's 120-character printable lines. Reading skips
  anything before the start and after the end (Winlink headers, a
  greeting), takes labels in any case and dates as `YYYY-MM-DD`,
  `YYYYMMDD` or the FEMA form's month/day/year; strict errors with the
  input line (unknown label, a label twice, value too long, bad date, no
  end, incomplete form). The form handed in is untouched on an error.
- `radiogram` (new): the NTS message. Preamble (`SVC`, number 1..999999,
  `TEST` + R/W/P/EMERGENCY, HXA..HXG with their numbers, station of origin,
  check with `ARL` and relay corrections `13/12`, place of origin, time
  filed with zone, month day), up to 6 address lines, telephone, the two
  operator notes, text (600 bytes, about 100 groups), signature, `RCVD` /
  `SENT` records. `build` writes `NR ... BT ... BT ... AR` (5 or 10 groups
  a line, CR LF or LF, `NR` optional); `parse` reads it back (a header
  before the preamble skipped, any case, blank lines ignored, no `AR`
  accepted with a warning); `view` wraps it to 20..120 characters for the
  screen. Handling is written as the guidelines show: `HXCE` when no code
  carries a number, `HXA50 HXC` otherwise.
- Check count: one group per space-bounded run (MPG 1.1.5, 1.3.4), `ARL`
  before the check when the text holds an `ARL` group. On reading, a wrong
  check, a missing or extra `ARL`, `X` last, characters a radiogram does
  not carry, more than 25 groups, `TEST` with no TEST/EXERCISE in the text
  and a missing `AR` are **warnings** (bits), never refusals, since a relay
  keeps the received check (MPG 1.1.5).
- `rgconvert` (new): plain text to radiogram text: capitals, periods to
  `X` (a run of them one `X`, never the last group), decimal points to `R`,
  `? ! - : @ _ ~ # \` spelled (QUERY, EXCLAMATION, DASH, COLON, AT,
  UNDERSCORE, TILDE, POUNDSIGN, BACKSLASH), a period straight before a
  letter or figure is `DOT` (addresses), commas dropped (or `COMMA` on
  request), quotes and brackets dropped, a typed final `X` left out; every
  change counted for the screen.
- `wrap` (new): word wrapping to a width with a continuation indent.
- `text`: `Body`; `Text` and `Body` now compare by content (bytes left past
  the length from an earlier longer value no longer make equal texts
  unequal); `Out::ends_with` / `truncate`.
- C interface `include/shackbox_traffic.h`, `src/traffic_if.rs`: 18
  functions, `sbx_ics213_*` (clear, set, get, wrap, build, view, parse)
  and `sbx_rgram_*` (clear, set, get, set_check, warnings, count, build,
  view, parse, convert). Fields are set and read as text in the forms the
  layouts use (`TEST P`, `HXA50 HXC`, `ARL 12`, `DEC 20`, `1830Z`), so no
  struct is shared beyond an 8-byte error and a 12-byte report. Integers
  and pointers only; the `.rs` and the header are in the `abi_guard` lists.
  Nothing in it sends or keys (a test checks the function names).

## Tests that ran (all pass)

- `cargo test --workspace --release --no-fail-fast`: 2038 passed, 0
  failed, 31 ignored (the ignored ones are the existing real-audio
  surveys and slow checks).
- `cargo clippy --workspace --all-targets -- -D warnings`: clean, no
  `allow` added.
- `cargo build -p shackbox-ffi --release --target armv7a-none-eabihf`:
  builds.
- `make -C crates/shackbox-ffi/c test OPEN705=<clone of va3bpf/Open705
  develop>`: all 62 C host test programs pass, including the new
  `test_traffic` and the existing `test_emergency`.

`crates/emergency`: 82 unit tests (was 47), among them:

- Check count: every example row of MPG 1.3.4 (one, two and three groups:
  `X`, `145R67`, `34TH/CMD`, `ARL SIXTY SEVEN`, `7035 DECIMAL 7` ...), a
  standalone `/` (1.3.1); the worked messages of MPG 1.1.5 (check 12, and
  its `ARL 12` form, read from the example preamble `1 R HXE W1AW 12
  NEWINGTON CT 1830Z JUL 1`) and 1.3 (`ARL FORTY SIX ...`, check ARL 25);
  the converter turns plain-text versions of both into texts with those
  counts.
- A wrong check built, read back unchanged and flagged; a correction
  `19/18` clears the flag; `ARL` missing/extra; every other warning.
- Every precedence with and without `TEST`, read from letters, words and
  lower case; `E` refused (EMERGENCY always spelled out). Every HX code,
  their numbers, the 1.1.3 forms `HXAC` and `HXA50 HXC`, eleven malformed
  groups refused, and all 128 code combinations round-tripped.
- Round trips of eleven radiograms (no time, no phone, zone `EDT`,
  unmarked time, one and six address lines, a call sign starting `HX`, an
  ARL text, a text at the 600-byte limit) in 5/10 groups a line, CR LF and
  LF, with and without `NR`: 88 build-and-read cases, equal field by field.
- The documented layout byte for byte (both forms).
- ICS-213 round trips with every field, CR LF and LF, three widths, all
  values at their limits and a 1000-byte body; lenient reading (headers,
  lower case, `12/17/2026`, `15:53`); every parse error with its line;
  build refusals (long line, a body line reading `END MESSAGE`, width,
  room); `wrap_body` then build reads back.
- Fuzz: 20,000 mutated ICS-213 layouts and 30,000 mutated radiograms
  (bytes flipped, removed, cut, markers such as `BT`, `AR`, `HX`, `OP NOTE`
  inserted) plus random bytes never panic; every radiogram that reads also
  builds and reads back the same. 400 random inputs through the converter
  always give capitals, figures and `/` only, single spaces, no final X.

## RAM and size (ARM, armv7a-none-eabihf release)

- New statics: `traffic_if::ICS` 2568 bytes (`.bss`), `traffic_if::RG`
  1396 bytes (`.bss`): 3964 bytes, linked only if the firmware calls the
  `sbx_ics213_*` / `sbx_rgram_*` functions. Measured with `llvm-nm -S`.
- `emergency_if::FORM` (the existing render scratch) is 2568 bytes now;
  the two signature fields added 88 bytes to the `Ics213` type
  (2 x 44, computed from the layout, not measured against the old build).
- Code and read-only data of the new modules and glue in the unlinked
  library: about 32.8 kB (sum of `llvm-nm -S` sizes before the firmware's
  link drops unused code; the linked cost on the radio is not measured).
- Stack: the largest frames are buffers on the stack: ICS-213 parse and
  `Body::try_set` 1000 bytes each, `sbx_ics213_wrap` 2000, radiogram
  `view` 2048, `give_with` 400. Not measured with `tools/stack_depth.py`
  (that runs on the firmware build): call them from a task with at least
  6 kB free, or check with the tool at the merge.

## How the firmware would call it (not built: firmware/ untouched)

- Emergency page, ICS-213: the entry screen sets each field with
  `sbx_ics213_set` as the operator types (re-reads with `sbx_ics213_get`),
  shows `sbx_ics213_view(width)` as the preview, and on SAVE writes
  `sbx_ics213_build(80, 1, ...)` to `\SHACKBOX\...` (a folder in sd_paths
  for messages is still to choose). A received Winlink or BBS message is
  passed to `sbx_ics213_parse`; on 0 the page shows the form, on -1 the
  line and kind from `err`.
- Radiogram: the same with `sbx_rgram_*`. The compose screen offers
  `sbx_rgram_convert` on the typed text (and shows the report: "2 periods
  sent as X, 1 comma dropped"), then `sbx_rgram_set(SBX_RG_TEXT, ...)` and
  `sbx_rgram_set_check()`. Before sending it shows `sbx_rgram_warnings()`
  in words; a relay keeps the received check and the operator may add a
  correction (`13/12`).
- Winlink outbox: the built text is the message body for
  `winlink::message::Writer::body` (CR LF), subject from the ICS-213
  subject or `RADIOGRAM NR <n> <precedence>`; the inbox hands bodies to
  the two parsers to offer "open as form". Packet BBS: the same text as a
  message body (all lines printable, under 120 characters).
- Anything that sends (Winlink over ARDOP/packet, the BBS on air) goes
  through tx_guard as always; this code only makes and reads text.

## Not done

- The firmware pages, the card folder for saved forms, and calls from the
  Winlink outbox/inbox and the BBS: firmware work for the laptop.
- No interop check: the ICS-213 layout is our own (ShackBox to ShackBox,
  or a person reading it); it is not Winlink Express's form format, whose
  templates were not read. A radiogram typed by another program in the
  usual `NR ... BT ... BT ... AR` form should read, but none was tried.
- The FEMA booklet and the two ARRL documents were read through a
  summarising web fetch, not page by page: the field list, the counting
  rules and the examples match what the fetch returned; a person should
  glance at MPG chapter 1 sections 1.1-1.4 against `radiogram.rs`'s
  comments once.
- Not implemented from the guidelines: service-message (SVC) contents and
  the "ARL" message texts themselves (only their counting), CFM lines for
  RTTY, the delivery record block (MPG 1.7-1.9 beyond RCVD/SENT), a
  nine-digit ZIP check (`DASH`), the per-line "five or ten groups" rule
  when reading (any number of groups a line is read).
- `rgconvert` guesses: a sentence ending with no space before the next
  word (`Done.Next`) becomes `DOT`; commas are dropped by default (the
  guidelines say to spell punctuation; dropping is our choice to keep the
  check short, `spell_commas` gives COMMA).
- The radiogram `view` and ICS-213 parse stack use and the linked code
  size on the radio are not measured.
- One commit on this branch (the first) was pushed with a clippy doc
  warning; the next commit fixed it.
