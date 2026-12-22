/* The HamClock app's clock: see hc_clock.h */
#include "hc_clock.h"
#include "timeset.h"

void hc_clock_start(struct hc_clock *c, uint32_t utc, uint32_t at_ms)
{
    c->base_utc = utc;
    c->base_ms = at_ms;
    c->base_src = HC_T_SHACKBOX;
}

int hc_clock_now(struct hc_clock *c, const struct gps_state *g, uint32_t now_ms, uint32_t *utc)
{
    uint32_t u = timeset_unix(g, now_ms);

    if (u) {
        c->base_utc = u;
        c->base_ms = now_ms;
        c->base_src = HC_T_GPS;
        *utc = u;
        return HC_T_GPS;
    }
    if (!c->base_utc) {
        *utc = 0;
        return HC_T_NONE;
    }
    *utc = c->base_utc + (now_ms - c->base_ms) / 1000;
    return c->base_src == HC_T_GPS ? HC_T_HELD : HC_T_SHACKBOX;
}
