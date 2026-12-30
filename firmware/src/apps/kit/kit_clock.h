/* UTC for a card app (docs/MAKE_AN_APP.md), for a mode that works in time
 * slots:
 *
 *     uint64_t ms;
 *
 *     if (kit_clock(&ms) == KIT_CLOCK_GPS)
 *         second = ms / 1000 % 60;
 *
 * ms is Unix time in milliseconds. At the start it is ShackBox's own clock,
 * right to a few seconds; when the GPS has the time, right to about 0.1 s.
 * From any task. */
#ifndef KIT_CLOCK_H
#define KIT_CLOCK_H

#include <stdint.h>

enum {
    KIT_CLOCK_NONE,                     /* no time known: *utc_ms is 0 */
    KIT_CLOCK_SHACKBOX,                 /* the radio's clock: a few seconds off */
    KIT_CLOCK_GPS,
    KIT_CLOCK_HELD,                     /* the GPS lost it: its last time, running on */
};

int kit_clock(uint64_t *utc_ms);        /* KIT_CLOCK_* */

#endif
