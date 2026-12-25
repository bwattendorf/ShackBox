/* The NETS app's clock (nets_clock.c): an app has no clock of its own, so
 * it starts from ShackBox's UTC in the hand-over (handover.h) and takes
 * the GPS's time once the receiver has it again, as the HamClock app does.
 * Pure (the caller passes the GPS's UTC and a ms clock), so
 * tests/test_nets.c checks it. */
#ifndef NETS_CLOCK_H
#define NETS_CLOCK_H

#include <stdint.h>

enum {
    NETS_T_NONE,                        /* no time known */
    NETS_T_SHACKBOX,                    /* from the hand-over, counted on */
    NETS_T_HELD,                        /* from the GPS once, counted on since */
    NETS_T_GPS,                         /* the GPS's, now */
};

struct nets_clock {
    uint32_t base_utc, base_ms;
    int src;
};

/* start from ShackBox's @utc (0 none) at @at_ms */
void nets_clock_start(struct nets_clock *c, uint32_t utc, uint32_t at_ms);
/* the UTC now into *@utc (Unix seconds, 0 none), the source returned:
 * @gps_unix is the GPS's UTC (0 when it is not current), @now_ms a ms
 * clock. With a current GPS time the clock is set to it; else it is
 * counted on from the last time known; else none. */
int nets_clock_now(struct nets_clock *c, uint32_t gps_unix, uint32_t now_ms, uint32_t *utc);

#endif
