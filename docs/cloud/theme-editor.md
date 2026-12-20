# cloud/theme-editor: browser theme editor (colours, layout, pack)

Built by a cloud session on 2026-12-20 with no radio. PC-tested only. Not
merged into master; the local session reviews and merges it, and moves it
into site/ (below). Items: "UI/theme editor" and "Wires-X-style look as a
selectable theme" (CLAUDE.md Ideas list, 2026-12-16). There is no
docs/IDEAS.md; the Ideas list in CLAUDE.md was used.

## What the firmware already has (read, not changed)

The brief asked for a validator with the firmware's rules: every widget on
screen, a way back to MAIN, size and length limits. Reading firmware/ found
three card formats, and the firmware checks less than that:

- **Colours**: `\SHACKBOX\THEMES\NAME.THM` (firmware/docs/THEMES.md,
  ui/theme_set.c, app/theme_card.c). 49 colour roles, waterfall, tile
  style. A bad line is skipped; a theme whose text or transmit red fails
  4.5 : 1 is mended to Classic's.
- **Main-screen layout**: `\SHACKBOX\CONFIG\LAYOUT.JSN` (ui/layout/README.md,
  ui/layout.c, lib/json.c). JSONC widgets with fixed lists of types, fonts,
  looks, binds and taps. A mistake makes the radio keep the layout it has
  and show the reason ("line 38: unknown type ...").
- **Pack manifest**: `PACK.TXT` (firmware/docs/SD_LAYOUT.md, fs/pack.c).
  Five keys, KIND `themes` among others. The parser exists; nothing loads
  packs yet.

The firmware checks no positions and no required controls. It covers the
main screen only (popups are still laid out in C), and the radio's own
MENU/EXIT keys always lead back. So the editor reports two kinds of
finding:

1. **The firmware's checks, ported line for line.** Same answers, same
   messages. The editor will not save what the radio would refuse or
   mend.
2. **The editor's rules, not in the firmware yet**, listed apart:
   - every widget inside 480 x 272, in both scope sizes, including through
     its panel (an error when the size is known, a warning when the width
     is an estimate);
   - a frequency shown (a `freq` widget or a label bound to `freq_text`);
   - a way to change the mode (`"tap": "mode"` on a widget or soft key):
     the IC-705 has no MODE key, so this is the main screen's "required
     control";
   - the scope's id must be `scope`;
   - warnings for ids over 15 bytes, soft key names over 11 bytes, more
     than 16 ids, and touch targets under 20 x 14.

"A way back to MAIN" has nothing to check while layouts cover only the
main screen. It belongs with the first layout for another screen.

## What was built

- `web/theme.js`: the .THM reader, writer and contrast rules. A port of
  ui_thm_parse, ui_thm_write, ui_theme_check, ui_contrast (the firmware's
  integer table), theme_name_ok, and the four built-in themes. It works
  on bytes, as the firmware does (4096-byte file, 96-byte lines). It
  returns the radio's mended theme and also the file's own colours
  (`raw`), so the user can fix them.
- `web/layout.js`: json.c (comments, trailing commas, 768-node pool,
  depth 32, line/column/message) and layout.c's checks in the same order.
  radio_ui.c's bind and tap lists. Where each widget lands, using the
  firmware's sizes (status bar 480x22, S-meter 124x74, bar meter 160 or w
  by 40 or 22, scope 480 by h from y or expd_y, soft keys 30 high, one
  slot each). Text widths and the frequency digits are estimates. Also
  the editor's rules and a JSONC writer.
- `web/pack.js`: fs/pack.c's PACK.TXT reader (keys, limits, UTF-8 rules,
  error codes), and the editor's manifest. The manifest has the five keys
  plus THEME, LAYOUT and ICONS, which today's firmware skips as keys a
  later version knows. It is never written if the firmware would refuse
  it.
- `web/theme-editor.html`, `.js`, `.css`, `theme-editor-default.js`: the
  page.
  - **Preview**: a 480x272 canvas, zoom 1-3x. Our own drawing of each
    widget in the theme's colours: gradient background, tiles raised or
    flat with the theme's corner radius, chips in each look, labels, the
    frequency digits with dimmed leading zeros and amber Hz, S-meter,
    bar meter, status bar, a scope and waterfall in the theme's palette,
    soft keys. Toggles for Transmitting (TX tag, transmit figures panel,
    soft keys off), Scope enlarged (EXPD panels and scope geometry) and
    widget outlines.
  - **Colours**: start from Classic, Night, High contrast or Phosphor, or
    open a .THM. Every role has a picker and a hex box. Waterfall, tile
    corners, tile shape and list style (the radio's own editor cannot
    change these three yet). Live contrast: the lowest text and transmit
    ratios, the transmit/text distance, each failing pair, and the role
    rows marked. Saving is refused while the radio would mend the theme.
  - **Layout**: the built-in layout (the page's copy of
    firmware/src/ui/layout/main.jsonc) or an opened LAYOUT.JSN. Pick a
    widget on the canvas or in the list; drag to move, drag the corner
    square to resize, arrow keys to nudge (Shift: 8 px), Delete. Add a
    label, chip, panel, S-meter or bar meter. Properties come only from
    the firmware's lists (align, font, look, colour names, bind, tap).
  - **Pack**: name, version, author, licence, whether it names the .THM
    and LAYOUT.JSN, and two status-bar icon sets drawn here ("line",
    "solid": no maker's icons, names or logos). Previewed in the status
    bar. The radio draws its own icons for now.
  - **Check and save**: the firmware's verdict and the editor's rules for
    each file, then downloads: NAME.THM, LAYOUT.JSN, PACK.TXT, each with
    where to put it on the card. Undo and redo (Ctrl+Z, Ctrl+Shift+Z).
  - **Offline**: everything works from file://. Files come in through
    file inputs and leave as downloads. CSP `connect-src 'none'`. No
    fetch, storage or cookies (the tests check both).
- Tests and fixtures:
  - `web/test/theme.test.js`, `theme_corpus.js`, `theme_golden.txt`;
  - `web/test/ref/thm_ref.c` and `make_golden.sh`;
  - `web/test/fixtures/` (SUNSET.THM, TILES.THM and MAIN.JSONC, copied
    unchanged, LF, pinned in .gitattributes);
  - `web/test/theme-editor.test.js`, `theme-editor.browser.js`;
  - docs/PROVENANCE.md rows.
- No JavaScript library, no GPL code, no outside art. Only firmware/ was
  read; firmware/, site/ and CLAUDE.md are unchanged.

## Tests that ran (Windows host, node 24.13, WSL gcc 15.2, Chrome)

- `node web/test/theme.test.js`: **4351 checks ok**.
  - 4163 inputs read the same as the firmware's own C readers read them:
    1915 .THM texts (1044 refused), 1692 JSONC texts (1482 refused), 556
    PACK.TXT texts (523 refused).
  - Compared per input: every count, the first bad line, the mending,
    every colour (hashed), and the JSON tree or error line, column and
    message.
  - The four built-in themes are written byte for byte as the radio's
    SAVE writes them, and the integer contrast matches on 20000 pairs.
  - The golden answers come from `web/test/ref/thm_ref.c`: the firmware's
    theme_set.c, json.c and pack.c, built with gcc in WSL using the
    firmware host tests' flags.
  - The inputs are the fixtures of test_themes.c, test_theme_card.c,
    test_json.c and test_pack.c, the card examples (LF and CRLF), edge
    cases, files cut short at many lengths, random bytes and random
    changes.
  - The firmware tests' own expectations are also restated by hand, so a
    wrong golden file cannot hide a bug.
  - layout.c's refusals are checked (30 bad layouts, exact messages),
    plus the editor's rules and the built-in layout's boxes.
- Mutation check: 22 hand-made mutants of the three ports. 21 were killed,
  7 of them only after new edge cases were added; one is equivalent (the `c == v1` term in theme_set.c's comment check
  cannot be reached). The first round's survivors led to the edge records
  now in the corpus: lines of 96 and 97 bytes, tx 95 and 96 apart,
  `\u007f`, a panel's border and bg_top colours, `"align": ""`, and a
  file holding only a byte-order mark.
- `node web/test/theme-editor.test.js`: **189 checks ok**.
  - The page's copy of the built-in layout equals firmware main.jsonc.
  - Every id the script uses is on the page, and the page loads only
    local files.
  - Colour resolution follows layout.c.
  - Hit-testing, moving, resizing, adding and deleting widgets each read
    back through the firmware's checks.
  - Each built-in theme is drawn in four preview states on a stand-in
    canvas, every rectangle inside 480x272, with the TX tag only while
    transmitting.
- `node web/test/theme-editor.browser.js`: **29 checks ok** in headless
  Chrome, driven over the DevTools protocol (no packages).
  - Mouse: the MODE chip picked at 3,24, dragged to 13,28 and resized to
    90x30; undo twice; Shift+Right nudges 8 px.
  - Colours: text #202020 brings the contrast warning and disables
    saving.
  - SUNSET.THM opened through the file input: the bad line at 34 and the
    radio's tx mending are reported; tx is mended in the page, then
    saved.
  - LAYOUT.JSN: a bad one is refused with the radio's own sentence; the
    built-in one is opened and saved.
  - The pack is saved.
  - All three downloads are read back by the ported rules: the theme
    whole with nothing to mend, the layout the same as main.jsonc, the
    manifest a theme pack.
  - No network requests and no script errors.
  - Ran 6 times in a row clean after two fixes to the test itself (open
    the page at browser start; a readiness probe that cannot throw). One
    earlier run failed at the downloads check before its wait was
    lengthened. Its output was not captured; I believe it was a download
    still in progress, but I did not confirm that.
- Not mine: `node web/test/webptt.test.js` fails on this Windows checkout
  (equal-looking hex strings compared unequal; the hamclock-web doc notes
  the same). `hamclock.test.js` and `o7map.test.js` pass.

## Found on the way (for the laptop session)

- **firmware/sim/card/IC-705/SUNSET.THM, the example card theme, fails
  the transmit contrast rule.** tx #FF3040 on its panel_top #2A1840 is
  4.41 : 1, under 4.5. So the radio mends its red to Classic's and shows
  "Low contrast: Classic TX". THEMES.md presents it as showing only a bad
  line and an unknown role. Both the C reader and the port agree. A fix
  in firmware/ (not done here): a brighter tx such as #FF5060 passes
  (the browser test does exactly that), or a lighter panel_top.
- layout/README.md lists the font `semi_10`, but layout.c has no
  `semi_10`, so a layout using it is refused ("unknown font"). The editor
  follows layout.c.
- layout.c builds a panel's colours as arguments of one call, so the
  order of the bg_top and border checks is up to the compiler. When both
  are wrong, which message the radio shows can differ from the editor's
  (the editor takes bg_top first). A file with one mistake is not
  affected.

## Moving it into site/ later (laptop session)

The page is plain files with no build step, so the move is a copy:

1. Copy `web/theme.js`, `layout.js`, `pack.js`, `theme-editor-default.js`,
   `theme-editor.js`, `theme-editor.css` and `theme-editor.html` to a new
   `site/theme-editor/` (or `site/tools/theme/`). Keep the five scripts in
   the html's order. Nothing else is needed: no fetch, no server.
2. Add a link from the site's navigation and the manual (MANUAL or
   THEMES), saying where each saved file goes on the card.
3. CSP: the page's meta tag forbids connections, form posts, frames and
   objects (`connect-src 'none'` and so on). It does not restrict
   script-src, because Chrome does not count file:// scripts as 'self'.
   Served over https from site/, a header can add `script-src 'self';
   style-src 'self'`: the page has no inline scripts or styles.
4. Keep the tests pointing at `web/` (or move them with the files and
   change the `require` paths). Then add `node web/test/theme.test.js`
   and `node web/test/theme-editor.test.js` to whatever CI runs the web
   tests. The browser test needs Chrome or Edge (CHROME=path).
5. When the firmware's readers change (theme_set.c, json.c, pack.c, or
   radio_ui.c's bind and tap lists), run `sh web/test/ref/make_golden.sh`
   in WSL (with `CORPUS=` for a WSL without node). For main.jsonc, run
   `node web/test/theme-editor.test.js --write-default` and re-copy
   `web/test/fixtures/MAIN.JSONC`. The tests fail until this is done.
6. Workbench: the "UI/theme editor" item can go to In progress. It is not
   Added until a theme and layout made with it have run on a radio.

## Not done

- **Nothing ran on a radio or in the firmware simulator.** The preview is
  this page's drawing, close but not pixel-exact. Real fonts (Atkinson
  Hyperlegible, Saira) are not bundled, so text widths are estimates, and
  the frequency widget's width (262 px) is a guess from its 60 px digits.
  The next check is to take a saved LAYOUT.JSN and .THM into
  `firmware/sim` and compare screenshots.
- Wires-X-style look: no new "room look" theme file was made. TILES.THM
  (firmware) already is one, and the editor opens, edits and saves it
  with its flat tiles and tile lists. A layout for the digital/room
  screens cannot be made because those screens are not layout files yet.
- Screens other than the main one, popups, the menu pages: not
  layout-driven in the firmware, so not editable here.
- Icon packs: the firmware has no icon loader. The two icon sets are
  preview only, recorded as ICONS= in the manifest. No icon files are
  written.
- Fonts per widget come from the firmware's six; no font files.
- No pack loader (firmware): PACK.TXT is written so today's parser
  accepts it as a theme pack. Where a pack folder lives on the card
  (`\SHACKBOX\THEMES\<NAME>\`?) is still to be decided. Until then:
  NAME.THM goes in `\SHACKBOX\THEMES\` and LAYOUT.JSN in
  `\SHACKBOX\CONFIG\`.
- Upload over the Wi-Fi page: not built (the editor saves downloads
  only).
- Saving a layout drops its comments (the tree is written out again). The
  page says so when a file is opened.
- Other screen sizes (portability): the editor is fixed at 480x272 like
  the firmware's layout code.
