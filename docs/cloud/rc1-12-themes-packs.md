# RC1 job 12 — Themes and packs

Branch `cloud/rc1-12-themes-packs`, from `cloud/b4-rc-next`. PC-tested only
(the cloud cannot do the ARM build or the simulator run). Nothing here
transmits: it is all display and card reading, receive side.

## What the job asked

> **12 Themes and packs.** The theme editor and loading fonts and icons
> from a card pack, a damaged pack never stopping the start.

The **theme editor** and the colour-theme card side were already built
(SET > Display > Theme > EDIT, `app/theme_card.c`, `ui/theme.c`,
`docs/THEMES.md`; the web editor in `web/theme-editor*`). This job built
the part that was missing: **loading fonts and icons from a card pack**,
with the never-stop-the-start guarantee. `docs/SD_LAYOUT.md` had the pack
manifest parser (`fs/pack.c`) but said "Phase 1 has the parser only:
nothing loads a pack yet."

## What is built

1. **The pack gate — `fs/pack_card.c` / `.h`.** One place every pack kind
   goes through. `pack_card_read(dir, want, &pack, why, why_n)` reads a
   folder's `PACK.TXT` into a small heap block (`PACK_MAX` = 2 KB, whole
   sectors, freed again), checks it for the kind wanted with the existing
   `pack_use`, and returns `PACK_CARD_USE` (and the manifest) or a reason
   the built-in default is kept: no file, no card, wrong kind, a bad
   manifest, too big, no heap, a card error. It never allocates on the
   stack and never fails in a way that stops the caller. This is the one
   rule for "a damaged pack never stops the start."

2. **New folders — `\SHACKBOX\FONTS` and `\SHACKBOX\ICONS`.** Added as
   `SDP_FONTS` and `SDP_ICONS` in `fs/sd_paths.{h,c}`, made at every start
   like the other folders, and added to `tools/card_folders.txt` and
   `tools/shackbox_setup.py` (so a card made by the setup tool and by the
   radio match; `test_sd_layout` and `test_shackbox_setup.py` check this).

3. **The UI font pack — real, loaded.** `app/card_packs.c`, run once at
   start by the remote task (after `lang_card_load`). A whole
   `\SHACKBOX\FONTS\PACK.TXT` (`KIND=fonts`) with a `UI.FNT` (the SBXFONT1
   file `ui/lang_font.h`, made by `tools/lang_font.py`) is loaded through
   the proven `lfont_*` machinery and made the built-in text fonts'
   **fallback**: the pack only adds glyph coverage, the built-in Latin
   faces stay primary. It stands back when a translation already attached
   its own font (new `lfont_attached()` in `ui/lang_font.c`), and it can be
   turned off with the UI-font setting byte (`pad_j12[1]`). A missing/bad
   `PACK.TXT`, a missing/broken `UI.FNT`, no heap: built-in fonts, one W
   line, start continues.

4. **Icon packs — found, listed, logged (not yet drawn).** `card_packs.c`
   scans `\SHACKBOX\ICONS`'s subfolders, validates each one's `PACK.TXT`
   (`KIND=icons`) through the gate, and lists the valid ones
   (`card_packs_icons_found`, `card_packs_icon_name`) with a log line; bad
   ones are skipped and logged. See "Not done" for why the icons are not
   drawn from the pack yet.

5. **Wiring.** `app/main.c` calls `card_packs_start(&s, fonts_dir,
   icons_dir)` where the language font and the theme start already run
   (`sdp_new_dir(SDP_FONTS/ICONS, ...)`). `fs/pack_card.c` and
   `app/card_packs.c` added to `APP_SRC` (not `FS`: BOOT links `FS` and has
   no FreeRTOS heap) and to the simulator's source list (`sim/sim.mk`).

### Settings (job 12's four bytes, `pad_j12`, 1016..1019)

- `pad_j12[0]` — icon pack choice. 0 = built-in icons, the only value this
  release (the renderer is the next step). Reserved.
- `pad_j12[1]` — UI font pack. 0 = use a valid `\SHACKBOX\FONTS` pack if
  present (safe: a fallback only adds coverage); 1 = built-in fonts only.
- `pad_j12[2..3]` — free.

0 everywhere is the safe default. Documented in `firmware/src/rtos/settings.h`
and `firmware/docs/SETTINGS_MAP.md`.

## Tests (host, counts)

Run with the firmware host harness (`make test`, or each built directly):

- `test_pack_card` — **50 checks, 0 failed** (ASan+UBSan). The gate on a
  FAT16 image: a good fonts/icons manifest used; wrong kind, a key missing,
  an empty file, an unknown KIND, one byte over `PACK_MAX`, no `PACK.TXT`
  and the card gone all keep the default; the heap is balanced after every
  call.
- `test_card_packs` — **39 checks, 0 failed** (ASan+UBSan, with the real
  `lfont` + LVGL glyph machinery). A valid FONTS pack + good `UI.FNT`
  attaches the fallback; `pad_j12[1]` off and a language font already
  attached both leave it alone; a missing `UI.FNT`, a broken `UI.FNT` and a
  bad `PACK.TXT` keep the built-in fonts; ICONS subfolders are listed, bad
  ones skipped; no FONTS/ICONS folder is a clean no-op.
- Unchanged and still green after the changes: `pack` (20229), `theme_card`
  (198), `themes` (42579), `sd_layout` (10012), `lang_font` (110),
  `lang_card` (163), `settings` (24050).
- Tools: `test_sd_paths.py` (257), `test_shackbox_setup.py` (206),
  `test_settings_bytes.py` (300) — all 0 failed.

`fs/pack_card.c` and `app/card_packs.c` also compile clean with the real
FreeRTOS headers and `-fno-builtin` (`gcc -fsyntax-only`).

## Not done / for the merge (laptop + radio)

- **ARM build and the simulator**: not run here. The laptop builds APP.BIN
  and BOOT.BIN and runs the screen self-test. Check RAM/stack: `card_packs`
  borrows one 2 KB card buffer and keeps the font pack's faces (a few KB,
  like a language font); it uses a static `struct lfont_file` (~100 bytes)
  and a static `struct scan` (~110 bytes) off the task stack.
- **Radio check**: a FONTS pack on a card (PACK.TXT + UI.FNT) shows its
  extra glyphs, with the built-in Latin unchanged; a damaged PACK.TXT or a
  broken UI.FNT starts normally on the built-in fonts with a W line; an
  ICONS pack is listed in the log. New-card cold start still makes both new
  folders.
- **Icon drawing is the next step, on purpose.** The radio's icons are
  drawn shapes in code (`draw_icon`), not image files, so drawing a pack's
  icons needs an image path and per-icon dispatch and a review — too big
  for a cloud session and against RC1's "keep stacks and RAM small, no
  large buffers". This release **recognises and lists** the icon packs and
  reserves `pad_j12[0]`; the renderer and a SET > Display > Icons row are
  the follow-up (build them together so a chosen pack actually shows).
- **No SET row added** this release (no on-screen words, so `lang.py` is
  untouched): the font pack is used automatically when a valid one is
  present, and the icon packs have no visible effect yet, so a user-facing
  row would be misleading until the renderer lands. A UI-font SET row (and
  the icons row) can be added with the renderer.

## Notes on the rules

- Only `pad_j12` is touched. 0 is the safe default; a damaged value is
  harmless (the gate rejects a bad pack).
- No GPL/LGPL/AGPL source read or copied. No Icom or Yaesu artwork: icon
  packs are the operator's own drawings. The font loader reuses ShackBox's
  own `lfont_*` and the SBXFONT1 format.
- No service on the internet; nothing transmits; no secrets.
- No real call signs: tests use made-up Q-prefix calls and small numbers.
- Commits as `local <local@localhost>`.
