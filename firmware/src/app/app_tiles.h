/* The tiles that are card apps (app_tiles.c, docs/APP_PLATFORM.md "Tiles"):
 * which of MENU's pages is not in ShackBox but an app in \IC-705\APPS. A
 * page moved to the card is a line here and nothing else in ShackBox: its
 * tile, its name in "ui open", a preset's page all stay as they were. */
#ifndef APP_TILES_H
#define APP_TILES_H

#include <stdint.h>

struct app_tile {
    uint8_t page;                       /* enum page */
    const char *file;                   /* sd_paths.h SDP_APP_* */
    uint16_t title;                     /* the page's title while it starts */
    uint16_t about;                     /* 0: it starts at the touch; else what the page says, and START */
};

/* @page's line, 0 if the page is ShackBox's own */
const struct app_tile *app_tile(int page);
const struct app_tile *app_tile_at(int i);  /* the i-th line, 0 past the last */
/* 1 if @file is a page moved to the card, started by its tile alone: the
 * APPS list leaves it out (its whole-file check would be waited for) */
int app_tile_own(const char *file);
/* the page number to hand over for @page, opened from MENU page @via (0
 * the DIGITAL list): where EXIT comes back to (app_tile_back) */
int app_tile_from(int page, int via);
/* back from an app with @page in its hand-over: the page to open, 0 the
 * main screen, and the DIGITAL page (@digi) its tile is on. Never one that
 * would start an app again. */
int app_tile_back(int page, int *digi);

#endif
