/* The operator's own MENU: which icon sits where on MENU's three pages and
 * DIGITAL's seven, and the names given to them (menu_lay.c). Pure: no
 * LVGL, no card; tests/test_menu_lay.c drives it. menu_ui.c shows and
 * edits it, menu_card.c keeps it in \SHACKBOX\CONFIG\MENU.TXT.
 *
 * An item is what a tile opens: a page (enum page), or one of the two
 * tiles that open none (ML_SCOPE, ML_CD). The file names items by
 * menu_nav_name's words, never by number, so a file outlives a version
 * that adds pages.
 *
 * SET is always on one of MENU's three pages: a change that would take the
 * last one away is refused, and a file without it is not used. */
#ifndef MENU_LAY_H
#define MENU_LAY_H

#include <stdint.h>
#include "menu_nav.h"

#define ML_MENU_PAGES 3
#define ML_PAGES (ML_MENU_PAGES + MENU_DIGI_PAGES)      /* MENU 1..3, then DIGITAL 1..7 */
#define ML_SLOTS (ML_PAGES * MENU_TILES)                /* slot: page * MENU_TILES + tile */

#define ML_NONE  0                      /* an empty place */
#define ML_SCOPE 0xC0                   /* SCOPE: closes the menu, the scope is under it */
#define ML_CD    0xC1                   /* CD: the RX history */

#define ML_NAME_MAX 10                  /* a name given: this many characters */
#define ML_NAMES    48                  /* names given at most */
#define ML_TEXT_MAX 4096                /* the file at most */

struct menu_lay {
    uint8_t at[ML_SLOTS];               /* the item in each slot */
    uint8_t named[ML_NAMES];            /* the items renamed, ML_NONE a free line */
    char name[ML_NAMES][ML_NAME_MAX + 1];
};

/* the built-in menu's item in @slot */
int ml_default_at(int slot);
void ml_default(struct menu_lay *l);
int ml_is_default(const struct menu_lay *l);

/* every item a tile may be, @i from 0, each once; ML_NONE past the last:
 * MENU's own, DIGITAL's modes, then SET's pages */
int ml_catalog(int i);
/* the same into @out (ML_ITEMS_MAX), those on no page first: how many */
#define ML_ITEMS_MAX 128
int ml_list(const struct menu_lay *l, uint8_t *out);
int ml_placed(const struct menu_lay *l, int item);      /* 1: on some page */

/* each: 0 done, ML_E_* not (nothing changed) */
enum { ML_E_SET = -1, ML_E_FULL = -2, ML_E_BAD = -3 };
int ml_swap(struct menu_lay *l, int a, int b);          /* two slots' items change places */
int ml_put(struct menu_lay *l, int slot, int item);     /* ML_NONE: taken off */
int ml_rename(struct menu_lay *l, int item, const char *name);  /* "" its own name again */
const char *ml_name(const struct menu_lay *l, int item);        /* the name given, 0 none */

/* the file's text into @l: 0, or ML_E_BAD / ML_E_SET and @l is the built-in
 * menu. Words not known (a newer version's page) leave the place empty; a
 * page this version has that the file neither places nor lists as HIDDEN
 * (an older version's file) goes to the first empty place, DIGITAL's before
 * MENU's */
int ml_parse(const char *text, int n, struct menu_lay *l);
/* @l (0: the built-in menu) as the file's text, NUL after it: its length,
 * -1 it does not fit */
int ml_write(const struct menu_lay *l, char *out, int size);

#endif
