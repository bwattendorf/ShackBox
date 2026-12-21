# Colour themes

Every screen's colours come from one theme. Four are built in, more can
be put on the card as small text files, and SET > Display has a simple
editor that writes them.

## Choosing one

SET > Display > **Theme**: `<` and `>` step through the built-in themes,
then the themes on the card. The choice is used at once: the main
screen and the page are built again in the new colours (no restart), and
it is kept in the settings (byte 387; a card theme's name in bytes
388..395). At the next start the same theme is used from the start. A
card theme that is gone or no longer a theme at start leaves Classic in
use, with a W line in the log (`theme: NAME.THM not used: Classic`); the
page still names the card theme until another is chosen.

| Theme | For |
|---|---|
| **Classic** | the look ShackBox always had (the default) |
| **Night** | dark-adapted eyes: dim reds and ambers on black, no blue or white light; transmit stays the one bright, pure red |
| **High contrast** | sunlight: white, yellow and pure colours on black, white edges, a grey waterfall |
| **Phosphor** | greens on black, as an old terminal; green waterfall |

The row sits where stock's *Display Type* (its two backgrounds) is.

Settings saved before themes read Classic (byte 387 was padding, always
saved as 0; shorter files read 0 too). A value past the list reads
Classic.

## Card themes: `\SHACKBOX\THEMES\NAME.THM`

`NAME` is 1 to 8 of `A`-`Z`, `0`-`9`, `_` and `-` (the card's 8.3
names). A file in `\IC-705` is listed too; one name in both is listed
once, the new folder's used. Up to 12 are listed.

```
# ShackBox theme: Sunset
# one role=#RRGGBB a line; roles left out keep Classic's
background=#120A1C
text=#FFE8D0
tx=#FF3040
waterfall=amber
```

- One `role=#RRGGBB` a line; `waterfall=` takes `blue`, `amber`, `green`
  or `grey`. Names in any case, spaces around names and values dropped, a
  `# comment` after a value allowed, CR LF or LF, a UTF-8 byte order mark
  skipped, blank and `#` lines skipped.
- Roles not in the file keep Classic's.
- Unknown names are skipped (a later version may add roles).
- Anything else is a **bad line**: counted, and the first one's line
  number shown on the screen ("2 bad lines, first: line 7") and in the
  log; the rest of the file is used.
- Not used at all (the theme stays as it was; at start, Classic): an
  empty file, one bigger than 4096 bytes, one with a NUL byte (binary),
  one with no role in it. A line may be up to 96 bytes.
- The reader never reads past the file and allocates nothing; the file's
  text is in the heap only while it is read. It is fuzzed in the host
  tests (cut at every length, random bytes, random changes to a good
  file) under the address and undefined-behaviour checks.

`sim/card/IC-705/SUNSET.THM` is an example (with one bad line and one
unknown role, to show both); `TILES.THM` is another, with a tile style
(below). Both pass the contrast rules below as written: a card theme that
fails them is mended on the radio, not refused (the failing roles take
Classic's, and the screen says "Low contrast"), so an example must pass
or it would not look as written. SUNSET's `tx` is `#FF5060` (5.0 : 1 on
its `panel_top`); the `#FF3040` it had was 4.41 : 1 there and was
silently replaced by Classic's red. `test_theme_card` reads both files
and checks that nothing is mended.

### Roles

| Role | Classic | What |
|---|---|---|
| `background`, `background_top` | `#06090E`, `#101620` | the screen, bottom and top of its gradient |
| `panel`, `panel_top` | `#111721`, `#1B2230` | panels |
| `key`, `key_top` | `#161E2A`, `#222C3C` | flat keys and tiles |
| `edge`, `edge_off` | `#2C3A4C`, `#1E2632` | borders; of things that are off |
| `text` | `#ECF0F5` | text |
| `text_dim` | `#788494` | labels, secondary text |
| `text_off` | `#404A5A` | off, unavailable |
| `accent` | `#40CEEC` | on, selected |
| `adjust` | `#FFB840` | being adjusted; the Hz digits |
| `good` | `#60DC8C` | band and mode; good |
| `tx` | `#F45048` | **transmit**, over S9, the tuning marker, limits |
| `data` | `#9678FF` | data segments and spots |
| `select`, `unselect` | `#0E6A80`, `#1C2533` | a row picked, a choice that is on; one that is not |
| `pressed` | `#34445C` | a key while touched |
| `popup`, `popup_top` | `#121824`, `#1E2838` | a popup's card |
| `tile_*`, `tile_on_*`, `tile_adj_*`, `tile_off_*` | (theme.c's table) | the raised tiles' four looks, each `_top`, `_bottom`, `_light`, `_edge`, `_pressed` |
| `meter`, `meter_off` | `#3C78DC`, `#283240` | the bar meters' lit and unlit segments |
| `scope_bg`, `scope_frame`, `scope_grid` | `#000000`, `#4A5058`, `#404040` | the band scope |
| `scope_trace`, `scope_trace_top`, `scope_peak` | `#CDCDDE`, `#F4F4FF`, `#FF7028` | the sweep, its top pixel, the peak hold |

The whole list with every value is what the editor's SAVE writes (all
roles, so a saved file is complete).

### Tile style

Three more lines set the tiles' shape rather than a colour. Each one left
out keeps Classic's, so every older theme looks as it did.

| Line | Values | Classic | What |
|---|---|---|---|
| `tile_radius=` | `0` to `16` | `7` | the tiles' corners in pixels: soft keys, the MENU grid, popups' tiles and, with `list_style=tiles`, the lists' rows |
| `tile_shape=` | `raised`, `flat` | `raised` | `raised` is lit from above (a gradient and a light line along the top). `flat` fills each tile with one colour (its look's `_top`), with no light line. The edge and the pressed colour work the same either way |
| `list_style=` | `lines`, `tiles` | `lines` | the menu lists (SET, DIGITAL, FUNCTION, QUICK, TIME SET, DV pages): rows ruled off with a line, the picked one filled (`lines`), or each row its own tile in `key`, the picked one in `select`, with a gap between (`tiles`). The rows stay where they were, so a touch lands on the same row in either style |

- A value out of range or misspelt (`tile_radius=40`, `tile_shape=round`,
  `list_style=grid`) is a bad line: counted and reported like any other,
  and that setting stays Classic's. The rest of the file is still used.
- A theme that is not from a file (the built-in ones, the editor's copy)
  is checked the same way: anything out of range draws as Classic.
- Firmware from before the tile style skips the three lines as unknown
  names, so a file that uses them still loads there, in Classic's shapes.
- The editor keeps a theme's tile style and SAVE writes the three lines.
  It cannot change them yet: edit the file.
- The style is the theme's, not the page's. The pages lay out the same in
  every theme; only the tiles' corners, their fill and the lists' rows
  change.

RAM: 3 bytes for the style in use (`ui_th_radius`, `ui_th_shape`,
`ui_th_list`). `struct ui_theme` stays 200 bytes, because the three bytes
fit in what was padding after `wf`.

## Tiles: a clean "room" look (`TILES.THM`)

`sim/card/IC-705/TILES.THM` is a second example to copy to
`\SHACKBOX\THEMES\`. It is a clean, flat look for the digital and room
screens (DIGITAL, DV, the hotspot): deep navy screens, white text,
flat rounded tiles in clear blues, the lists as separate tiles
(`tile_radius=12`, `tile_shape=flat`, `list_style=tiles`). It uses only
our own colour choices and the radio's own widgets. No other product's
artwork, icons, names or layout are copied.

It passes the contrast rules with room to spare. The lowest ratios are:
text 9.5 : 1 on `key_top`, transmit 5.2 : 1 on `panel_top`, and white
text 4.5 : 1 or better on every tile look, pressed tiles included. A
picked row's value (`accent` on `select`) is 4.5 : 1 (Classic's 3.3). Pick
it as any card theme, with SET > Display > Theme `>` past Phosphor.
`tools/test_sim_theme_style.py` (needs the simulator) checks three things:
Classic still draws the same, pixel for pixel; a file whose tile style
lines are all bad draws as Classic; and Tiles' menus do differ.
`sim/scripts/tiles.txt` shoots the main screen, MENU > DIGITAL and the
DV pages (CS, HOTSPOT) in Classic and then in Tiles.

## Transmit stays unmistakable

Every theme must keep (WCAG 2's contrast ratio, worked out in integers on
the radio, `src/ui/theme_set.c`):

- `text` at least **4.5 : 1** on `background`, `background_top`, `panel`,
  `panel_top`, `key`, `key_top`, `popup`, `popup_top`;
- `tx` at least **4.5 : 1** on `background`, `background_top`, `panel`,
  `panel_top` (where the TX tag and the transmit figures are drawn), and
  at least 96 apart from `text` (|dR|+|dG|+|dB|), so transmit never looks
  like ordinary text.

The built-in themes are checked in the host tests (`test_themes`, in
floating point, apart from the firmware's integers). A card theme that
fails is mended, not refused: the text and the backgrounds take
Classic's if the text fails; `tx` takes Classic's red if it fails, and
if Classic's red fails on the file's backgrounds those go back to
Classic's too. The screen says "Low contrast: Classic text/TX" and the
log says which. The editor will not save a theme that would need
mending.

## The editor

SET > Display > Theme > **EDIT** starts from the theme in use.

```
  Role   [ < ]  text  [ > ]                     Editing: USER
  [R] [-]  236 [+]  ====================   +---------------+
  [G] [-]  240 [+]  ====================   | (the colour)  |
  [B] [-]  245 [+]  ====================   | #ECF0F5       |
  Text 13.9:1  TX 4.6:1                     | Sample text   |
                                            | Label   [ON]  |
  [ SAVE ]  MAIN: value, MULTI: role        | [TX]          |
                                            +---------------+
```

- MULTI (or `<` `>`) picks the role; touch R, G or B to pick the channel
  MAIN changes (4 a detent; `-` `+` the same).
- Every change is in use at once: the page is drawn again in it (the
  preview has the role's colour, text, a label, a key that is on and the
  TX tag). The lowest text and TX contrast are shown, in amber with a
  warning when the theme would fail.
- **SAVE** writes `\SHACKBOX\THEMES\NAME.THM` (the card theme being
  edited, or `USER.THM` when editing a built-in one) and makes it the
  theme in the settings. It is written as `THEME.TMP`, then the old file
  is deleted and the new one renamed, so a power cut leaves the old file
  or the new one (or, between the two, `THEME.TMP` with the new theme).
- Return (or leaving the page with EXIT or MENU) puts back the theme as
  last saved, or the one in use before EDIT if nothing was saved: changes
  after the last SAVE are dropped. The main screen is built again either
  way.
- The role names are the file's (English) in every language.

## What is not themed yet

Colours some pages draw themselves stay as they were in every theme: the
level boxes' stock look (`level_box.c`), the S-meter's arc and needle
(`smeter.c`), the scope's labels and chips (CENTER, the filter flag, the
axis figures), the FT8 rows' red and green backgrounds, the warning box
(`warn.c`), some icons and map colours (CLOCK, SCOUT, FOX), and the boot
screen. They can become roles later; a .THM file that names a role this
version lacks is fine (skipped).

## Memory

About 200 bytes of RAM for the colours in use (`ui_th`; 3 more for the
tile style), about 330 for
the card side (the list of names and one theme read); the built-in
themes are `const`. A file's text (4 KB) is in the heap only while it is
read or written, and the editor's copy (about 400 bytes) only while it
is open.

## Untested on a radio

Written and checked in the simulator (`sim/scripts/themes.txt`) and the
host tests (`test_themes`, `test_theme_card`, `test_settings`,
`test_sd_layout`; the tile style in `test_themes` and
`tools/test_sim_theme_style.py`, `sim/scripts/tiles.txt`). Not yet run
on an IC-705: how the themes look on its LCD (Night's brightness at
night, High contrast in sun, Tiles' flat blues), and the time a theme
switch takes to build the main screen again.
