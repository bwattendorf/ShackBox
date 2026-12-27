/* A stand-in for shackbox-modes' map file reader (shackbox_mapfile.h,
 * shackbox_map.h), which the simulator does not link: every file is "not a
 * map file" (-2), so the APRS page shows its radar without a street map, as
 * on a card with none. The radio's build has the real one (crates/mapfile);
 * test_aprs_map runs it on the PC. */
#include "shackbox_map.h"
#include "shackbox_mapfile.h"

int sbx_map_set_view(int32_t lat_e6, int32_t lon_e6, uint32_t m_per_px, uint16_t width, uint16_t height)
{
    (void)lat_e6;
    (void)lon_e6;
    return m_per_px && width && height ? 0 : -1;
}

int sbx_mapfile_open2(const struct sbx_mapsrc *src, struct sbx_mapinfo2 *info)
{
    (void)src;
    (void)info;
    return -2;
}

int sbx_mapfile_pick2(const struct sbx_mapinfo2 *infos, uint32_t n, int32_t lat_e6, int32_t lon_e6)
{
    (void)infos;
    (void)n;
    (void)lat_e6;
    (void)lon_e6;
    return -1;
}

int sbx_mapfile_draw_in(void *work, uint32_t work_len, const struct sbx_mapsrc *src, const struct sbx_mapinfo2 *info,
                        void *ctx, void (*segment)(void *ctx, uint8_t kind, int16_t x0, int16_t y0, int16_t x1, int16_t y1),
                        void (*label)(void *ctx, uint8_t kind, int16_t x, int16_t y, const uint8_t *text, uint8_t len),
                        struct sbx_mapstats *stats)
{
    (void)work;
    (void)work_len;
    (void)src;
    (void)info;
    (void)ctx;
    (void)segment;
    (void)label;
    (void)stats;
    return -2;
}
