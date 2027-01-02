/* UTC for what must be on time: see ontime.h */
#include "FreeRTOS.h"
#include "task.h"
#include "gps.h"
#include "lib.h"
#include "ontime.h"
#include "remote.h"

#define DAY_MS 86400000
#define Y_MIN  2000
#define Y_MAX  2099

/* -------------------------------------------------------------- the rule */

/* days from 1970-01-01 to a date of Y_MIN..Y_MAX, -1 for one that is not
 * (as timeset.c's: this file is in every program, timeset.c is not) */
static int32_t days_of(int y, int m, int d)
{
    static const uint8_t mdays[12] = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    uint32_t yy, era, yoe, doy, doe;

    if (y < Y_MIN || y > Y_MAX || m < 1 || m > 12 || d < 1 || d > mdays[m - 1] ||
        (m == 2 && d == 29 && (y % 4 != 0 || (y % 100 == 0 && y % 400 != 0))))
        return -1;
    yy = (uint32_t)(y - (m <= 2)), era = yy / 400, yoe = yy - era * 400;
    doy = (153u * (uint32_t)(m > 2 ? m - 3 : m + 9) + 2) / 5 + (uint32_t)d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int32_t)(era * 146097u + doe - 719468u);
}

struct civil {
    int year, month, day, hh, mm, ss, ms;
};

/* @unix_ms back to its date and time (as timeset_civil) */
static void civil_of(int64_t unix_ms, struct civil *c)
{
    uint32_t s = (uint32_t)(unix_ms / 1000), z = s / 86400u + 719468u, t = s % 86400u;
    uint32_t era = z / 146097u, doe = z - era * 146097u;
    uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    int m = (int)(mp < 10 ? mp + 3 : mp - 9);

    c->day = (int)(doy - (153 * mp + 2) / 5 + 1);
    c->month = m;
    c->year = (int)(yoe + era * 400) + (m <= 2);
    c->hh = (int)(t / 3600);
    c->mm = (int)(t / 60 % 60);
    c->ss = (int)(t % 60);
    c->ms = (int)(unix_ms % 1000);
}

/* @n digits at @s as a number: 0, or -1 */
static int digits(const char *s, int n, int *v)
{
    *v = 0;
    for (int i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9')
            return -1;
        *v = *v * 10 + s[i] - '0';
    }
    return 0;
}

int ontime_parse(const char *date, const char *time, int64_t *unix_ms)
{
    int y, mo, d, hh, mm, ss, ms = 0, n = 0;
    int32_t days;

    if (strlen(date) != 10 || date[4] != '-' || date[7] != '-' || digits(date, 4, &y) ||
        digits(date + 5, 2, &mo) || digits(date + 8, 2, &d))
        return -1;
    if (strlen(time) < 8 || time[2] != ':' || time[5] != ':' || digits(time, 2, &hh) ||
        digits(time + 3, 2, &mm) || digits(time + 6, 2, &ss))
        return -1;
    if (time[8]) {                      /* the second's fraction: 1 to 3 digits */
        if (time[8] != '.' || !time[9])
            return -1;
        for (; time[9 + n]; n++) {
            if (n >= 3 || time[9 + n] < '0' || time[9 + n] > '9')
                return -1;
            ms = ms * 10 + time[9 + n] - '0';
        }
        for (; n < 3; n++)
            ms *= 10;
    }
    if (hh > 23 || mm > 59 || ss > 59 || (days = days_of(y, mo, d)) < 0)
        return -1;
    *unix_ms = ((int64_t)days * 86400 + hh * 3600 + mm * 60 + ss) * 1000 + ms;
    return 0;
}

int ontime_pc_hold(struct ontime_pc *p, int64_t unix_ms, int64_t oldest_ms, uint32_t now_ms)
{
    p->held = 0;
    if (unix_ms < oldest_ms)
        return ONTIME_EARLY;
    p->held_unix_ms = unix_ms;
    p->held_at_ms = now_ms;
    p->held = 1;
    return ONTIME_OK;
}

int ontime_pc_use(struct ontime_pc *p, uint32_t rt_ms, uint32_t now_ms)
{
    int held = p->held && now_ms - p->held_at_ms <= ONTIME_HELD_MS;

    p->held = 0;                        /* one "use" a "set", whatever comes of it */
    if (!held)
        return ONTIME_NOT_HELD;
    if (rt_ms > ONTIME_RT_MAX_MS)
        return ONTIME_SLOW;
    /* the PC read its clock, then the line took between nothing and the
     * whole round trip to be run here: half of it, give or take that half */
    p->unix_ms = p->held_unix_ms + rt_ms / 2;
    p->at_ms = p->held_at_ms;
    p->err_ms = (uint16_t)(rt_ms / 2 + ONTIME_STEP_MS);
    p->have = 1;
    return ONTIME_OK;
}

int ontime_pc_now(struct ontime_pc *p, uint32_t limit_ms, uint32_t now_ms, int64_t *unix_ms, uint32_t *age_ms)
{
    uint32_t age = now_ms - p->at_ms;

    if (p->held && now_ms - p->held_at_ms > ONTIME_HELD_MS)
        p->held = 0;
    if (p->have && age >= ONTIME_KEEP_MS)
        p->have = 0;                    /* for good: not young again when the tick's count comes round */
    if (!p->have || age > limit_ms)
        return 0;
    *unix_ms = p->unix_ms + age;
    *age_ms = age;
    return 1;
}

enum ontime_src ontime_rule(const struct ontime_gps *g, struct ontime_pc *p, uint32_t now_ms, struct ontime *o)
{
    uint32_t age = now_ms - g->at_ms;
    int64_t pc;

    memset(o, 0, sizeof *o);
    o->day_ms = -1;
    if (g->ok && age <= ONTIME_GPS_MS && g->hh >= 0 && g->hh <= 23 && g->mm >= 0 && g->mm <= 59 &&
        g->ss >= 0 && g->ss <= 60) {
        uint32_t s = (uint32_t)((g->hh * 60 + g->mm) * 60 + g->ss);
        int32_t days = days_of(g->year, g->month, g->day);

        o->day_ms = (int32_t)((s * 1000u + age) % DAY_MS);      /* as ft8_utc_ms had it */
        if (days >= 0)
            o->unix_ms = ((int64_t)days * 86400 + s) * 1000 + age;
        return o->src = ONTIME_GPS;
    }
    if (ontime_pc_now(p, ONTIME_PC_MS, now_ms, &pc, &age)) {
        o->unix_ms = pc;
        o->day_ms = (int32_t)(pc % DAY_MS);
        o->age_s = age / 1000;
        o->err_ms = p->err_ms + ONTIME_DRIFT_MS(age);
        return o->src = ONTIME_PC;
    }
    o->pc_old = p->have;                /* given and still kept: too old for a slot */
    return o->src = ONTIME_NONE;
}

/* ------------------------------------------------------------- the radio */

static struct ontime_pc pc;             /* under a critical section */

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;  /* as gps.c's */
}

static void gps_copy(struct ontime_gps *g)
{
    const volatile struct gps_state *v = &gps;     /* the GPS task writes it */

    do {
        g->at_ms = v->rmc_ms;
        g->ok = v->on && v->time_ok;
        g->year = v->year, g->month = v->month, g->day = v->day;
        g->hh = v->hh, g->mm = v->mm, g->ss = v->ss;
    } while (g->at_ms != v->rmc_ms);
}

/* the rule now, and (@p not 0) the PC's time as it is kept */
static void rule_now(struct ontime *o, struct ontime_pc *p, uint32_t *at)
{
    struct ontime_gps g;
    uint32_t now;

    gps_copy(&g);
    now = now_ms();                     /* after the copy: never earlier than its RMC */
    taskENTER_CRITICAL();
    ontime_rule(&g, &pc, now, o);
    if (p)
        *p = pc;
    taskEXIT_CRITICAL();
    if (at)
        *at = now;
}

enum ontime_src ontime_get(struct ontime *o)
{
    rule_now(o, 0, 0);
    return o->src;
}

int32_t ontime_day_ms(void)
{
    struct ontime o;

    ontime_get(&o);
    return o.day_ms;
}

int64_t ontime_unix_ms(void)
{
    struct ontime o;

    return ontime_get(&o) && o.unix_ms ? o.unix_ms : -1;
}

uint32_t ontime_unix(void)
{
    struct ontime o;

    return ontime_get(&o) ? (uint32_t)(o.unix_ms / 1000) : 0;
}

int ontime_pc(uint32_t *unix_s, uint32_t *age_s)
{
    uint32_t now = now_ms(), age;
    int64_t u;
    int r;

    taskENTER_CRITICAL();
    r = ontime_pc_now(&pc, ONTIME_KEEP_MS, now, &u, &age);
    taskEXIT_CRITICAL();
    if (!r)
        return 0;
    *unix_s = (uint32_t)(u / 1000);
    *age_s = age / 1000;
    return 1;
}

int ontime_pc_peek(struct ontime_pc *p)
{
    *p = pc;
    return pc.have;
}

int ontime_pc_put(const struct ontime_pc *p)
{
    int r = 0;

    taskENTER_CRITICAL();
    if (!pc.have && !pc.held) {
        pc = *p;
        r = 1;
    }
    taskEXIT_CRITICAL();
    return r;
}

void ontime_poll(void)
{
    uint32_t now = now_ms(), age;
    int64_t u;

    if (!pc.have && !pc.held)           /* nearly always: nothing to grow old */
        return;
    taskENTER_CRITICAL();
    ontime_pc_now(&pc, 0, now, &u, &age);
    taskEXIT_CRITICAL();
}

/* No PC's time from before this firmware was built is taken (a day less):
 * its __DATE__, "Jan  1 2027" (as the clock chip's own rule does) */
static int64_t oldest_ms(void)
{
#ifdef ONTIME_FLOOR
    return (int64_t)ONTIME_FLOOR * 1000;    /* the tests' */
#else
    static const char built[] = __DATE__, names[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    int m = 0;
    int32_t days;

    while (m < 11 && memcmp(names + 3 * m, built, 3))
        m++;
    days = days_of((built[7] - '0') * 1000 + (built[8] - '0') * 100 + (built[9] - '0') * 10 + built[10] - '0',
                   m + 1, (built[4] == ' ' ? 0 : built[4] - '0') * 10 + built[5] - '0');
    return days < 1 ? 0 : (int64_t)(days - 1) * DAY_MS;
#endif
}

/* ----------------------------------------------------------- the console */

static void say_utc(int64_t unix_ms)
{
    struct civil c;

    civil_of(unix_ms, &c);
    say("%04d-%02d-%02d %02d:%02d:%02d.%03d UTC", c.year, c.month, c.day, c.hh, c.mm, c.ss, c.ms);
}

/* "time": what the slots run on now, and the PC's beside the GPS's */
static void report(void)
{
    struct ontime_pc p;
    struct ontime o;
    uint32_t now;

    rule_now(&o, &p, &now);
    say("time: ");
    if (o.src == ONTIME_NONE)
        say("none");
    else if (o.unix_ms)
        say_utc(o.unix_ms);
    else
        say("%02d:%02d:%02d.%03d UTC (no date)", (int)(o.day_ms / 3600000), (int)(o.day_ms / 60000 % 60),
            (int)(o.day_ms / 1000 % 60), (int)(o.day_ms % 1000));
    if (o.src == ONTIME_GPS)
        say(", from the GPS\n");
    else if (o.src == ONTIME_PC)
        say(", from the PC, %u min old, within %u ms\n", (unsigned)(o.age_s / 60), (unsigned)o.err_ms);
    else if (o.pc_old)
        say(": the PC's is %u min old, too old for the slots (%u min at most): send it again\n",
            (unsigned)((now - p.at_ms) / 60000), (unsigned)(ONTIME_PC_MS / 60000));
    else
        say(": no GPS time, and no PC's (tools/ic705_update.py --time, over the USB cable)\n");
    if (o.src == ONTIME_GPS && o.unix_ms && p.have) {
        /* both: how far the tick took the PC's from the GPS's */
        int64_t d = p.unix_ms + (now - p.at_ms) - o.unix_ms;

        say("  the PC's, %u min old: %s%u ms from the GPS's\n", (unsigned)((now - p.at_ms) / 60000),
            d < 0 ? "-" : "+", (unsigned)(d < 0 ? -d : d));
    }
}

int ontime_cmd(int argc, char **argv)
{
    uint32_t now = now_ms();            /* when the line was run: "set"'s moment */
    int r;

    if (argc == 0) {
        report();
        return CMD_OK;
    }
    if (!same_text(argv[0], "set") && !same_text(argv[0], "use") && !same_text(argv[0], "clear"))
        return CMD_USAGE;
    if (!remote_local()) {              /* the network console, the web page: anyone there could move the slots */
        say("time %s: on the USB console only\n", argv[0]);
        return CMD_OK;
    }
    if (same_text(argv[0], "set") && argc == 3) {
        int64_t t;

        if (ontime_parse(argv[1], argv[2], &t)) {
            say("time set: not a UTC date and time (as 2027-01-01 12:34:56.789)\n");
            return CMD_OK;
        }
        taskENTER_CRITICAL();
        r = ontime_pc_hold(&pc, t, oldest_ms(), now);
        taskEXIT_CRITICAL();
        if (r != ONTIME_OK) {
            say("time set: refused: that is before this firmware was built (is the PC's clock set?)\n");
            return CMD_OK;
        }
        say("time: held, ");
        say_utc(t);
        say("; \"time use MS\" puts it to use\n");
    } else if (same_text(argv[0], "use") && argc == 2) {
        int ok;
        uint32_t rt = parse_number(argv[1], 10, &ok);

        if (!ok)
            return CMD_USAGE;
        taskENTER_CRITICAL();
        r = ontime_pc_use(&pc, rt, now);
        taskEXIT_CRITICAL();
        if (r == ONTIME_NOT_HELD) {
            say("time use: nothing held (\"time set\" first, then this within %u s)\n", ONTIME_HELD_MS / 1000);
        } else if (r == ONTIME_SLOW) {
            say("time use: refused: a round trip of %u ms is too slow to be right to 0.2 s (%u at most)\n",
                (unsigned)rt, ONTIME_RT_MAX_MS);
        } else {
            say("time use: ok\n");
            report();
        }
    } else if (same_text(argv[0], "clear") && argc == 1) {
        taskENTER_CRITICAL();
        memset(&pc, 0, sizeof pc);
        taskEXIT_CRITICAL();
        say("time: the PC's forgotten\n");
    } else {
        return CMD_USAGE;
    }
    return CMD_OK;
}
