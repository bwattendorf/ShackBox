# Your own MENU

MENU's three pages and DIGITAL's seven can be arranged on the radio: icons
moved, renamed, taken off and put on.

- **EDIT** (the title bar's left, on any MENU or DIGITAL page) starts it.
- Touch an icon (it turns amber), then the place it goes: the two change
  places. `<` and `>`, or the MAIN dial, go to the other pages, so an icon
  can go from DIGITAL to MENU 1. Touch the amber icon again to let it go.
- **RENAME**: the icon picked gets a new name, 10 characters at most. Empty:
  its own name again. The name goes with the icon on every page it is on.
- **REMOVE**: the icon picked comes off its page.
- An empty place (`+`) touched lists all that can go there, those on no
  page first. SET's pages can be icons too (WLAN SET, FUNCTION, ...).
- **RESET** puts everything back as it came, after asking.
- **DONE**, or EXIT, ends it and saves.

SET always stays on MENU 1, 2 or 3: taking the last one off is refused.

An icon only opens its page, as its place in the menu did: nothing about
transmitting changes.

## The file

`\SHACKBOX\CONFIG\MENU.TXT`, written when an edit ends (`MENU.TMP` first,
then renamed). Without it the built-in menu is used; delete it on a PC to
get that back.

    SHACKBOX-MENU 1
    PAGE 1=METER,AUDIO,VOICE MEM,SCOPE,SWR,MEMORY,SCAN,MPAD,RECORD,SET
    ... PAGE 2, 3: MENU; PAGE 4 to 10: DIGITAL 1 to 7
    NAME FT8=DIGI
    HIDDEN=FOX,AIS

Ten names a page, `-` an empty place. A name this version does not know
leaves its place empty. A page this version has that the file neither
places nor lists as HIDDEN (the file is from an older version) goes to the
first empty place, DIGITAL's before MENU's. A file that is not a menu, or
has no SET on pages 1 to 3, is not used and is left as it is (a W line in
the log).

Code: `src/app/menu_lay.c` (the arrangement and the file's text, no screen;
`tests/test_menu_lay.c`), `menu_card.c` (the card), `menu_ui.c` (EDIT);
the simulator's `sim/scripts/menu_edit.txt`.
