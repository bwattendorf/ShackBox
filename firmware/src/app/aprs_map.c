/* Street map behind the APRS radar: the pure render. See aprs_map.h. */
#include <string.h>
#include "aprs_map.h"
#include "shackbox_map.h"

int aprs_map_pick(const struct sbx_mapinfo2 *infos, int n, int32_t lat_e6, int32_t lon_e6)
{
    if (!infos || n <= 0)
        return -1;
    return sbx_mapfile_pick2(infos, (uint32_t)n, lat_e6, lon_e6);
}

/* the reader's line callback: draw the clipped screen piece into the buffer */
static void seg_cb(void *ctx, uint8_t kind, int16_t x0, int16_t y0, int16_t x1, int16_t y1)
{
    const struct map_fb *fb = ctx;

    map_draw_map_seg(fb, kind, x0, y0, x1, y1);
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
                  int fix, int32_t lat_e6, int32_t lon_e6, uint32_t m_per_px,
                  const struct map_fb *fb, struct aprs_map_result *out)
{
    int which, rc;

    memset(out, 0, sizeof *out);
    out->which = -1;
    map_draw_clear(fb, MAP_C_BG);
    if (!fix || fb->w <= 0 || fb->h <= 0)
        return 0;                       /* no place: the dark background only */
    if (sbx_map_set_view(lat_e6, lon_e6, m_per_px, (uint16_t)fb->w, (uint16_t)fb->h))
        return 0;                       /* a scale out of range: keep the old window off */
    which = aprs_map_pick(infos, n, lat_e6, lon_e6);
    if (which < 0)
        return 0;                       /* no map for this place */
    rc = sbx_mapfile_draw_in(work, work_len, &srcs[which], &infos[which], (void *)fb,
                             seg_cb, 0, 0);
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
