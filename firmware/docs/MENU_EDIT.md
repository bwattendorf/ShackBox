# Your own MENU

MENU's page and its folders' pages (docs/MENUS.md) can be arranged on the
radio: icons moved, renamed, taken off and put on.

- **EDIT** (the title bar's left, on MENU or in any folder) starts it.
- Touch an icon (it turns amber), then the place it goes: the two change
  places. `<` and `>`, or the MAIN dial, go to the other pages (MENU, then
  each folder's; the page's name is at the title bar's right), so an icon
  can go from one folder to another, or onto MENU itself. Touch the amber
  icon again to let it go.
- **RENAME**: the icon picked gets a new name, 10 characters at most. Empty:
  its own name again. A folder can be renamed too: its page's title follows.
- **REMOVE**: the icon picked comes off its page.
- An empty place (`+`) touched lists all that can go there, those on no
  page first. SET's pages can be icons too (WLAN SET, FUNCTION, ...).
- **RESET** puts everything back as it came, after asking.
- **DONE**, or EXIT, ends it and saves.

SET always stays on MENU's own page: taking it off, or moving it into a
folder, is refused. A folder's icon stays on MENU's own page too (or comes
off): put into a folder, its own or one inside it, it would be out of
reach.

An icon has one place: put on a page, it leaves the one it was on. It only
opens its page, as its place in the menu did: nothing about transmitting
changes. EXIT on a page goes back to the page it was opened from, wherever
its icon sits (docs/MENUS.md "Back").

## The file

`\SHACKBOX\CONFIG\MENU.TXT`, written when an edit ends (`MENU.TMP` first,
then renamed). Without it the built-in menu is used; delete it on a PC to
get that back.

    SHACKBOX-MENU 2
    PAGE MENU=MENU RADIO,MENU DV,MENU DIGITAL,MENU CW,MENU PACKET,MENU LISTEN,MENU FIELD,MENU MAPS,MENU TOOLS,SET
    PAGE MENU RADIO=METER,AUDIO,VOICE MEM,SCOPE,SWR,MEMORY,SCAN,MPAD,RECORD,PRESETS
    PAGE MENU DV=CS,CD,DR,DV MEMORY,RPT DIR,HOTSPOT,NET VOICE,DV A-RPLY,PICTURE,DV SETTINGS
    PAGE MENU DV 2=CODE PLUG,FREEDV,dPMR,P25 TRUNK,-,-,-,-,-,-
    ... a PAGE line for each folder's page
    NAME FT8=DIGI
    HIDDEN=FOX,AIS

A page is named as `ui page` names it (`MENU`, `MENU DV`, a folder's second
page `MENU DV 2`), and so is what stands on it (`ui open` with no name
lists the words). Ten names a page, `-` an empty place. A name this version
does not know leaves its place empty, and a PAGE line of a page it does not
have is passed over. Named twice, the first place counts; a folder named
on a folder's page is taken off it. A page this
version has that the file neither places nor lists as HIDDEN (the file is
from an older version) goes to an empty place of the folder it belongs to,
else to the first empty place, the folders' before MENU's (a folder: to
MENU's page, or to none if that is full).

Not used, and left as it is (a W line in the log): a file that is not a
menu, one with no SET on `PAGE MENU`, and a menu made before the folders
(`SHACKBOX-MENU 1`: its pages, MENU 1 to 3 and DIGITAL 1 to 7, are no
more). EDIT makes a new one.

Code: `src/app/menu_lay.c` (the arrangement and the file's text, no screen;
`tests/test_menu_lay.c`), `menu_card.c` (the card), `menu_ui.c` (EDIT);
the simulator's `sim/scripts/menu_edit.txt`.
