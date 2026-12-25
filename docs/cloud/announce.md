# cloud/announce: spoken readout for blind operators (library + packer)

Built by a cloud session on 2026-12-24 with no radio, on branch
`cloud/announce` off `b3-int`. PC-tested only, nothing on a radio, nothing
keys or connects. Nothing in `firmware/`, `site/` or `CLAUDE.md` was
touched. **No audio ships**: this is the format, the logic and the packer
only — the operator records the clips.

## What it is

A blind operator cannot read the screen, so ShackBox reads it aloud in a
voice the operator records. This work is the **library half**: turn the
frequency, mode, S-meter, battery and any menu/text into a fixed list of
word tokens, which the firmware then speaks as the user's own recorded
clips (one card file, the *voice pack*) or sends as Morse when no pack is
present. The firmware page, the audio playback and the hooks into the real
readouts are the radio side and are **not** built here.

## Built

### `crates/announce` (no_std, no alloc, no float, `forbid(unsafe_code)`)

- **`Word`** — the fixed, append-only readout vocabulary (76 words): the ten
  digits, A–Z, the units and signs (`point`, `plus`, `minus`, `mhz`, `khz`,
  `hz`, the S-meter `S`, `dB`, `volts`, `percent`, `battery`, …), the status
  words (`mode`, `menu`, `power`, `watts`, `on`/`off`, `charging`,
  `external`, `tx`/`rx`, `error`), a word `space`, and the 15 mode names
  (USB…M17). Each word has a **stable integer `index()`** (its clip slot in
  the pack), an ASCII **`label()`** (its Morse text) and a filename
  **`stem()`** (what WAV the packer reads). The index is append-only, so a
  pack recorded today keeps working as words are added.
- **Readout builders** (write a `&[Word]` into a caller buffer, no alloc, no
  panic if the buffer is small — the list is only clipped):
  - `frequency(hz)` — digit by digit, as hams and CW read a dial:
    `14_074_000` → "1 4 . 0 7 4 MHZ"; `7_100_000` → "7 . 1 0 0 MHZ";
    `14_000_000` → "1 4 MHZ" (no point for a whole MHz); Hz resolution kept
    when significant, else trimmed to the kilohertz.
  - `mode(code)` — a mode code to its mode word (unknown → "error").
  - `smeter(s_unit, over_db)` — "S 9 + 2 0 DB"; clamps above S9.
  - `battery(percent)` — "battery 7 5 percent"; clamps to 100.
  - `spell(text)` — a menu name, a call sign or any label, letter/digit by
    letter/digit, with `.`/`+`/`-` and spaces; other bytes skipped.
- **`to_morse(words, out)`** — the Morse fallback: renders a token list as a
  plain ASCII string for the CW keyer (`crates/cw`). Glyph words (single
  char) join (`14.074`); whole words and the explicit `space` are set off by
  single gaps, with no leading/trailing or double spaces.
- **`pack`** — the voice-pack file *reader* (the firmware owns the card and
  the I/O): `VoicePack::parse(header, file_len)` validates the magic,
  version, clip count and a **CRC-32** over the header, then `clip(index)`
  gives the file offset and length of each word's PCM clip, bounds-checked
  against the real file length (a bad table is a refusal, never an
  out-of-range read), or `None` to tell the firmware to fall back to Morse
  for that word.

### `crates/shackbox-ffi` C interface (`shackbox_announce.h`)

`sbx_announce_freq/mode/smeter/battery/spell` write word indexes into a
caller `int32` buffer; `sbx_announce_morse` renders an index list as an
ASCII Morse string; `sbx_announce_word_label`/`sbx_announce_word_count`
expose the vocabulary; `sbx_vpk_check`/`sbx_vpk_clip` read the pack header
and say where each clip lies in the card file. Integers and pointers only —
**no float across the interface** (the `abi_guard` test passes).

### `tools/vpk/vpk.py` — the PC packer (standard library only)

Bundles a user's own WAV clips (one per word, named `<stem>.wav`) into one
`.vpk` card file in the exact layout the Rust reader validates. It refuses a
clip that is not PCM mono 16-bit at the pack sample rate (default 8000 Hz),
leaves a missing clip's slot empty (Morse fallback), and `--list` prints the
76 words to record with what each is read for. `tools/vpk/words.txt` is the
index-ordered stem list the packer reads; a crate test keeps it in lock-step
with `Word::stem()` so the tool never drifts from the vocabulary.

### File layout (little-endian)

```
 0  magic "SVP1"      | 4  version u16=1 | 6  word_count u16 | 8  sample_rate u32
12  reserved u32=0    | 16 index: word_count * { u32 pcm_offset, u32 pcm_len }
    header_crc u32 (CRC-32 over bytes 0..16+8*word_count) | then the PCM blob
```

PCM is 16-bit signed mono at `sample_rate`; `pcm_offset` is measured from the
first byte of the blob; `pcm_len == 0` means no clip for that word.

## Tested (PC only)

- `cargo test -p announce --release`: 20 unit tests + 1 doctest. Readouts
  (frequency incl. whole-MHz, sub-MHz and Hz resolution; mode; S-meter with
  and over S9; battery with clamp; spelling), Morse rendering (frequency,
  S-meter, battery, word gaps, two named words, no double/edge spaces),
  index stability and round-trip, labels ASCII, `stem()` unique and
  filename-safe and matching `words.txt`, and pack parsing (round-trip clip
  offsets, bad magic/version/count/CRC, short buffer, a clip past end-of-file
  dropped, every single-byte flip and truncation of the header either
  refused or safe).
- `cargo test -p shackbox-ffi --release --lib`: the 5 `announce_if` C-ABI
  tests pass and `abi_guard` passes (no float in the interface).
- `python3 tools/vpk/test_vpk.py`: 6 tests (synthetic WAVs, stdlib only) —
  layout/offsets/CRC match a reference reader mirroring `pack.rs`, present
  clips packed and missing slots left empty, stereo/wrong-rate/8-bit refused,
  sample rate carried through, `--list` runs.
- **Python → Rust cross-check**: the packer writes a pack and the Rust
  reader reads it (`crates/announce/tests/vpk_cross.rs`, `#[ignore]`d, run
  with `ANNOUNCE_VPK=<file> ANNOUNCE_VPK_CLIP0=<len> cargo test -p announce
  --release --test vpk_cross -- --ignored`). Run this session: a 2-clip pack
  (76 words, 8000 Hz) read back with clip 0 at the right offset and length.
- `cargo clippy -p announce --all-targets` and `-p shackbox-ffi --lib`:
  clean. `cargo fmt --check`: clean. Builds for `armv7a-none-eabihf`.

### Size report (`armv7a-none-eabihf`)

Measured standalone at `opt-level="s"`, no LTO (the shipped build is
whole-library LTO, which is smaller — `stem()`, used only by the packer/test,
drops out as dead code in `APP.BIN`):

```
.text   ~2328 B   (the readout builders, to_morse, the pack reader, crc32)
.rodata ~2741 B   (CRC-32 table 1024 B; the label/stem switch tables ~1216 B;
                   string literals)
.data        0 B
.bss         0 B  (no static mutable state; every builder uses caller buffers)
```

No ARM time measured (no radio). The whole feature is far under a kilobyte of
RAM at runtime (caller buffers only).

## Not done (the radio side, not this task)

- The firmware readout page/toggle, the audio playback of clips from the
  pack file, and the hooks that fire a readout when the frequency, mode,
  S-meter, battery or menu changes (`APP.BIN` is full — `CLAUDE.md`
  2026-12-24 — so wiring waits for the memory-map/card-app decisions).
- Reading the pack's PCM and mixing it to the speaker (the firmware owns the
  card and the audio path).
- Any on-radio test. Nothing here ran on a radio.
- A spoken number vocabulary ("fourteen" vs "one four"): digit-by-digit is
  built (standard for blind/CW operators and a small clip set); whole-number
  words could be a later, larger pack.
