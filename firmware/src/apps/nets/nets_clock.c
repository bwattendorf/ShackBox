/* The NETS app's clock: see nets_clock.h. */
#include "nets_clock.h"

void nets_clock_start(struct nets_clock *c, uint32_t utc, uint32_t at_ms)
{
    c->base_utc = utc;
    c->base_ms = at_ms;
    c->src = utc ? NETS_T_SHACKBOX : NETS_T_NONE;
}

int nets_clock_now(struct nets_clock *c, uint32_t gps_unix, uint32_t now_ms, uint32_t *utc)
{
    if (gps_unix) {
        c->base_utc = gps_unix;
        c->base_ms = now_ms;
        c->src = NETS_T_GPS;
        *utc = gps_unix;
        return NETS_T_GPS;
    }
    if (!c->base_utc) {
        *utc = 0;
        return NETS_T_NONE;
    }
    *utc = c->base_utc + (now_ms - c->base_ms) / 1000u;
    return c->src == NETS_T_GPS || c->src == NETS_T_HELD ? NETS_T_HELD : NETS_T_SHACKBOX;
}
