/* WEATHER's radar picture (wx_radar.c): what to ask the National Weather
 * Service's map server for, and its answer, a PNG, as the page's pixels.
 * No network, no LVGL and no heap here, so the host test
 * (tests/test_wx_radar.c) runs all of it.
 *
 * The server (opengeo.ncep.noaa.gov, an OGC Web Map Service) draws the
 * radar mosaic and the borders into one picture of exactly this size, so
 * the radio needs no map of its own. NWS information is in the public
 * domain (weather.gov/disclaimer, read 2026-12-30); the page names the
 * source and claims nothing more. The request names the middle of the
 * picture to a tenth of a degree (about 11 km) and nothing of the operator;
 * the operator's own place is marked here, on the radio.
 *
 * Written from the PNG specification (RFC 2083) for what this server
 * sends: 8 bits or fewer a pixel with a palette, not interlaced. Anything
 * else is refused, and no answer can make it write outside the picture. */
#ifndef WX_RADAR_H
#define WX_RADAR_H

#include <stdint.h>
#include "inflate.h"

#define WXR_W 384
#define WXR_H 226
#define WXR_HOST "opengeo.ncep.noaa.gov"
#define WXR_PATH_MAX 320
#define WXR_ANSWER_MAX 49152            /* the answer, headers and all: about 23 kB at the most seen */
#define WXR_ZOOMS 5                     /* 0 the nearest .. 4 the whole mainland */
#define WXR_ZOOM_ALL (WXR_ZOOMS - 1)
#define WXR_ZOOM_START 2

#define WXR_RGB(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
#define WXR_BG WXR_RGB(0x10, 0x14, 0x1C)

/* the picture's edges, degrees x 10^6 */
struct wxr_view {
    int32_t west, south, east, north;
};

/* 1: the mosaics cover this place (the US mainland and what is near it,
 * Alaska, Hawaii, Puerto Rico, Guam) */
int wxr_covered(int32_t lat_e6, int32_t lon_e6);
/* the view at @zoom round a place; WXR_ZOOM_ALL needs none */
void wxr_view(struct wxr_view *v, int zoom, int32_t lat_e6, int32_t lon_e6);
/* the request's path into @out (@size bytes): its length, -1 no room */
int wxr_path(const struct wxr_view *v, char *out, int size);
/* where a place falls in the picture: 0, or -1 outside it */
int wxr_xy(const struct wxr_view *v, int32_t lat_e6, int32_t lon_e6, int *x, int *y);

enum { WXR_OK = 0, WXR_NOT_PNG = -1, WXR_KIND = -2, WXR_DATA = -3 };
/* the decoder's memory: from the heap, for one picture */
struct wxr_work {
    struct inflate z;
    const uint8_t *p;                   /* the PNG */
    uint32_t n, at, left;               /* its length, the next byte, what is left of this IDAT */
    uint16_t pal[256];
    uint8_t row[2][1 + WXR_W];
};
/* the PNG @png (@n bytes) as WXR_W x WXR_H RGB565 pixels: WXR_OK or below
 * 0, @fb then all background. The black borders come out light grey. */
int wxr_decode(struct wxr_work *w, const uint8_t *png, uint32_t n, uint16_t *fb);

/* the operator's place (a cross) and rings round it, into the picture.
 * @miles: rings in miles, else km. The rings' step in that unit, 0 none
 * drawn (the place is outside, or the view is too wide for any) */
int wxr_marks(const struct wxr_view *v, int32_t lat_e6, int32_t lon_e6, int miles, uint16_t *fb);

#endif
