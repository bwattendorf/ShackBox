# cloud/b4-languages: de/es/fr brought up to date, ja confirmed complete

Branch `cloud/b4-languages`, from `origin/beta4`. Data only: three UTF-8
screen-text files under `firmware/src/ui/lang/`. No code, no build, no
firmware behaviour changed; nothing here can transmit or touch a safety
limit.

## What this does

The earlier `cloud/lang-de-es-fr` branch drafted German, Spanish and
French from an older `en.txt` (based on `b3-int`). Beta.4's `en.txt` has
moved on, so those three files are regenerated against **beta.4's**
`en.txt`:

- **18 keys are new in beta.4** — translated here where they are prose,
  left English where they are mode tokens (same rule as the rest of the
  file):

  | key | kept English? |
  |---|---|
  | `NAV_DIGI_GROUP_MORE`, `NAV_DIGI_GROUP_DV` | translated |
  | `APPS_NOT_INSTALLED`, `APPS_NOT_INSTALLED_TILE` | translated |
  | `MPLAY_NOT_TRANSMITTING`, `MPLAY_REPLAY_PLAYING` | translated |
  | `NAV_DIGI_CWSKIM_WHAT`, `NAV_DIGI_WEFAX_WHAT`, `NAV_DIGI_JT9_WHAT`, `NAV_DIGI_XARA_WHAT`, `NAV_DIGI_HAMCLOCK_WHAT`, `NAV_DIGI_FREEDV_WHAT` | translated |
  | `NAV_DIGI_CWSKIM`, `NAV_DIGI_WEFAX`, `NAV_DIGI_JT9`, `NAV_DIGI_XARA`, `NAV_DIGI_HAMCLOCK`, `NAV_DIGI_FREEDV` | English (mode names) |

- **5 keys removed since the old `en.txt`** are dropped from all three
  files: `MORSE_NOT_TRANSMITTING`, `MORSE_REPLAY_PLAYING`, `JS8_GO_ABOUT`,
  `JS8_GO_START`, `JS8_GO_STARTING`. (A stale key would be a skipped line.)

- **0 English texts changed**, so every existing translation stays valid
  and was reused unchanged (keyed by the string id, not re-translated).

`XARA` and `FREEDV`'s one-line descriptions keep the English's
`send TX-locked` as a translated-but-faithful "send locked" phrase
(`Senden gesperrt` / `envío bloqueado` / `envoi verrouillé`), the same
wording the files already use for SSTV/BBS/ARDOP send-lock. `Not while
transmitting` is translated exactly as the existing `MENU_SSB_RX_NOT_KEYED`
string. **No transmit or safety warning was softened, shortened to change
its meaning, or dropped.** Every file's header says MACHINE-DRAFTED and
that EVERY line needs a native-speaker review before a release calls it
finished.

### ja.txt

`src/ui/lang/ja.txt` on beta.4 is **already complete**: 2702 of 2702
keys present, passes `lang.py check` with 0 skipped lines, already carries
all 18 new beta.4 keys translated into Japanese, and is already marked
MACHINE-DRAFTED / native-review-needed in its header. Nothing needed
adding, so **ja.txt is unchanged** (byte-identical to beta.4). The ~441
ja entries that read the same as English are the intentional stay-English
tokens (mode names, units, `MHz`, `SWR`, `DMR ID`, column headers), the
same model de/es/fr use.

## Files

- `firmware/src/ui/lang/de.txt` — Deutsch (changed)
- `firmware/src/ui/lang/es.txt` — Español (changed)
- `firmware/src/ui/lang/fr.txt` — Français (changed)
- `firmware/src/ui/lang/ja.txt` — unchanged
- `firmware/src/ui/lang/en.txt` — unchanged (source of truth)

Each is `KEY=text`, grouped by the source file, following `en.txt`'s own
section comments. A key left out shows the built-in English.

## Coverage

| file | keys with a translation | of | arena text | longest line | glyphs needing LANG.FNT |
|---|---|---|---|---|---|
| de.txt | 2096 | 2702 | 54,962 B | — | 7: `Ä Ö Ü ß ä ö ü` |
| es.txt | 2096 | 2702 | 55,992 B | — | 13: `¿ Á É Í Ó Ú á é í ñ ó ú ü` |
| fr.txt | 2096 | 2702 | 58,483 B | — | 19: `À Â Ç È É Ê Û à â ç è é ê î ô ù û Œ œ` |
| ja.txt | 2702 | 2702 | 68,580 B | — | ~455 kanji/kana |

The ~606 keys shown in English in de/es/fr are the stay-English
categories (units, mode/ham tokens such as FT8/SWR/CW, short front-panel
control labels, column-header and `%`-counter/diagnostic lines) — the same
set the earlier branch left English. No new glyphs were introduced by the
18 new keys, so the LANG.FNT glyph lists are unchanged from the earlier
branch (7 / 13 / 19 Latin accents, far smaller than Japanese's font).

## Tested (checks that actually ran, in `firmware/`)

- `python3 tools/lang.py check src/ui/lang/de.txt` → **0 skipped lines,
  exit 0** (the radio would use the file). Same for `es.txt`, `fr.txt`,
  `ja.txt` — all exit 0, 0 skipped.
- `python3 tools/lang.py gen --check` → `1 checks, 0 failed` (en.txt → the
  generated C is untouched; en.txt was not edited).
- `python3 tools/test_lang.py` → **1084 checks, 0 failed.**
- `python3 tools/test_lang_font.py` → **280 checks, 0 failed.**
- C host tests built with `gcc` and the Makefile's flags (address +
  undefined-behaviour sanitizers where the Makefile uses them):
  - `test_lang` (fuzz) → **11020 checks, 0 failed.**
  - `test_lang_base` → **9 checks, 0 failed.**
  - `test_lang_font` → **110 checks, 0 failed.**
- `python3 tools/test_tx_paths.py` → **52203 checks, 0 failed** (transmit
  paths unchanged, as a data-only change cannot touch them).
- File hygiene (all three): valid UTF-8, no NUL, no CR, final newline, no
  duplicate keys.
- `python3 tools/lang_font.py --chars src/ui/lang/<L>.txt` → the glyph
  lists in the table above.

## NOT tested / not run

- **Native-speaker review** — these are machine translations; the headers
  say so. This is the single biggest gap before a release.
- **On a radio / in the simulator** — nothing here ran on hardware. Label
  **widths** are the real risk (some translations are longer than the
  English label slot, e.g. de `Geschwindigkeit`, fr `Durée d'activité`);
  these need a look at the screens and possibly shorter wording. Not done.
- `test_lang_card` (C) — **did not run**: this machine has no `mkfs.vfat`
  (dosfstools). It makes a FAT card image and exercises en/ja loading; it
  does not read de/es/fr, so the data change does not affect it, but the
  check did not run here.
- `cargo test` / `clippy` / `cargo fmt` / `python3 build.py` (ARM build) /
  the simulator all-pages test / `test_stack_depth` — **not run.** These
  compile Rust/firmware or build the ARM image; the de/es/fr/ja card files
  are **not** compiled into the firmware (only `en.txt` is, via
  `tools/lang.py gen`), so a data-only change to them cannot affect those
  outputs, RAM_MARGIN or stack depth. `test_stack_depth` also needs the
  ARM build this machine did not run.

## Memory, per language, with a file loaded

`LANG_MEM` ≈ arena text + 2 bytes a string (`docs/LANGUAGES.md`):

- de ≈ 54,962 + ~4.2 KB index ≈ **59.1 KB** of heap
- es ≈ **60.2 KB**
- fr ≈ **62.7 KB**
- ja ≈ **73 KB** (plus its ~138 KB LANG.FNT)

Plus the LANG.FNT glyphs once built (a few hundred Latin glyphs for
de/es/fr: far below Japanese). No file loaded → no memory, as today.

## What it takes to OFFER de/es/fr/ja in SET

Today the firmware (`app/lang_card.c`, `docs/LANGUAGES.md`) reads **one**
card file, `\IC-705\LANG.TXT`, and `SET > Display > Language` is a
two-way choice: English, or whatever single `LANG.TXT` the user put on the
card (settings byte 933, `LANG_SAVED_CARD`). It does not pick among named
languages. To offer de/es/fr/ja as named choices, all firmware work
(out of this data-only task):

1. **Multi-file layout.** Move from one `\IC-705\LANG.TXT` to the planned
   `\SHACKBOX\LANG\<code>.TXT` (`de.txt`, `es.txt`, `fr.txt`, `ja.txt`),
   each with its matching `<code>.FNT`. `docs/LANGUAGES.md` already names
   this as the intended place; `src/fs/sd_paths.h` holds the one path.
2. **A language chooser** in `SET > Display > Language`: list the languages
   found on the card by their `LANG_NAME`, save the chosen code, load that
   file + font at the next start (the load, font and memory logic already
   exist in `lang_card.c`, for one file).
3. **Fonts shipped or built.** Build each `<code>.FNT` from an OFL font
   with `tools/lang_font.py` and put it on the card beside the text file.
   de/es/fr need only the 7/13/19 Latin accents above (small); ja needs its
   ~138 KB font (already made).
4. **Memory.** Only the chosen language is in heap at a time (figures
   above), so one language costs ~59–73 KB; this does not change
   `RAM_MARGIN`. Loading more than one at once is not proposed.
5. **The SD maker / release / setup tools** would add the `\SHACKBOX\LANG`
   files and fonts to a card, and `docs/LANGUAGES.md` would list the
   shipped languages.
6. **Native-speaker review** before any of these is called finished.

## How it was made

A helper (in a scratch dir, not committed) reads beta.4's `en.txt`,
follows its section-comment order, and emits one `KEY=text` line per
translated key, reusing the earlier branch's translations by key (since no
English text changed) and adding the 18 new keys from a small table. The
stay-English categories are simply left out. The helper and its table are
not part of the repo.
