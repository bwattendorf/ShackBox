/* SET > Time Set's lines (timeset.c): the GPS's time (drivers/gps.h)
 * and that alone, with the UTC offset for the local time. A page that may
 * also show the GPS's earlier time or the clock chip's asks utc_clock.h;
 * what needs the right time asks here.
 * Made apart from LVGL so the host tests check them. */
#ifndef TIMESET_H
#define TIMESET_H

#include <stdint.h>
#include "gps.h"

#define TIMESET_STALE_MS 3000           /* the time not heard for that long: unknown (gps_utc_minutes) */

/* 1: @g's time is current at @now (ms, the GPS task's clock) */
int timeset_ok(const struct gps_state *g, uint32_t now);
/* the UTC date "2026-12-15", the UTC time "12:34:56", the local time with
 * @offset_q quarter hours "07:34:56", with " -1d" / " +1d" when its date
 * is not UTC's; "--" when the time is not current */
void timeset_date(char *out, int size, const struct gps_state *g, uint32_t now);
void timeset_utc(char *out, int size, const struct gps_state *g, uint32_t now);
void timeset_local(char *out, int size, const struct gps_state *g, uint32_t now, int offset_q);
/* the GPS's UTC at @now as Unix seconds (its last RMC's time and the ms
 * since it came), 0 when the time is not current (timeset_ok) */
uint32_t timeset_unix(const struct gps_state *g, uint32_t now);
/* a UTC date and time as Unix seconds (1970..2105), 0 for one that is
 * not a date */
uint32_t timeset_unix_of(int year, int month, int day, int hh, int mm, int ss);
/* Unix seconds back to the UTC date and time */
struct timeset_tm {
    int year, month, day, hh, mm, ss;
};
void timeset_civil(uint32_t unix_s, struct timeset_tm *t);
/* where the clock is: "GPS off", "waiting for the GPS", "lost 12 s ago",
 * "from the GPS" */
void timeset_sync(char *out, int size, const struct gps_state *g, uint32_t now);

#endif
