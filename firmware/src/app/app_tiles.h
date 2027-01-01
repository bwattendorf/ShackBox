/* The tiles that are card apps (app_tiles.c, docs/APP_PLATFORM.md "Tiles"):
 * which of MENU's pages is not in ShackBox but an app in \IC-705\APPS. An
 * app is a line here and a tile of one of MENU's folders in menu_nav.c's
 * table (its section), and a picture of its own (menu_ui.c digi_icon): its
 * tile, its name in "ui open", its picture in the APPS list and a preset's
 * page all come from those. tools/test_menu_tiles.py: no app without them. */
#ifndef APP_TILES_H
#define APP_TILES_H

#include <stdint.h>

struct app_tile {
    uint8_t page;                       /* enum page */
    const char *file;                   /* sd_paths.h SDP_APP_* */
    uint16_t title;                     /* the page's title while it starts */
};

/* @page's line, 0 if the page is ShackBox's own */
const struct app_tile *app_tile(int page);
const struct app_tile *app_tile_at(int i);  /* the i-th line, 0 past the last */
/* @file's place in the table, -1: an app of no tile (a user's own) */
int app_tile_of(const char *file);
/* the page number to hand over for @page, opened from page @from (P_NONE:
 * the radio's screen; below 0: not known): where EXIT comes back to
 * (app_tile_back). Its own number: its folder, on the tile page with its
 * tile; 0: the radio's screen. */
int app_tile_from(int page, int from);
/* back from an app with @page in its hand-over: the page to open, 0 the
 * main screen, and the folder's tile page (@sub) its tile is on. Never one
 * that would start an app again. */
int app_tile_back(int page, int *sub);
/* ... and, when that page (@page, app_tile_back's) is a list whose rows
 * open pages (SET > App Settings), the row that started app @file, to be
 * picked again; -1: no such list, or the app is none of its rows */
int app_tile_back_row(int page, const char *file);

#endif
