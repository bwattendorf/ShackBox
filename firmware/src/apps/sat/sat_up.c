/* A satellite's uplink: see sat_up.h */
#include "sat_up.h"

uint32_t sat_up_at(const struct sat_entry *e, int32_t moved, int32_t trim)
{
    int64_t d;

    if (!e->up.hz)
        return 0;
    if (!e->up.half_hz)
        return e->up.hz;                /* FM: a channel, wherever the dial is */
    d = (e->up.inv ? -(int64_t)moved : moved) + trim;
    if (d < -(int64_t)e->up.half_hz || d > (int64_t)e->up.half_hz)
        return 0;
    return (uint32_t)(e->up.hz + d);
}

int sat_up_mode(const struct sat_entry *e)
{
    if (e->up.inv && e->mode == SAT_MODE_USB)
        return SAT_MODE_LSB;
    if (e->up.inv && e->mode == SAT_MODE_LSB)
        return SAT_MODE_USB;
    return e->mode;
}

uint32_t sat_up_room(const struct sat_entry *e)
{
    /* 30 ppm: over any orbit's Doppler (8 km/s is 27); FM 8 kHz each way, SSB 3 */
    return e->up.half_hz + e->up.hz / 1000000 * 30 + (e->up.half_hz ? 3000 : 8000);
}
