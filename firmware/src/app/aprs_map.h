/* Street map behind the APRS radar (app/aprs_map.c, the pure render; and
 * app/aprs_map_card.c, the remote-task card glue). RC1 job 11.
 *
 * It reuses the MAP app's reader (include/shackbox_mapfile.h), the APRS map
 * geometry (include/shackbox_map.h) and the MAP app's line rasteriser
 * (apps/map/map_draw.h), and draws the offline street map from the card
 * into an RGB565 buffer the APRS page lends, behind the radar's dots, in
 * the SAME window the radar uses: our own place at the centre, north up,
 * the same metres a pixel (aprs_rx.h's view). So a road and a station dot
 * fall on the same ground.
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
#include "../apps/map/map_draw.h"        /* struct map_fb, MAP_C_* colours */

/* What a draw did, for the status line and the credit. */
struct aprs_map_result {
    int has_map;                         /* a file covers our place and was drawn */
    int damaged;                         /* a tile was damaged (-5): shown, redrawn */
    int which;                           /* the file index drawn, or -1 */
    int credit_len;                      /* bytes of credit (0 if none) */
    uint8_t credit[64];                  /* the drawn file's ODbL credit, NUL-ended */
};

/* Of @n opened files (version 0 entries skipped), the smallest that covers
 * the position, or -1. @infos must be contiguous (sbx_mapfile_pick2). */
int aprs_map_pick(const struct sbx_mapinfo2 *infos, int n, int32_t lat_e6, int32_t lon_e6);

/* Draw the street map for the radar's view into @fb (RGB565, fb->w x fb->h
 * pixels). @work is lent read-ahead for the reader, at least
 * sbx_mapfile_work_min() bytes. @srcs[i] reads file i, @infos[i] is its
 * opened header; they run in step (same i). The buffer is cleared to the
 * map background (MAP_C_BG) first, always. Without a GPS fix (@fix 0), or
 * with no file over the position, the buffer is left cleared and
 * out->has_map is 0. Sets the window with sbx_map_set_view, so after this
 * call sbx_map_to_screen places a station in the same window.
 *
 * Returns 0, or the reader's negative code (also reflected in *out):
 * -5 a damaged tile (out->damaged, pieces of earlier tiles may be drawn),
 * -9 work too small. out may not be NULL. */
int aprs_map_draw(void *work, uint32_t work_len,
                  const struct sbx_mapsrc *srcs, const struct sbx_mapinfo2 *infos, int n,
                  int fix, int32_t lat_e6, int32_t lon_e6, uint32_t m_per_px,
                  const struct map_fb *fb, struct aprs_map_result *out);

/* 1: the view is not the one last drawn to a pixel. A GPS standing still
 * wanders by less, and each drawing reads the card. Any task. */
int aprs_map_moved(int fix0, int32_t lat0, int32_t lon0, uint32_t mpp0,
                   int fix, int32_t lat, int32_t lon, uint32_t mpp);

#endif
