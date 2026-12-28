/* The street map under the APRS map: the pure render. See aprs_map.h. */
#include <string.h>
#include "aprs_map.h"
#include "shackbox_map.h"

int aprs_map_pick(const struct sbx_mapinfo2 *infos, int n, int32_t lat_e6, int32_t lon_e6)
{
    if (!infos || n <= 0)
        return -1;
    return sbx_mapfile_pick2(infos, (uint32_t)n, lat_e6, lon_e6);
}

#define RGB(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

/* quiet, so that the stations and their calls stand out */
const uint16_t aprs_map_pal[APRS_MAP_COLOURS] = {
    RGB(14, 18, 26),                    /* the background */
    RGB(58, 66, 80),                    /* a minor road */
    RGB(140, 126, 84),                  /* a major road */
    RGB(200, 124, 52),                  /* a highway */
    RGB(44, 86, 150),                   /* water */
    RGB(70, 130, 200),                  /* the coast */
};

struct draw {
    const struct aprs_map_fb *fb;
    struct aprs_map_result *out;
};

static void put(const struct aprs_map_fb *fb, int x, int y, uint8_t c)
{
    if (x >= 0 && x < fb->w && y >= 0 && y < fb->h && fb->ix[y * fb->w + x] <= c)    /* a highway stays over a lane */
        fb->ix[y * fb->w + x] = c;
}

/* the reader's line callback: the clipped piece into the buffer, a highway
 * 3 pixels wide */
static void seg_cb(void *ctx, uint8_t kind, int16_t x0, int16_t y0, int16_t x1, int16_t y1)
{
    const struct aprs_map_fb *fb = ((const struct draw *)ctx)->fb;
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y1 - y0 : y0 - y1;
    int sx = x1 > x0 ? 1 : -1, sy = y1 > y0 ? 1 : -1, x = x0, y = y0, err = dx - dy;

    if (kind + 1 >= APRS_MAP_COLOURS)
        return;
    for (int i = dx > dy ? dx : dy; i >= 0; i--) {
        int e = 2 * err;

        put(fb, x, y, (uint8_t)(kind + 1));
        if (kind == SBX_MAP_HIGHWAY) {  /* thick across its way */
            put(fb, dx > dy ? x : x + 1, dx > dy ? y + 1 : y, (uint8_t)(kind + 1));
            put(fb, dx > dy ? x : x - 1, dx > dy ? y - 1 : y, (uint8_t)(kind + 1));
        }
        if (e > -dy) {
            err -= dy;
            x += sx;
        }
        if (e < dx) {
            err += dx;
            y += sy;
        }
    }
}

/* a bigger place's number is less; 0, of no stated size, comes last */
static int rank(uint8_t kind)
{
    return kind ? kind : 255;
}

/* the reader's name callback: the biggest places kept, the biggest first */
static void town_cb(void *ctx, uint8_t kind, int16_t x, int16_t y, const uint8_t *text, uint8_t len)
{
    struct aprs_map_result *o = ((const struct draw *)ctx)->out;
    int at = o->n_towns, k = 0;

    while (at > 0 && rank(o->town[at - 1].kind) > rank(kind))
        at--;
    if (at >= APRS_MAP_TOWNS || !len)
        return;
    if (o->n_towns < APRS_MAP_TOWNS)
        o->n_towns++;
    for (int i = o->n_towns - 1; i > at; i--)
        o->town[i] = o->town[i - 1];
    for (; k < len && k < (int)sizeof o->town[at].name - 1; k++)
        o->town[at].name[k] = (char)text[k];
    while (k > 0 && k < len && ((uint8_t)text[k] & 0xC0) == 0x80)    /* cut between letters (UTF-8) */
        k--;
    o->town[at].name[k] = 0;
    o->town[at].x = x;
    o->town[at].y = y;
    o->town[at].kind = kind;
}

static void set_credit(struct aprs_map_result *out, const struct sbx_mapinfo2 *info)
{
    int k = info->credit_len;

    if (k > (int)sizeof out->credit - 1)
        k = (int)sizeof out->credit - 1;
    if (k < 0)
        k = 0;
    memcpy(out->credit, info->credit, (size_t)k);
    out->credit[k] = 0;
    out->credit_len = k;
}

int aprs_map_draw(void *work, uint32_t work_len,
                  const struct sbx_mapsrc *srcs, const struct sbx_mapinfo2 *infos, int n,
                  int have, int32_t lat_e6, int32_t lon_e6, uint32_t m_per_px,
                  const struct aprs_map_fb *fb, struct aprs_map_result *out)
{
    struct draw d = { fb, out };
    int which, rc;

    memset(out, 0, sizeof *out);
    out->which = -1;
    memset(fb->ix, APRS_MAP_BG, (size_t)fb->w * (size_t)fb->h);
    if (!have || fb->w <= 0 || fb->h <= 0)
        return 0;                       /* no place: the dark background only */
    if (sbx_map_set_view(lat_e6, lon_e6, m_per_px, (uint16_t)fb->w, (uint16_t)fb->h))
        return 0;                       /* a scale out of range: keep the old window off */
    which = aprs_map_pick(infos, n, lat_e6, lon_e6);
    if (which < 0)
        return 0;                       /* no map for this place */
    rc = sbx_mapfile_draw_in(work, work_len, &srcs[which], &infos[which], &d,
                             seg_cb, town_cb, 0);
    out->which = which;
    out->has_map = 1;
    set_credit(out, &infos[which]);
    if (rc == -5)
        out->damaged = 1;
    return rc;
}

int aprs_map_moved(int fix0, int32_t lat0, int32_t lon0, uint32_t mpp0,
                   int fix, int32_t lat, int32_t lon, uint32_t mpp)
{
    int64_t a = (int64_t)lat - lat0, b = (int64_t)lon - lon0, d;

    if (!fix != !fix0 || mpp != mpp0)
        return 1;
    if (!fix)
        return 0;
    d = (a < 0 ? -a : a) > (b < 0 ? -b : b) ? a : b;
    if (d < 0)
        d = -d;
    return d * 11132 / 100000 >= (int64_t)mpp;  /* a millionth of a degree: 0.11132 m (of longitude: less) */
}
