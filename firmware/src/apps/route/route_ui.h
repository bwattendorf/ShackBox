/* MENU > DIGITAL > ROUTE (route_ui.c, route_file.h, docs/MANUAL.md): the
 * repeaters along your route (ROUTE.GPX or ROUTE.TXT in \SHACKBOX\CONFIG),
 * in travel order, each with how far it is from the route and how far
 * along the route it is. A row TUNEs the receiver to the repeater's output
 * (the repeater directory's own tuning, rptdir_tune): it never keys. RANGE
 * is the farthest a repeater may be from the route; RELOAD reads the files
 * again. Receive only. */
#ifndef ROUTE_UI_H
#define ROUTE_UI_H

#include "lvgl.h"

void route_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void route_ui_update(void);
void route_ui_closed(void);

#endif
