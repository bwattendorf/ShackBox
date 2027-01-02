/* The receive-only apps' UTC to the ms: see rx_clock.h */
#include "rx_clock.h"
#include "timeset.h"

void rx_clock_start(struct rx_clock *c, uint32_t utc, uint32_t at_ms)
{
    c->off_ms = utc ? (int64_t)utc * 1000 - (int64_t)at_ms : 0;
    c->src = utc ? RX_T_SHACKBOX : RX_T_NONE;
}

int rx_clock_ms(struct rx_clock *c, const struct gps_state *g, uint32_t now_ms, uint64_t *utc_ms)
{
    uint32_t at = *(volatile const uint32_t *)&g->rmc_ms;
    uint32_t u = timeset_unix(g, now_ms);

    if (u && (int32_t)(now_ms - at) >= 0) {
        /* the RMC's own second, when it came: the time to the ms */
        uint32_t s = u - (now_ms - at) / 1000;

        c->off_ms = (int64_t)s * 1000 - (int64_t)at;
        c->src = RX_T_GPS;
    } else if (c->src == RX_T_GPS) {
        c->src = RX_T_HELD;
    } else if (c->src == RX_T_PC) {
        c->src = RX_T_PC_OLD;
    }
    if (c->src == RX_T_NONE) {
        *utc_ms = 0;
        return RX_T_NONE;
    }
    *utc_ms = (uint64_t)((int64_t)now_ms + c->off_ms);
    return c->src;
}

int rx_clock_pc(struct rx_clock *c, int64_t pc_unix_ms, uint32_t now_ms, uint64_t *utc_ms)
{
    c->off_ms = pc_unix_ms - (int64_t)now_ms;
    c->src = RX_T_PC;
    *utc_ms = (uint64_t)pc_unix_ms;
    return RX_T_PC;
}

uint32_t rx_clock_into(uint64_t utc_ms, uint32_t period_s)
{
    return period_s ? (uint32_t)(utc_ms % ((uint64_t)period_s * 1000u)) : 0;
}
