/* The logbook's time rule: see qso_time.h. */
#include "qso_time.h"
#include "qso_ntp.h"
#include "gps.h"
#include "timeset.h"
#include "utc_clock.h"
#include "FreeRTOS.h"
#include "task.h"

/* a Unix time into *date (YYYYMMDD) and *time (HHMMSS) */
static void fill(uint32_t unix_s, uint32_t *date, uint32_t *time)
{
    struct timeset_tm tm;

    timeset_civil(unix_s, &tm);
    if (date)
        *date = (uint32_t)(tm.year * 10000 + tm.month * 100 + tm.day);
    if (time)
        *time = (uint32_t)(tm.hh * 10000 + tm.mm * 100 + tm.ss);
}

int qso_time_pick(int g, uint32_t gps_unix, int n, uint32_t net_unix, uint32_t now_ms,
                  struct qso_time_hold *h, uint32_t *date, uint32_t *time, char *src)
{
    uint32_t u;
    char s;

    if (g && gps_unix) {
        u = gps_unix;
        s = 'G';
    } else if (n && net_unix) {
        u = net_unix;
        s = 'N';
    } else if (h && h->valid && now_ms - h->at_ms < QSO_TIME_HOLD_MS) {
        /* the last good time carried on by the tick (seconds only) */
        u = h->unix_s + (now_ms - h->at_ms) / 1000;
        if (src)
            *src = 'H';
        fill(u, date, time);
        return 1;                       /* a held read never moves the base */
    } else {
        if (date)
            *date = 0;
        if (time)
            *time = 0;
        if (src)
            *src = 'M';
        return 0;
    }
    /* a real fix (G or N): remember it so a later lost clock can be held */
    if (h) {
        h->unix_s = u;
        h->at_ms = now_ms;
        h->valid = 1;
    }
    if (src)
        *src = s;
    fill(u, date, time);
    return 1;
}

int qso_time_now(uint32_t *date, uint32_t *time, char *src)
{
    static struct qso_time_hold hold;
    uint32_t now = (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
    uint32_t gps_unix, net_unix, u;
    int r;
    uint32_t d, t;
    char s;

    gps_unix = timeset_unix(&gps, now);     /* 0 if the GPS time is not current */
    net_unix = qso_net_time(now);           /* 0 if there is no fresh network time */
    taskENTER_CRITICAL();
    r = qso_time_pick(gps_unix != 0, gps_unix, net_unix != 0, net_unix, now, &hold, &d, &t, &s);
    taskEXIT_CRITICAL();
    if (!r && (u = utc_clock_unix()) != 0) {    /* the clock chip's: H, "check time" */
        fill(u, &d, &t);
        s = 'H';
        r = 1;
    }
    if (date)
        *date = d;
    if (time)
        *time = t;
    if (src)
        *src = s;
    return r;
}
