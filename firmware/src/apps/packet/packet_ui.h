/* PACKET's page (packet_ui.c): the kit page's build/update/closed and the
 * dials, for packet_app.c. Receive only. */
#ifndef PACKET_UI_H
#define PACKET_UI_H

#include "lvgl.h"

void packet_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void packet_ui_update(void);
void packet_ui_closed(void);
void packet_ui_multi(int steps);        /* MULTI: scroll the list */
int packet_ui_back(void);               /* EXIT: close the filter first, if open */

const char *packet_ui_page_name(void);   /* "ui page": PACKET / PACKET LINKS */

#endif
