/* The NETS page (nets_ui.c), a card app on the kit's page (kit_page.h):
 * the nets on now and next (local time and UTC), a day and band filter, a
 * details view, and a touch that tunes. Receive only: it tunes the main
 * receiver through the kit and never keys or transmits. The gui task. */
#ifndef NETS_UI_H
#define NETS_UI_H

#include "lvgl.h"

void nets_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void nets_ui_update(void);
void nets_ui_closed(void);
void nets_ui_multi(int steps);          /* MULTI: scroll the list */
int nets_ui_back(void);                 /* EXIT: a view of its own closes first */

#endif
