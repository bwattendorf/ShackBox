/* A tile that is a card app (app_go.c, app_tiles.h): the page that starts
 * it, as MENU > DIGITAL > APPS's START does (the file checked whole first;
 * apps.c). With words of its own (JS8: a receiver that needs 0.2 to 1.6 MB)
 * it waits for START; else the app starts at the touch. Not started (not
 * on the card, damaged): it says why, and START tries again. EXIT in the
 * app comes back to where the tile is. Nothing here transmits. */
#ifndef APP_GO_H
#define APP_GO_H

#include "app_tiles.h"
#include "lvgl.h"

/* @via: the MENU page its tile was on, 0 the DIGITAL list */
void app_go_build(lv_obj_t *root, int top, void (*exit)(void), const struct app_tile *t, int via);
void app_go_update(void);               /* often, while the page is open: a refusal shown */
void app_go_closed(void);

#endif
