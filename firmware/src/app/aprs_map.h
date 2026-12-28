/* The street map under the full-screen APRS map (app/aprs_map.c, the pure
 * render; and app/aprs_map_card.c, the remote-task card glue).
 *
 * It uses the MAP app's reader (include/shackbox_mapfile.h) and the map
 * geometry (include/shackbox_map.h), and draws the offline street map from
 * the card into a buffer of a byte a pixel (an index into aprs_map_pal) that
 * the page's own copy is made from when it is whole. The same projection as
 * the stations' (aprs_scr.h), so a station lies on its road.
 *
 * Receive only: nothing here keys the radio or touches transmit. The map
 * data is (c) OpenStreetMap contributors (ODbL): the credit the file
 * carries must be shown with it (aprs_map_result::credit).
 *
 * aprs_map.c is pure (no RTOS, LVGL or card), so the host test
 * (tests/test_aprs_map.c) runs all of it over the fixture map. */
#ifndef APRS_MAP_H
#define APRS_MAP_H

#include <stdint.h>
#include "shackbox_mapfile.h"            /* struct sbx_mapsrc, sbx_mapinfo2 */

/* A buffer of palette numbers, @w by @h, row after row. */
struct aprs_map_fb {
    uint8_t *ix;
    int16_t w, h;
};
#define APRS_MAP_BG     0                /* the background's number; a line's is its kind + 1 */
#define APRS_MAP_COLOURS 6
extern const uint16_t aprs_map_pal[APRS_MAP_COLOURS];   /* RGB565 */

#define APRS_MAP_TOWNS 14                /* the place names kept from one drawing */
struct aprs_map_town {
    int16_t x, y;                        /* in the buffer */
    uint8_t kind;                        /* SBX_MAP_LABEL_*: a city's is the least but 0's */
    char name[24];
};

/* What a draw did, for the status line and the credit. */
struct aprs_map_result {
    int has_map;                         /* a file covers the place and was drawn */
    int damaged;                         /* a tile was damaged (-5): shown, redrawn */
    int which;                           /* the file index drawn, or -1 */
    int credit_len;                      /* bytes of credit (0 if none) */
    uint8_t credit[64];                  /* the drawn file's ODbL credit, NUL-ended */
    int n_towns;
    struct aprs_map_town town[APRS_MAP_TOWNS];  /* the biggest first */
};

/* Of @n opened files (version 0 entries skipped), the smallest that covers
 * the position, or -1. @infos must be contiguous (sbx_mapfile_pick2). */
int aprs_map_pick(const struct sbx_mapinfo2 *infos, int n, int32_t lat_e6, int32_t lon_e6);

/* Draw the street map around a place (@have 0: none) into @fb. @work is
 * lent read-ahead for the reader, at least sbx_mapfile_work_min() bytes.
 * @srcs[i] reads file i, @infos[i] is its opened info. With no place, or no
 * file covering it, @fb is left the background. Returns the reader's
 * result (0, or negative: -5 a damaged tile, -8 no window, -9 work too
 * small), or 0 when there was nothing to draw. */
int aprs_map_draw(void *work, uint32_t work_len,
                  const struct sbx_mapsrc *srcs, const struct sbx_mapinfo2 *infos, int n,
                  int have, int32_t lat_e6, int32_t lon_e6, uint32_t m_per_px,
                  const struct aprs_map_fb *fb, struct aprs_map_result *out);

/* 1: the view is not the one last drawn to a pixel. A GPS standing still
 * wanders by less, and each drawing reads the card. Any task. */
int aprs_map_moved(int fix0, int32_t lat0, int32_t lon0, uint32_t mpp0,
                   int fix, int32_t lat, int32_t lon, uint32_t mpp);

#endif
