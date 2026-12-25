/* MAP.BIN's screen (map_ui.c): the street map canvas (map_render.c fills
 * its frame buffer), the operator's own place, the APRS and decoded
 * stations as dots, the scale bar and the OpenStreetMap credit, with a
 * readout of the distance and bearing to the station in focus. MAIN zooms,
 * MULTI steps the focus, a drag pans, and keys zoom, recentre and leave.
 * The GUI task; it only displays and posts intents, never the card. */
#ifndef MAP_UI_H
#define MAP_UI_H

#include "input.h"
#include "lvgl.h"

void map_ui_build(lv_obj_t *root, void (*exit)(void));
void map_ui_tick(void);
int map_ui_input(const struct input_event *e);
void map_ui_closed(void);

#endif
