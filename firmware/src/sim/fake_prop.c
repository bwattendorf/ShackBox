/* The screen simulator's stand-in for crates/propagation's C interface
 * (shackbox_prop.h, sbx_prop_*): the real one is Rust (SBX_MODES_LIB), not
 * linked into the simulator, so sim/fake_prop.c gives PROP.BIN's page a
 * believable band-by-hour pattern to draw. Integer only, deterministic, no
 * network, nothing keyed. It is NOT the real model and never built for the
 * radio (the sim's own .c files alone); it only has to make a sensible
 * picture for tools/test_sim_apps.py. The real estimate runs on the radio
 * from the Rust crate. */
#include <stdint.h>
#include <string.h>
#include "shackbox_prop.h"

static const struct {
    const char *name;
    uint32_t khz;
} BANDS[] = {
    { "160m", 1900 }, { "80m", 3700 }, { "60m", 5350 }, { "40m", 7100 }, { "30m", 10125 },
    { "20m", 14100 }, { "17m", 18100 }, { "15m", 21100 }, { "12m", 24900 }, { "10m", 28300 },
};
#define NB ((int)(sizeof BANDS / sizeof BANDS[0]))

static int up(int c)
{
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

int sbx_prop_grid_valid(const char *grid)
{
    int n;

    if (!grid)
        return 0;
    n = (int)strlen(grid);
    if (n != 4 && n != 6)
        return 0;
    if (up(grid[0]) < 'A' || up(grid[0]) > 'R' || up(grid[1]) < 'A' || up(grid[1]) > 'R')
        return 0;
    if (grid[2] < '0' || grid[2] > '9' || grid[3] < '0' || grid[3] > '9')
        return 0;
    if (n == 6 && (up(grid[4]) < 'A' || up(grid[4]) > 'X' || up(grid[5]) < 'A' || up(grid[5]) > 'X'))
        return 0;
    return 1;
}

/* a crude "sun factor" 0..100 from the UTC hour, peaking near the middle
 * of the day; enough to make low bands open at night and high bands by day */
static int sun(uint32_t utc)
{
    int h = (int)(utc / 3600u % 24u);
    int d = h - 12;

    if (d < 0)
        d = -d;
    d = 100 - d * 100 / 7;              /* 100 at noon, 0 by ~07/19 */
    return d < 0 ? 0 : d;
}

static void window(uint16_t sfi_x10, uint16_t kp_x10, uint32_t utc, uint32_t *muf, uint32_t *luf, int *day)
{
    int sf = sun(utc);
    int sfi = sfi_x10 / 10;
    uint32_t night = 8000, peak = 16000 + (uint32_t)(sfi > 60 ? sfi - 60 : 0) * 70u;

    *muf = night + (peak - night) * (uint32_t)sf / 100u;
    if (kp_x10 > 30)
        *muf -= *muf / 10u;            /* a storm trims it */
    *luf = (uint32_t)sf * 55u;         /* 0 at night, ~5.5 MHz at noon */
    *day = sf > 0;
}

int sbx_prop_estimate(const char *grid_a, const char *grid_b, uint16_t sfi_x10,
                      uint16_t kp_x10, uint32_t utc_secs, int long_path,
                      struct sbx_prop_est *out)
{
    uint32_t muf, luf;
    int day;

    (void)long_path;
    if (!out)
        return SBX_PROP_BAD_ARG;
    if (!sbx_prop_grid_valid(grid_a) || !sbx_prop_grid_valid(grid_b))
        return SBX_PROP_BAD_GRID;
    window(sfi_x10, kp_x10, utc_secs, &muf, &luf, &day);
    out->dist_km = 5000;
    out->hops = 2;
    out->muf_khz = muf;
    out->luf_khz = luf;
    out->fof2_khz = 6000 + (uint32_t)sun(utc_secs) * 60u;
    out->ssn = sfi_x10 > 637 ? (sfi_x10 / 10 - 64) : 0;
    out->day = (uint32_t)day;
    return 0;
}

int sbx_prop_band_count(void)
{
    return NB;
}

const char *sbx_prop_band_name(int i)
{
    return i >= 0 && i < NB ? BANDS[i].name : "";
}

uint32_t sbx_prop_band_khz(int i)
{
    return i >= 0 && i < NB ? BANDS[i].khz : 0;
}

int sbx_prop_band_state(const char *grid_a, const char *grid_b, uint16_t sfi_x10,
                        uint16_t kp_x10, uint32_t utc_secs, int long_path, int band)
{
    uint32_t muf, luf, khz;
    int day;

    (void)long_path;
    if (band < 0 || band >= NB)
        return SBX_PROP_BAD_ARG;
    if (!sbx_prop_grid_valid(grid_a) || !sbx_prop_grid_valid(grid_b))
        return SBX_PROP_BAD_GRID;
    window(sfi_x10, kp_x10, utc_secs, &muf, &luf, &day);
    khz = BANDS[band].khz;
    if (khz > muf)
        return SBX_PROP_CLOSED;
    if (khz < luf)
        return SBX_PROP_ABSORBED;
    return SBX_PROP_OPEN;
}

int sbx_prop_band_open_mask(const char *grid_a, const char *grid_b, uint16_t sfi_x10,
                            uint16_t kp_x10, uint16_t doy, uint32_t *masks, int len)
{
    (void)doy;
    if (!masks || len < NB)
        return SBX_PROP_BAD_ARG;
    if (!sbx_prop_grid_valid(grid_a) || !sbx_prop_grid_valid(grid_b))
        return SBX_PROP_BAD_GRID;
    for (int b = 0; b < NB; b++) {
        masks[b] = 0;
        for (int h = 0; h < 24; h++)
            if (sbx_prop_band_state(grid_a, grid_b, sfi_x10, kp_x10, (uint32_t)h * 3600u, 0, b) == SBX_PROP_OPEN)
                masks[b] |= 1u << h;
    }
    return NB;
}
