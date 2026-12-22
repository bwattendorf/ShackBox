/* The HamClock app's clock (hc_clock.c): UTC for the map, the sun, the
 * moon and the LOOKUP ages. The radio has no clock chip; in ShackBox the
 * time is the GPS's. An app starts with nothing, so it begins from the
 * UTC ShackBox passed in the hand-over (lib/handover.h; a few seconds
 * behind, the time BOOT.BIN took to load the app), and takes the GPS's as
 * soon as its own GPS has the time; if the GPS loses it later, the last
 * GPS time runs on. Pure: no RTOS, no LVGL, so the host test runs it. */
#ifndef HC_CLOCK_H
#define HC_CLOCK_H

#include <stdint.h>
#include "gps.h"

enum {
    HC_T_NONE,                          /* no time at all */
    HC_T_SHACKBOX,                      /* ShackBox's at the hand-over, running on */
    HC_T_GPS,                           /* the GPS's, current */
    HC_T_HELD,                          /* the GPS's, lost since: running on */
};

struct hc_clock {
    uint32_t base_utc;                  /* Unix seconds at @base_ms; 0 none */
    uint32_t base_ms;
    int base_src;                       /* HC_T_SHACKBOX or HC_T_GPS */
};

/* start @c from ShackBox's @utc (0: not known) at @at_ms (the same ms
 * clock the GPS's rmc_ms and hc_clock_now use) */
void hc_clock_start(struct hc_clock *c, uint32_t utc, uint32_t at_ms);
/* the time at @now_ms into *@utc: the GPS's when current (and @c follows
 * it), else @c running on; HC_T_* (HC_T_NONE: *@utc 0) */
int hc_clock_now(struct hc_clock *c, const struct gps_state *g, uint32_t now_ms, uint32_t *utc);

#endif
