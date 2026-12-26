/* The clock's UTC offset for every page that shows local time: SET > Time
 * Set's own (Manual, the default) or, with UTC Offset Mode: Auto (GPS),
 * the time zone and its daylight saving from the GPS position (tz.h).
 * In Manual nothing here looks at the position. Any task. */
#ifndef TZ_CLOCK_H
#define TZ_CLOCK_H

int tz_clock_auto(void);                /* 1: UTC Offset Mode is Auto (GPS) */
void tz_clock_set_auto(int on);         /* ... set (saved with the settings) */
/* the offset to use now, quarter hours: Manual's, or Auto's once a fix
 * has given a zone (Manual's until then) */
int tz_clock_offset_q(void);
/* 1: that offset is the operator's own or from a fix; 0: Auto, no fix yet */
int tz_clock_known(void);
/* Auto's pick for SET > Time Set: "America/New_York DST", "Sea UTC-3
 * (approx.)", "waiting for a GPS fix"; in Manual "- (Manual)" */
void tz_clock_zone(char *out, int size);
/* the CLOCK page's short line: "auto -5 New_York", "auto +5:30 Kolkata",
 * "auto -3 sea (approx.)", "auto: no fix yet", "manual UTC-5" */
void tz_clock_short(char *out, int size);

#endif
