/* The world map as a page draws it (world_draw.c): WORLD.MAP's pixels
 * (world_file.h) shaded by the sun's place now, the 30-degree grid, the
 * sun, our own place, and the marks on it. Shared by MENU > MAPS > CLOCK
 * (world_ui.c) and DV GW > LIVE (hs_live_ui.c), one open at a time. The
 * GUI task; receive and display only. */
#ifndef WORLD_DRAW_H
#define WORLD_DRAW_H

#include <stdint.h>
#include "lvgl.h"
#include "sun.h"
#include "world_map.h"

void world_draw_begin(void);            /* a page opens: nothing known yet */
/* often, while the page is open: the sun (a new shading each minute) and
 * our place (the GPS's fix, else the grid set); 1: to be drawn again */
int world_draw_poll(void);
const struct sun_pos *world_draw_sun(void);             /* 0: the time is not known */
int world_draw_me(int32_t *lat_e6, int32_t *lon_e6);    /* 1, and our place; 0 not known */

/* in the map object's draw event: @a its area, WMAP_W wide, its first row
 * the map's row @top; @clip what of it is drawn */
void world_draw_map(lv_layer_t *layer, const lv_area_t *a, const lv_area_t *clip, int top);
void world_draw_us(lv_layer_t *layer, const lv_area_t *a, const lv_area_t *clip, int top);     /* the sun, and us */
/* the part of @a in @b into @out: 1, or 0 none */
int world_draw_overlap(lv_area_t *out, const lv_area_t *a, const lv_area_t *b);
void world_draw_dot(lv_layer_t *layer, const lv_area_t *clip, int cx, int cy, int r, uint32_t colour, int opa, int hollow);
void world_draw_cross(lv_layer_t *layer, int cx, int cy, int r, uint32_t colour);
void world_draw_line(lv_layer_t *layer, int x0, int y0, int x1, int y1, uint32_t colour, int opa);

#endif
