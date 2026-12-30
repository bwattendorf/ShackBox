/* The screen simulator's stand-in for shackbox-modes' HamClock feed
 * (include/shackbox_hamclock.h): the world map's feed hands it stations
 * (app/hc_feed.c); the simulator has no web server to read them back, so
 * they are counted and dropped. The caller's memory only carries a tag, so
 * a work not made (or done) is refused as the library refuses it. */
#include <stdint.h>
#include <string.h>
#include "shackbox_hamclock.h"
#include "hc_feed.h"

#define TAG 0x31434846u                 /* "FHC1" */

static int spots;

/* hc_feed.h's lock: the simulator runs one thread, nothing to lock */
int hc_lock(void)
{
    return 1;
}

void hc_unlock(void)
{
}

static int ok(void *work)
{
    uint32_t t;

    if (!work)
        return 0;
    memcpy(&t, work, 4);
    return t == TAG;
}

uint32_t sbx_hamclock_work_size(void)
{
    return 8;
}

int sbx_hamclock_work_init(void *mem, uint32_t len)
{
    uint32_t t = TAG;

    if (!mem)
        return -1;
    if (len < sbx_hamclock_work_size())
        return -2;
    memcpy(mem, &t, 4);
    spots = 0;
    return 0;
}

void sbx_hamclock_work_done(void *work)
{
    if (ok(work))
        memset(work, 0, 4);
}

void sbx_hamclock_clear_in(void *work)
{
    if (ok(work))
        spots = 0;
}

int sbx_hamclock_count_in(void *work)
{
    return ok(work) ? spots : SBX_HC_BAD_WORK;
}

void sbx_hamclock_expire_in(void *work, uint32_t now, uint32_t max_age)
{
    (void)work;
    (void)now;
    (void)max_age;
}

int sbx_hamclock_spot_in(void *work, const char *call, int src, int fix, const char *grid, int32_t lat_e6,
                         int32_t lon_e6, const char *mode, uint32_t khz, int snr, uint32_t now)
{
    (void)src, (void)fix, (void)grid, (void)lat_e6, (void)lon_e6, (void)mode, (void)khz, (void)snr, (void)now;
    if (!ok(work))
        return SBX_HC_BAD_WORK;
    if (!call || !call[0])
        return -1;
    spots++;
    return 0;
}

int sbx_hamclock_solar_file_in(void *work, int kind, const uint8_t *buf, uint32_t len)
{
    (void)kind, (void)buf, (void)len;
    return ok(work) ? -1 : SBX_HC_BAD_WORK;
}

void sbx_hamclock_solar_clear_in(void *work)
{
    (void)work;
}

int sbx_hamclock_solar_get_in(void *work, struct sbx_hamclock_solar *out)
{
    (void)out;
    return ok(work) ? -1 : SBX_HC_BAD_WORK;
}

int sbx_hamclock_json_in(void *work, uint32_t now, uint32_t utc, int has_own, int32_t own_lat_e6,
                         int32_t own_lon_e6, const char *grid, uint32_t hz, const char *mode, char *out, uint32_t cap)
{
    (void)now, (void)utc, (void)has_own, (void)own_lat_e6, (void)own_lon_e6, (void)grid, (void)hz, (void)mode;
    (void)out, (void)cap;
    return ok(work) ? -1 : SBX_HC_BAD_WORK;
}

int sbx_hamclock_space_rec_in(void *work, const uint8_t *rec, uint32_t rec_len)
{
    (void)rec, (void)rec_len;
    return ok(work) ? -1 : SBX_HC_BAD_WORK;
}

int sbx_hamclock_space_kept_json_in(void *work, uint32_t utc, uint32_t now, int wx_why, char *out, uint32_t cap)
{
    (void)utc, (void)now, (void)wx_why, (void)out, (void)cap;
    return ok(work) ? -1 : SBX_HC_BAD_WORK;
}

void sbx_hamclock_hotspot_expire_in(void *work, uint32_t now, uint32_t max_age)
{
    (void)work, (void)now, (void)max_age;
}

int sbx_hamclock_hotspot_caller_in(void *work, const char *call, const char *mode, int dir, uint32_t tg,
                                   const char *room, int fix, const char *grid, int32_t lat_e6, int32_t lon_e6,
                                   uint32_t now)
{
    (void)mode, (void)dir, (void)tg, (void)room, (void)fix, (void)grid, (void)lat_e6, (void)lon_e6, (void)now;
    return !ok(work) ? SBX_HC_BAD_WORK : call && call[0] ? 0 : -1;
}

int sbx_hamclock_hotspot_json_in(void *work, uint32_t now, int on, const char *mode, uint32_t tg, const char *room,
                                 char *out, uint32_t cap)
{
    (void)now, (void)on, (void)mode, (void)tg, (void)room, (void)out, (void)cap;
    return ok(work) ? -1 : SBX_HC_BAD_WORK;
}
