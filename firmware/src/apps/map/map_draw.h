/* The MAP app's pixel drawing and text formatting (map_draw.c): the street
 * map's lines, the station dots, the operator's own place and the scale
 * bar, rasterised into an RGB565 frame buffer the app lends, and the
 * distance and bearing readouts as text. Pure: no RTOS, no LVGL, no card,
 * no float, so the host test (tests/test_map_draw.c) runs all of it.
 *
 * The map geometry (where a position falls on the screen, the distance and
 * the bearing) is crates/aprs (include/shackbox_map.h); the baked street
 * map is crates/mapfile (include/shackbox_mapfile.h, its draw callback
 * gives the line pieces already in screen pixels). This file only puts
 * those on the screen. The drawing clips to the buffer, so a piece partly
 * or wholly off it is safe. */
#ifndef MAP_DRAW_H
#define MAP_DRAW_H

#include <stdint.h>
#include "shackbox_mapfile.h"            /* SBX_MAP_ROAD_MINOR .. SBX_MAP_COAST */

/* An RGB565 frame buffer, @w by @h pixels, row-major, that the app lends. */
struct map_fb {
    uint16_t *px;
    int16_t w, h;
};

/* RGB888 to RGB565. */
#define MAP_RGB(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

/* The map's colours (MAP_C_BG the sea-less background). */
#define MAP_C_BG     MAP_RGB(16, 20, 28)
#define MAP_C_MINOR  MAP_RGB(120, 120, 128)
#define MAP_C_MAJOR  MAP_RGB(210, 190, 110)
#define MAP_C_HIWAY  MAP_RGB(240, 150, 60)
#define MAP_C_WATER  MAP_RGB(60, 110, 190)
#define MAP_C_COAST  MAP_RGB(70, 130, 200)
#define MAP_C_ME     MAP_RGB(255, 255, 255)     /* our own place: a cross */
#define MAP_C_SCALE  MAP_RGB(230, 230, 230)
/* station dots by world_st.h source (FT8, FT4, WSPR, APRS, DV) */
#define MAP_C_ST_FT8  MAP_RGB(64, 255, 96)
#define MAP_C_ST_FT4  MAP_RGB(64, 224, 255)
#define MAP_C_ST_WSPR MAP_RGB(192, 96, 255)
#define MAP_C_ST_APRS MAP_RGB(255, 192, 64)
#define MAP_C_ST_DV   MAP_RGB(255, 80, 80)
#define MAP_C_FOCUS   MAP_RGB(255, 255, 255)    /* the station in focus: a ring */

/* the colour and half-width (pixels) a map line kind is drawn with:
 * 0 and width 0 for an unknown kind (left undrawn) */
uint16_t map_draw_kind_colour(uint8_t kind);
int map_draw_kind_width(uint8_t kind);
/* the dot colour for a world_st.h source (0..WST_SRC_N - 1); APRS's for an
 * unknown one */
uint16_t map_draw_src_colour(int src);

/* fill the whole buffer with @rgb565 */
void map_draw_clear(const struct map_fb *fb, uint16_t rgb);
/* a line from (x0,y0) to (x1,y1), @half pixels each side of the centre
 * (so a width of 2*half+1), clipped to the buffer */
void map_draw_seg(const struct map_fb *fb, int x0, int y0, int x1, int y1, int half, uint16_t rgb);
/* a line of the kind @kind (SBX_MAP_*), with its own colour and width */
void map_draw_map_seg(const struct map_fb *fb, uint8_t kind, int x0, int y0, int x1, int y1);
/* a filled square dot of radius @r (side 2*r+1) centred at (x,y) */
void map_draw_dot(const struct map_fb *fb, int x, int y, int r, uint16_t rgb);
/* a hollow square ring of radius @r (for the station in focus) */
void map_draw_ring(const struct map_fb *fb, int x, int y, int r, uint16_t rgb);
/* a plus sign of arm @r centred at (x,y) (our own place) */
void map_draw_cross(const struct map_fb *fb, int x, int y, int r, uint16_t rgb);
/* a scale bar: a horizontal line @len px long with end ticks, its left end
 * at (x,y) */
void map_draw_scalebar(const struct map_fb *fb, int x, int y, int len, uint16_t rgb);

/* --------------------------------------------------------- text readouts */

/* @metres as "850 m", "12.3 km" or "1234 km" into @out (@cap bytes incl.
 * the 0); the number of characters written (not counting the 0). */
int map_fmt_distance(uint32_t metres, char *out, int cap);
/* @deg (0..359) as "045" and an 8-point compass name ("NE") into @out:
 * e.g. "045 NE". The characters written. */
int map_fmt_bearing(uint16_t deg, char *out, int cap);
/* the 8-point compass name of @deg (0..359): "N","NE",..,"NW" */
const char *map_compass(uint16_t deg);
/* a scale bar's own label, @metres as "500 m" or "5 km" into @out. */
int map_fmt_scale(uint32_t metres, char *out, int cap);

#endif
