/* A station on a digital voice channel, for the scans: see dv_look.h */
#include "dv_look.h"
#include "dstar.h"
#include "m17.h"
#include "scanner_found.h"

#define NXDN_SACCHS 3                   /* as scanner_found.c: 1 in 64 passes its CRC by chance */

uint32_t dv_look_count(int mode)
{
    /* not scanner_found.h's calls: one for a whole call, and it may come
     * while the channel settles. Both count only within a call found */
    if (mode == RADIO_DV)
        return dstar_stats.voice;
    if (mode == RADIO_M17)              /* and a header with a good CRC: a packet has no more */
        return m17_stats.voice + m17_stats.lsfs;
    return scanner_found_count(mode);
}

/* how far a count went; one below the last began again from 0 (DMR's, with its decoder) */
static uint32_t went(uint32_t *last, uint32_t now)
{
    uint32_t d = now >= *last ? now - *last : now;

    *last = now;
    return d;
}

int dv_look_step(struct dv_look *l, uint32_t now, uint32_t hz, int mode, uint32_t count)
{
    uint32_t f;

    if (!l->known || hz != l->hz || mode != l->mode) {
        l->asked = !l->known;           /* the radio was here before the scan: what it receives goes on */
        l->known = 1;
        l->hz = hz;
        l->mode = mode;
        l->at = now;
        l->counting = l->open = 0;
    }
    l->anew = !l->asked && now - l->at >= DV_LOOK_ANEW_MS;
    l->asked |= l->anew;
    if (!l->counting) {                 /* may be the channel before's yet */
        l->count = count;
        l->moved = 0;
        l->counting = now - l->at >= DV_LOOK_FROM_MS;
        return 0;
    }
    f = went(&l->count, count);
    if (!l->open) {
        l->moved += f;
        if (l->moved < (mode == RADIO_NXDN48 || mode == RADIO_NXDN96 ? NXDN_SACCHS : 1))
            return 0;
        l->open = 1;
        l->seen = now;
    } else if (f) {
        l->seen = now;
    } else if (now - l->seen >= DV_LOOK_HOLD_MS) {
        l->open = 0;
        l->moved = 0;
    }
    return l->open;
}
