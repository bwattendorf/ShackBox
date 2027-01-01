/* MENU > TOOLS > DMM: what the readings make (dmm_stat.c), apart from
 * the network, the card and LVGL so the host tests check them
 * (tests/test_dmm_stat.c): the minimum, maximum and mean since RESET,
 * the trend of the last two minutes, the alarm's limits and the log's
 * CSV rows. Values are nano-units of a family's base unit (dmm_line.h);
 * a reading of another family (the meter's knob turned) starts the
 * figures and the trend again, and an alarm set for one family is quiet
 * for the others. */
#ifndef DMM_STAT_H
#define DMM_STAT_H

#include <stdint.h>
#include "dmm_line.h"
#include "sd_paths.h"

#define DMM_POLL_MS   500               /* a question to the bridge */
#define DMM_STALE_MS  3000              /* no good answer that long: stale */
#define DMM_TREND_N   240               /* points: 2 minutes, one a poll */

struct dmm_stats {
    uint8_t fam;
    uint32_t n;                         /* readings counted (OL ones not) */
    int64_t min, max, mean, rem;        /* @rem: the mean's remainder, so it does not drift */
};
void dmm_stats_reset(struct dmm_stats *s);
void dmm_stats_put(struct dmm_stats *s, int fam, int64_t nano);

/* the trend: a point a poll, DMM_GAP where none came */
struct dmm_trend {
    int64_t v[DMM_TREND_N];
    uint16_t w, n;                      /* next to write; points held */
    uint8_t fam;
};
void dmm_trend_reset(struct dmm_trend *t);
void dmm_trend_put(struct dmm_trend *t, int fam, int64_t nano);
/* the points, oldest first, into @out (@max): their count */
int dmm_trend_get(const struct dmm_trend *t, int64_t *out, int max);
/* the lowest and highest of @n points, gaps aside: 0 if there are none */
int dmm_trend_range(const int64_t *v, int n, int64_t *lo, int64_t *hi);

/* the alarm: a high and a low limit (each may be off) for one family */
enum { DMM_AL_LOW = -1, DMM_AL_IN = 0, DMM_AL_HIGH = 1 };
struct dmm_alarm {
    uint8_t on;
    uint8_t fam;                        /* the limits' family */
    uint8_t have_hi, have_lo;
    int8_t state;                       /* DMM_AL_* */
    int64_t hi, lo;
};
/* a reading against the limits: DMM_AL_HIGH or DMM_AL_LOW when it has
 * just gone out (an event: say so), else 0. Out above @hi (an OL too) or
 * below @lo; back in only 0.5 % inside the limit, so a reading on the
 * limit does not ring each time. */
int dmm_alarm_check(struct dmm_alarm *a, int fam, int64_t nano, int ol);
/* the MAIN dial's step for a limit near @ref: about a hundredth of it,
 * a power of ten (10^-3 of the base unit near zero) */
int64_t dmm_step(int64_t ref);

/* the log: \IC-705\DMM\yyyymmdd.CSV (8.3 names: the date alone), UTC
 * date from the GPS; NOTIME.CSV while it has none */
#define DMM_CSV_HEAD "utc,uptime_s,value,unit,fn,flags,meter\r\n"
void dmm_csv_name(char *out, int year, int month, int day);   /* 13 bytes; year 0: no time */
/* "2026-12-16T12:34:56Z,812,12.345,V,VDC,AUTO;HOLD,OW18E\r\n" (@utc
 * "" when not known): its length, or 0 if it did not fit */
int dmm_csv_row(char *out, int size, const char *utc, uint32_t up_s, const struct dmm_reading *r);

#endif
