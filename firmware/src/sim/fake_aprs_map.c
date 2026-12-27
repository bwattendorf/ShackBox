/* The street map behind the APRS radar (app/aprs_map.c): shackbox-modes'
 * map reader, which the simulator does not link. No map file here opens, so
 * the radar is drawn as on a card without one. */
#include "shackbox_map.h"
#include "shackbox_mapfile.h"

int sbx_map_set_view(int32_t lat_e6, int32_t lon_e6, uint32_t m_per_px, uint16_t width, uint16_t height)
{
    return 0;
}

int sbx_mapfile_open2(const struct sbx_mapsrc *src, struct sbx_mapinfo2 *info)
{
    return -1;
}

int sbx_mapfile_pick2(const struct sbx_mapinfo2 *infos, uint32_t n, int32_t lat_e6, int32_t lon_e6)
{
    return -1;
}

int sbx_mapfile_draw_in(void *work, uint32_t work_len,
                        const struct sbx_mapsrc *src, const struct sbx_mapinfo2 *info, void *ctx,
                        void (*segment)(void *ctx, uint8_t kind, int16_t x0, int16_t y0, int16_t x1, int16_t y1),
                        void (*label)(void *ctx, uint8_t kind, int16_t x, int16_t y, const uint8_t *text, uint8_t len),
                        struct sbx_mapstats *stats)
{
    return -1;
}
