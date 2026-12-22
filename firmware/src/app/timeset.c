/* SET > Time Set's lines: see timeset.h */
#include "lib.h"
#include "timeset.h"

int timeset_ok(const struct gps_state *g, uint32_t now)
{
    return g->on && g->time_ok && now - g->rmc_ms <= TIMESET_STALE_MS;
}

void timeset_date(char *out, int size, const struct gps_state *g, uint32_t now)
{
    if (timeset_ok(g, now))
        format(out, size, "%04d-%02d-%02d", g->year, g->month, g->day);
    else
        format(out, size, "--");
}

void timeset_utc(char *out, int size, const struct gps_state *g, uint32_t now)
{
    if (timeset_ok(g, now))
        format(out, size, "%02d:%02d:%02d", g->hh, g->mm, g->ss);
    else
        format(out, size, "--");
}

void timeset_local(char *out, int size, const struct gps_state *g, uint32_t now, int offset_q)
{
    int m;

    if (!timeset_ok(g, now)) {
        format(out, size, "--");
        return;
    }
    m = g->hh * 60 + g->mm + offset_q * 15;
    format(out, size, "%02d:%02d:%02d%s", (m + 1440) % 1440 / 60, (m + 1440) % 60, g->ss,
           m < 0 ? " -1d" : m >= 1440 ? " +1d" : "");
}

void timeset_sync(char *out, int size, const struct gps_state *g, uint32_t now)
{
    if (!g->on)
        format(out, size, "GPS off");
    else if (!g->time_ok)
        format(out, size, "waiting for the GPS");
    else if (!timeset_ok(g, now))
        format(out, size, "lost %u s ago", (unsigned)((now - g->rmc_ms) / 1000));
    else
        format(out, size, "from the GPS");
}

/* days since 1970-01-01 of a date in the proleptic Gregorian calendar
 * (eras of 400 years, the year taken from March so the leap day is last) */
static uint32_t days_of(int y, int m, int d)
{
    uint32_t yy = (uint32_t)(y - (m <= 2)), era = yy / 400, yoe = yy - era * 400;
    uint32_t doy = (153u * (uint32_t)(m > 2 ? m - 3 : m + 9) + 2) / 5 + (uint32_t)d - 1;
    uint32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;

    return era * 146097u + doe - 719468u;
}

uint32_t timeset_unix_of(int year, int month, int day, int hh, int mm, int ss)
{
    static const uint8_t mdays[12] = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);

    if (year < 1970 || year > 2105 || month < 1 || month > 12 || day < 1 || day > mdays[month - 1] ||
        (month == 2 && day == 29 && !leap) || hh < 0 || hh > 23 || mm < 0 || mm > 59 || ss < 0 || ss > 60)
        return 0;
    return days_of(year, month, day) * 86400u + (uint32_t)(hh * 3600 + mm * 60 + ss);
}

void timeset_civil(uint32_t unix_s, struct timeset_tm *t)
{
    uint32_t z = unix_s / 86400u + 719468u, s = unix_s % 86400u;
    uint32_t era = z / 146097u, doe = z - era * 146097u;
    uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    int m = (int)(mp < 10 ? mp + 3 : mp - 9);

    t->day = (int)(doy - (153 * mp + 2) / 5 + 1);
    t->month = m;
    t->year = (int)(yoe + era * 400) + (m <= 2);
    t->hh = (int)(s / 3600);
    t->mm = (int)(s / 60 % 60);
    t->ss = (int)(s % 60);
}

uint32_t timeset_unix(const struct gps_state *g, uint32_t now)
{
    uint32_t at, u;
    int y, mo, d, hh, mm, ss;

    do {                                /* the GPS task may write it meanwhile */
        at = g->rmc_ms;
        y = g->year, mo = g->month, d = g->day;
        hh = g->hh, mm = g->mm, ss = g->ss;
    } while (at != *(volatile const uint32_t *)&g->rmc_ms);
    if (!timeset_ok(g, now) || !(u = timeset_unix_of(y, mo, d, hh, mm, ss)))
        return 0;
    return u + (now - at) / 1000;
}
