/* The clock's UTC offset, Manual or Auto (GPS): see tz_clock.h */
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "gps.h"
#include "settings.h"
#include "timeset.h"
#include "tz.h"
#include "tz_clock.h"

static struct tz_auto st;               /* RAM only: never saved, logged or sent */

int tz_clock_auto(void)
{
    struct settings s;

    settings_get(&s);
    return s.utc_auto == 1;
}

void tz_clock_set_auto(int on)
{
    struct settings s;

    settings_get(&s);
    s.utc_auto = on ? 1 : 0;
    settings_set(&s);
}

/* Auto: a step with the GPS as it is now */
static void step(void)
{
    uint32_t now = (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;  /* as gps.c's */
    struct tz_now n = { 0 };

    n.fix = gps.on && gps.fix;
    n.lat_e6 = gps.lat_e6;
    n.lon_e6 = gps.lon_e6;
    n.time_ok = timeset_ok(&gps, now);
    n.y = gps.year, n.mo = gps.month, n.d = gps.day;
    n.hh = gps.hh, n.mm = gps.mm;
    n.now_ms = now;
    taskENTER_CRITICAL();               /* the pages and the hotspot's task both ask */
    tz_auto_step(&st, &n);
    taskEXIT_CRITICAL();
}

static struct tz_auto copy(void)
{
    struct tz_auto a;

    taskENTER_CRITICAL();
    a = st;
    taskEXIT_CRITICAL();
    return a;
}

int tz_clock_known(void)
{
    if (!tz_clock_auto())
        return 1;
    step();
    return copy().have != 0;
}

int tz_clock_offset_q(void)
{
    struct settings s;
    struct tz_auto a;

    settings_get(&s);
    if (s.utc_auto != 1)
        return s.utc_offset_q;
    step();
    a = copy();
    return tz_use_q(&a, 1, s.utc_offset_q);
}

void tz_clock_zone(char *out, int size)
{
    struct tz_auto a;

    if (!tz_clock_auto()) {             /* Manual: the position is not looked at */
        format(out, size, "- (Manual)");
        return;
    }
    step();
    a = copy();
    tz_text(out, size, &a);
}

/* "-5", "+5:30", "+12:45" */
static void short_offset(char *out, int size, int q)
{
    int m = q < 0 ? -q * 15 : q * 15;

    if (m % 60)
        format(out, size, "%c%d:%02d", q < 0 ? '-' : '+', m / 60, m % 60);
    else
        format(out, size, "%c%d", q < 0 ? '-' : '+', m / 60);
}

void tz_clock_short(char *out, int size)
{
    struct settings s;
    struct tz_auto a;
    char o[8];
    const char *city;

    settings_get(&s);
    if (s.utc_auto != 1) {
        short_offset(o, sizeof o, s.utc_offset_q);
        format(out, size, "manual UTC%s", o);
        return;
    }
    step();
    a = copy();
    if (!a.have) {
        format(out, size, "auto: no fix yet");
        return;
    }
    short_offset(o, sizeof o, a.offset_q);
    if (a.zone < 0) {
        format(out, size, "auto %s sea (approx.)", o);
        return;
    }
    city = tz_zones[a.zone].name;       /* the part after the last '/' */
    for (const char *p = city; *p; p++)
        if (*p == '/')
            city = p + 1;
    format(out, size, "auto %s %s", o, city);
}
