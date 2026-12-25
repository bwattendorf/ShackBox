# cloud/lang-de-es-fr: German, Spanish and French screen translations

New files, machine-drafted, on branch `cloud/lang-de-es-fr` (from
`origin/b3-int`):

- `firmware/src/ui/lang/de.txt` — Deutsch
- `firmware/src/ui/lang/es.txt` — Español
- `firmware/src/ui/lang/fr.txt` — Français

Each is marked **MACHINE-DRAFTED** in its header (written from
`en.txt`, not by a native speaker; needs a native-speaker review before
a release calls it finished), exactly like `ja.txt`. `en.txt` and
`ja.txt` were not touched.

Same model as `ja.txt`: mode names, units, meter symbols, ham terms
operators use as they are (FT8, SWR, CW, SSB, VFO, CI-V, DMR, YSF, P25,
NXDN, M17, D-STAR, APRS, WSPR, RTTY, PSK, dB, MHz, kHz ...), the physical
keys SET/MENU/QUICK, and short front-panel control labels (RF GAIN, SQL,
AF GAIN, RF POWER, MIC GAIN, COMP, NB, NR, AGC, ATT, P.AMP, SPLIT, VOX,
BK-IN, NOTCH, TS, FIL) stay in English, as on Icom's own localized menus.
A key left out of a file shows the built-in English.

## Built

- A draft of every page's prose, labels, buttons, menu/SET structure and
  status messages across the whole UI.
- **Every transmit and safety warning is translated faithfully**: no
  "locked", "refused", "transmit is off", "bench check first", "never
  keys", "receive only", "not allowed", "encrypted: skipped", power-cap
  or SWR message was softened or dropped. Spot-checked: the full-power
  setup-wizard warning ("100 % (10 W) ... 70 cm still needs testing"),
  the DTMF clear-text warning ("not for locks, garage doors, alarms or
  anything that must be safe"), the airband/paging "your responsibility"
  notices, and the `SET > Function > Transmit` breadcrumbs (localized
  consistently to the translated menu-item name).
- Every `%d %s %u %lu %c %02lu %03X ...` conversion kept in the English's
  order (the firmware/tool rule); `\n` and `\\` kept.

## Tested (checks that actually ran)

- `python3 tools/lang.py check src/ui/lang/<L>.txt` for de, es, fr:
  **0 lines skipped**, the radio would use each file. Counts:

  | file | strings translated | arena used | font-subset chars | longest line |
  |---|---|---|---|---|
  | de.txt | 2089 of 2689 | 54,837 of 90,112 B | 7 | 296 B |
  | es.txt | 2089 of 2689 | 55,868 of 90,112 B | 13 | 315 B |
  | fr.txt | 2089 of 2689 | 58,386 of 90,112 B | 19 | 340 B |

  The ~600 keys shown in English are the stay-English categories above
  (units, mode/ham tokens, column-header lines, power-source configs, the
  AIS nav-status list, and bare `%`-counter/diagnostic lines).
- `python3 tools/test_lang.py` — 64 checks, 0 failed.
- `python3 tools/test_lang_font.py` — 280 checks, 0 failed.
  (These exercise `en.txt`/`ja.txt`; the new files do not affect them.)

### Letters the built-in fonts lack (need `LANG.FNT`)

`python3 tools/lang_font.py --chars src/ui/lang/<L>.txt`:

- **de (7):** `Ä Ö Ü ß ä ö ü`
- **es (13):** `¿ Á É Í Ó Ú á é í ñ ó ú ü`
- **fr (19):** `À Â Ç È É Ê Û à â ç è é ê î ô ù û Œ œ`

All are ordinary Latin accents an OFL font covers, so a small `LANG.FNT`
(far smaller than Japanese's ~455-glyph, ~138 KB file) builds with
`python3 tools/lang_font.py FONT.otf src/ui/lang/<L>.txt LANG.FNT`.

### Text too long for its key

No line is anywhere near the 480-byte `LANG_LINE_MAX` (longest 296–340 B),
so nothing is skipped for length. The on-screen risk is label width, not
byte length: a few short English labels expand under translation and may
not fit a slot sized for English — e.g. de `Speed`→`Geschwindigkeit`
(+10), `skip`→`überspringen` (+8); es `Uptime`→`Tiempo activo`,
`Any`→`Cualquiera`; fr `Uptime`→`Durée d'activité` (+10), `BYE`→`AU
REVOIR`. These need a look in the simulator (`sim/lang/`) and possibly a
shorter wording before a release; this is the same limitation
`docs/LANGUAGES.md` notes for any translation.

### Memory used (per language, with a file loaded)

`LANG_MEM` ≈ arena + 2 bytes a string (`docs/LANGUAGES.md`):

- de ≈ 59.0 KB of heap (54,837 B text + ~4.2 KB index)
- es ≈ 60.0 KB
- fr ≈ 62.6 KB

Plus the `LANG.FNT` heap once built (a few hundred Latin glyphs at 12/14/
16 px: far below Japanese's 138 KB). No file loaded → no memory, as now.

## Not done

- **Native-speaker review** (machine-drafted; the header says so).
- **Simulator / on-radio check** of layout (label widths, the main
  screen, MENU, SET), and building + loading a `LANG.FNT` on a radio.
  Nothing here was tested on the radio.
- **Full coverage.** ~78% of keys are translated; the rest are the
  intentionally-English categories above. A later pass could translate
  the remaining column-header and diagnostic-counter lines if wanted.
- No SET > Display > Language entry for de/es/fr is added here (the card
  still holds one `LANG.TXT` at a time); that is firmware work, out of
  this task's `firmware/src/ui/lang` allowance.

## Method

Drafted with a generator in a scratch directory (not committed) that
reads `en.txt`, keeps the comment grouping, and emits one `KEY=text` line
per translated key from a translation table keyed by the English text
(so a string is translated once and reused, and the stay-English
categories are simply left out). The generator and tables are not part of
the repo.
