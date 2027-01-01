/* A tile that is a card app (app_go.c, app_tiles.h): the page that starts
 * it at the touch, as MENU > TOOLS > APPS's START does (the file checked
 * whole first; apps.c). Not started (not on the card, damaged): it says
 * why, and START tries again. EXIT in the app comes back to the page it
 * was started from. Nothing here transmits. */
#ifndef APP_GO_H
#define APP_GO_H

#include "app_tiles.h"
#include "lvgl.h"

/* @from: the page its page was opened from (P_NONE: the radio's screen;
 * below 0: not known, its folder then): where EXIT in the app comes back to.
 * @view (menu_nav.h MENU_VIEW_*): not MENU_VIEW_NONE, the app is started
 * on its settings (a row of SET > App Settings): it is handed the
 * argument "view=setup" (apps/kit/kit_page.h), which an app without
 * settings, or an older one, takes no notice of */
void app_go_build(lv_obj_t *root, int top, void (*exit)(void), const struct app_tile *t, int from, int view);
void app_go_update(void);               /* often, while the page is open: a refusal shown */
void app_go_closed(void);

#endif
