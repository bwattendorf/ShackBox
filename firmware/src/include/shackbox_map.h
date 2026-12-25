/* APRS map geometry for ShackBox (shackbox-modes, crates/aprs/src/map.rs and
 * crates/shackbox-ffi/src/map_if.rs). Says where a position falls on the
 * screen and which stations to draw when they pile up; the drawing is
 * the ShackBox firmware's LVGL side. Positions are microdegrees (degrees * 1,000,000),
 * scale is metres per pixel. Equirectangular around the window centre:
 * good for tens to hundreds of km, not a world map. Integers and pointers
 * only. */
#ifndef SHACKBOX_MAP_H
#define SHACKBOX_MAP_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 0, or -1 for a value out of range (the old window is kept). */
int  sbx_map_set_view(int32_t lat_e6, int32_t lon_e6, uint32_t m_per_px, uint16_t width, uint16_t height);
void sbx_map_zoom_in(void);                   /* halves metres per pixel */
void sbx_map_zoom_out(void);
void sbx_map_pan(int16_t dx, int16_t dy);     /* drag by whole pixels */
int  sbx_map_get_view(int32_t *lat_e6, int32_t *lon_e6, uint32_t *m_per_px);   /* pointers may be NULL */

int  sbx_map_to_screen(int32_t lat_e6, int32_t lon_e6, int16_t *x, int16_t *y); /* -1 if outside */
int  sbx_map_from_screen(int16_t x, int16_t y, int32_t *lat_e6, int32_t *lon_e6);
int  sbx_map_scale_bar(uint16_t max_px, uint32_t *metres, uint16_t *px);        /* 1-2-5 metres */
uint32_t sbx_map_distance_m(int32_t lat1_e6, int32_t lon1_e6, int32_t lat2_e6, int32_t lon2_e6);
/* Initial bearing 1 -> 2, whole degrees true (0 N, 90 E, clockwise, 0..359);
 * identical points give 0. */
uint16_t sbx_map_bearing_deg(int32_t lat1_e6, int32_t lon1_e6, int32_t lat2_e6, int32_t lon2_e6);

struct sbx_map_placed {
    uint16_t station;   /* index for sbx_aprs_station_get */
    int16_t  x, y;
    uint8_t  draw;      /* 1 draw it; 0 leave out (a more important station is within min_dist) */
    uint8_t  pad;
};

/* Heard stations inside the window, placed and decluttered (moving first,
 * then heard in the last 10 minutes, then the rest). Returns how many were
 * written (at most cap), or -1 if no view is set. */
int  sbx_map_stations(uint16_t min_dist, struct sbx_map_placed *out, uint32_t cap);

#ifdef __cplusplus
}
#endif
#endif
