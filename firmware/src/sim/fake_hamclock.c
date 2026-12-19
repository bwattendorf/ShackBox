/* The screen simulator's stand-in for shackbox-modes' HamClock feed
 * (include/shackbox_hamclock.h): the world map's feed hands it stations
 * (app/hc_feed.c); the simulator has no web server to read them back, so
 * they are counted and dropped. */
#include <stdint.h>
#include "shackbox_hamclock.h"

static int spots;

void sbx_hamclock_clear(void)
{
    spots = 0;
}

int sbx_hamclock_count(void)
{
    return spots;
}

void sbx_hamclock_expire(uint32_t now, uint32_t max_age)
{
    (void)now;
    (void)max_age;
}

int sbx_hamclock_spot(const char *call, int src, int fix, const char *grid, int32_t lat_e6, int32_t lon_e6,
                      const char *mode, uint32_t khz, int snr, uint32_t now)
{
    (void)src, (void)fix, (void)grid, (void)lat_e6, (void)lon_e6, (void)mode, (void)khz, (void)snr, (void)now;
    if (!call || !call[0])
        return -1;
    spots++;
    return 0;
}

int sbx_hamclock_solar_file(int kind, const uint8_t *buf, uint32_t len)
{
    (void)kind, (void)buf, (void)len;
    return -1;
}

void sbx_hamclock_solar_clear(void)
{
}

int sbx_hamclock_solar_get(struct sbx_hamclock_solar *out)
{
    (void)out;
    return -1;
}

int sbx_hamclock_json(uint32_t now, uint32_t utc, int has_own, int32_t own_lat_e6, int32_t own_lon_e6,
                      const char *grid, uint32_t hz, const char *mode, char *out, uint32_t cap)
{
    (void)now, (void)utc, (void)has_own, (void)own_lat_e6, (void)own_lon_e6, (void)grid, (void)hz, (void)mode;
    (void)out, (void)cap;
    return -1;
}
