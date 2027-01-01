# The screen in other languages

Every word the pages show comes from one table: English is built in, and a
translation file on the SD card can replace any part of it. The built-in
fonts have printable ASCII and a few signs; a translation that needs other
letters brings its own font file, made from it on a PC
([Fonts](#fonts)). The first translation is Japanese
([Japanese](#japanese)).

## The file

`\IC-705\LANG.TXT` on the card is read once, at start, when SET >
Display > Language chooses it (settings byte 933, `LANG_SAVED_CARD`;
`app/lang_card.h`). English is the default, also for every settings file
from before the row; with English chosen the file is only looked for, so
the row can say "no LANG.TXT" (and stay English) when it is missing. A
choice is used from the next start. The card can hold one language at a
time. This place is temporary: its name is set in one spot,
`src/fs/sd_paths.h`, with the card's other names (`docs/SD_LAYOUT.md`). It
is meant to become `\SHACKBOX\LANG\<code>.TXT`.

The file is UTF-8 text with one `KEY=text` entry per line:

```
# Japanese (comments start with #)
LANG_NAME=日本語
MENU_TILE_SET=設定
MENU_NOT_YET=%s: 未対応
```

- **Keys:** `A`–`Z`, `0`–`9` and `_`, at most 40 characters. They are the
  keys in `src/ui/lang/en.txt`.
- **Text:** everything after the `=`, spaces included.
  - `\n` is a new line and `\\` is a backslash. No other escapes are
    allowed, and no control characters.
- **Format codes** (`%d`, `%s`, `%lu`, ...): keep the same ones in the same
  order. Flags and widths may change: `%5d` for `%d` is fine.
- **Empty text:** `KEY=` shows the English.
- **Line ends and size:** CR LF or LF, and an optional byte-order mark. A
  line may be at most 480 bytes, and the whole file at most 256 KB.
- **Room:** a translation may have up to 144 KB of text (`LANG_ARENA`
  in `src/ui/lang.h`, each string's bytes plus one; a cap, not memory taken). The English is about
  18 KB key by key, and Japanese runs about 1.3 to 1.8 times that.
- **Memory:** with no file, none. With one, the radio reads it twice:
  first to count what it needs, then into heap memory of just that size,
  which it keeps. That is 4 bytes a string for the table, plus the
  translated text (`LANG_MEM` in `lang.h`; the log's I line gives the
  figure). About 3 KB more is borrowed while it reads, then given back.
  No room in the heap: English, and a W line. The table has a slot only
  for the strings this build can show, so it stays small though the one
  file holds every card app's words: ShackBox's own program keeps the base
  table (`STR_N_BASE` strings, `lang_str_n` in `str_en_base.c`), a card app
  the whole one (`STR_N`, in `str_en.c`); the apps' words sort last so the
  base ids are a block at the front. `tools/lang.py gen` prints how close
  the base table is to its limit (`LANG_BASE_TABLE_MAX`, checked at build time
  in `lang.c` and by `test_lang_card`), so a new app's words see it coming.

## How to translate

```
python3 tools/lang.py en LANG.TXT      # every key with its English: the start
# ... change the text after each =, keep the keys ...
python3 tools/lang.py check LANG.TXT   # what the radio will take, line by line
```

`check` applies the radio's rules. It lists every line the radio would
skip and why: an unknown key, a duplicate, different format codes, bad
UTF-8, a line too long, or no room left. It also lists the keys still in
English, and says whether the radio would use the file at all. If it uses
letters the built-in fonts lack, make its font (below). Copy the file to
`\IC-705\LANG.TXT`, the font to `\IC-705\LANG.FNT`, pick it in SET >
Display > Language, and restart the radio.

```
python3 tools/lang_font.py FONT.otf LANG.TXT LANG.FNT   # the font it needs
```

## What happens when something is wrong

The radio never stops over a bad file. Whatever it cannot use shows in
English, and the log says why in one line (the console's `log`, tag
`lang`).

| The file | Shown | Log |
|---|---|---|
| none | English | nothing |
| good | the translation; English for keys it leaves out | `I lang LANG.TXT: <LANG_NAME>, N strings in B bytes` |
| some bad lines | the good lines; English for the bad ones | `W lang ... N strings in B bytes; M lines skipped (English for them), the first: line L: why` |
| a NUL byte, not text, empty, over 256 KB, more bad lines than good, no good line, no room in the heap, or a card error | English, all of it | `W lang LANG.TXT: not used, English shown: why` |
| good, with letters the built-in fonts lack, and its `LANG.FNT` | the translation | `I lang LANG.FNT: 3 sizes, 12 to 16 px, B bytes`, then the line above |
| the same, but `LANG.FNT` missing, over 512 KB, cut short, not a font, a bad glyph, no room in the heap, or a card error | English, all of it; nothing kept | `W lang LANG.TXT: its letters need LANG.FNT: why: not used, English shown` |

A line is bad if:

- its key is unknown or too long;
- it repeats a key (the first one is kept);
- it is not UTF-8, or it has a control character or an unknown escape;
- its format codes differ from the English;
- it is too long, or the 40 KB of text is full.

The translation is loaded before `LAYOUT.JSN`. If one is taken and there
is no layout file, the main screen is built again. Other pages are built
when they open, so they use it as well.

## For developers

- Add a string to `src/ui/lang/en.txt` (`PREFIX_KEY=English`) and run
  `python3 tools/lang.py gen`. This rewrites `src/ui/str_id.h` and
  `src/ui/str_en.c`; commit both.
- In code, write `tr(STR_PREFIX_KEY)`. gcc checks a `tr()` used as a printf
  format against the English text, just as it checks a literal.
- In a `static const` table, keep `uint16_t` ids (`STR_...`, with `0` for
  a gap) and show them with `tr_id()`.
- Only the gui task calls `tr()`. The English stays in the program; it is
  not copied into RAM.
- **Tests:**
  - `make -C src test` runs `tests/test_lang.c` (the table, fallback,
    format codes, UTF-8, the reader, a full arena, and a fuzz of 3000
    random or spoilt files fed whole and in pieces, each counted and then
    read into memory of exactly the size counted),
    `tests/test_lang_card.c` (the card: no file takes no memory, a file
    one block of its size, and no memory or a card error gives English
    with nothing kept; a translation that needs a font is used only with
    a good `LANG.FNT`, and a missing, bad, cut-short or too-big font, no
    room for it or a card error gives English with nothing kept),
    `tests/test_lang_font.c` (the font file: good, fed in pieces of any
    size; cut at every length; a wrong magic; too big; bad glyph entries;
    characters in no font; which face each built-in font gets; a fuzz of
    3000 spoilt files, each face in memory of exactly its size, looked up
    with LVGL's own code), `tools/test_lang.py` and
    `tools/test_lang_font.py` (the subset has exactly the characters the
    translation uses; the built-in set matches the fonts; `ja.txt` is
    taken whole). It also checks that `str_id.h` and `str_en.c` are
    current.
  - `sim/lang/` holds a test translation, in a made-up ASCII language with
    two bad lines:

    ```
    src/build/sim/shackbox-sim -l -c sim/lang/card -o OUT sim/lang/lang.txt
    ```

    Its words show on the main screen, the MODE popup, MENU and MENU's
    RADIO folder.

**Left in English on purpose:**

- mode and band names (USB, FT8, 40M);
- units and figures (MHz, dB, km, °);
- meter symbols (Po, SWR, ALC);
- the arrows and the keyboards' letters;
- the console and log text;
- the layout file's names, and what the layout loader reports.

**Not yet moved into the table:** messages from code outside the pages.
These are PICTURE's capture notes (`pic.c`), POTA's card notes
(`pota_card.c`: what was written, or why not), instant replay's notes
(`replay.c`), the region report
(`radio_region.c`), the debug screen (`main.c`) and `HEAP_NO_ROOM`.

## Fonts

The pages use their own fonts (`src/ui/fonts/`, made by `tools/mkfont.py`
from Atkinson Hyperlegible, SIL OFL), as 4-bit bitmaps:

- **Faces and sizes:** semi 10/12/14, bold 16/18/28, plus the frequency
  digits at 36 and 60. semi 14, semi 12 and bold 16 do most of the work.
- **Characters:** printable ASCII plus `° ± · ← → ▲ ▼ ◀ ▶`, about 104
  glyphs each (`lang_builtin()` in `src/ui/lang.c`; a test checks the
  list against the fonts).

Text is UTF-8 throughout (`LV_TXT_ENC` UTF-8). A translation whose strings
have any other character needs **its own font**, `\IC-705\LANG.FNT` beside
`LANG.TXT` (its name in `src/fs/sd_paths.h`, `LANG_FONT_NAME`):

- **What it holds:** only the characters the translation uses that the
  built-in fonts lack, at 1 to 4 sizes (12, 14 and 16 px by default),
  4 bits a pixel (or 2). `tools/lang_font.py` makes it from the
  translation and an OFL font; the format is in `src/ui/lang_font.h`.
- **How it is used:** each of the six text fonts gets the file's face with
  the largest size not above its own as its LVGL fallback (10, 12 and
  14 px use 12 and 14; 16, 18 and 28 use 16). Latin letters, digits and
  signs keep coming from the built-in fonts; only the rest comes from the
  file.
- **When:** at start, after the translation has been counted and before it
  is used, so its words never show as gaps. Only when the translation
  needs it: an English card, or a translation in ASCII, reads no font and
  takes no memory for one.
- **Memory:** heap memory, a block a size, of just the file's bytes plus
  about 90 bytes a size, kept for good. The log's I line gives the figure.
  About 2 KB more is borrowed while it reads.
- **A bad font:** missing, over 512 KB, cut short, not one of ours, a
  glyph outside its bitmap or a box too big, characters out of order, no
  room in the heap, or a card error: the translation is not used either,
  English is shown, nothing is kept, and one W line says why. Every glyph
  entry is checked before LVGL sees it.

```
python3 tools/lang_font.py FONT.otf LANG.TXT LANG.FNT [--sizes 12,14,16] [--bpp 4]
python3 tools/lang_font.py --chars LANG.TXT     # the characters it would take
```

The tool names any character the font has not (a gap on the radio), and
says what each built-in size falls back to and the heap the file takes.

Why a file on the card and not a built-in font: `APP.BIN` is loaded whole
into RAM, so a built-in font costs RAM for everyone, and all of JIS level
1 plus kana (about 3150 glyphs) is about 335 KB at 14 px **per size**.
A subset for one translation is a few hundred glyphs.

Limits:

- Labels sized for English (keys, tiles, columns) may be too narrow for
  other text; a translation should be checked in the simulator.
- Vertical text and right-to-left scripts are not handled.
- LVGL's own default font (Montserrat 14, used only by the debug screen)
  gets no fallback.

## Japanese

`src/ui/lang/ja.txt` has every key in Japanese. **It is machine-drafted**
and needs a native speaker's review before a release calls it finished.
Mode names, units, meter symbols and the ham terms Japanese operators use
as they are (FT8, SWR, CW, SSB, VFO, CI-V) stay in English letters, as on
Icom's own Japanese screens. Strings were kept short for the 480 x 272
screen and checked in the simulator.

| | |
|---|---|
| strings | 1408 of 1408, 29 KB of the 40 KB of text room; 32 KB of heap |
| characters beyond the built-in fonts | 455 (kanji, kana and 、。 and the like) |
| `LANG.FNT` from Noto Sans JP Medium, 12/14/16 px, 4 bpp | 138 KB on the card, 138 KB of heap |
| the same at `--bpp 2`, or at two sizes | about 76 KB, or about 93 KB |

To use it:

```
cp src/ui/lang/ja.txt CARD/IC-705/LANG.TXT
python3 tools/lang_font.py NotoSansJP-Medium.otf src/ui/lang/ja.txt CARD/IC-705/LANG.FNT
```

Noto Sans JP (SIL OFL 1.1) is not in the repository; where it comes from
and how a release would ship the made font: `docs/PROVENANCE.md`.
`sim/scripts/lang_ja.txt` makes these screenshots in the simulator:

![The main screen in Japanese](images/ja-main.png)
![MENU in Japanese](images/ja-menu.png)
![SET in Japanese](images/ja-set.png)
![FT8 in Japanese](images/ja-ft8.png)

Still in English on these screens: text from code outside the pages (the
FT8 page's "TX locked (bench check first)" comes from `ft8_tx.c`), and
what is never translated (above).

**Not yet:** a choice of language in SET. The card holds one translation,
`LANG.TXT`, and taking it away gives English.

## Texts of the card apps

`src/ui/lang/apps.txt` lists the key prefixes that belong to card apps
(`NAVTEX_ NAVTEX`). `tools/lang.py gen` sorts those keys after the base
ones, so the base ids are a block at the front (`0 .. STR_N_BASE-1`) and
the apps' are after it (`STR_N_BASE .. STR_N-1`), and it leaves the apps'
texts out of ShackBox's own table (`src/ui/lang/str_en_base.c`). ShackBox's
own program links that base table and keeps a loaded translation of only
`STR_N_BASE` slots (`lang_str_n`); a card app links the whole table
(`src/ui/str_en.c`, `lang_str_n = STR_N`). A translation file on the card
is one file for both: ShackBox reads the apps' lines but shows English for
them (their English is empty in the base table, so they are passed over,
not counted as bad), and a card app shows them translated. This keeps
ShackBox's loaded table small although every app's words are in the one
file — the point of the limits `lang.c` (`LANG_BASE_TABLE_MAX`) and
`test_lang_card` guard.
`tools/test_lang.py` fails if ShackBox's own sources use a text that only
an app has, and checks that every app key really sorts past `STR_N_BASE`.
`en.txt` and `apps.txt` stay append-only; `gen` does the sorting, so a new
key falls into place without anyone reordering the file.
