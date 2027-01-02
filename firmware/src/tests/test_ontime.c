/* UTC for what must be on time (rtos/ontime.c), on a stand-in GPS and the
 * host's tick:
 *
 * - the GPS's time, while it is current, is what FT8 (ft8_utc_ms), the
 *   satellites (civil.c's days) and the logbook (timeset_unix) had from it,
 *   to the ms; nothing else gives a time when the PC gave none;
 * - the PC's time: held by "set", not used before "use"; used with half the
 *   round trip added; a round trip over 400 ms, a "use" without a "set", one
 *   that comes too late, a date from before the firmware: refused, and what
 *   was in use stays;
 * - fresh for 2 hours for the slots, then none and "too old"; kept 12 hours
 *   for the clocks, then forgotten for good, also when the tick's count
 *   comes round and nobody asked meanwhile;
 * - the GPS always wins: it returns and is used at once, whatever the PC's
 *   says; it goes and the PC's is used again while fresh;
 * - the console: "set", "use" and "clear" on the USB console only, refused
 *   on another link with nothing changed; bad input changes nothing;
 * - the network's time (ontime_net_give): before the PC's for the slots
 *   while it is good for them (its error at its start, 2 hours), else the
 *   PC's, else none; for the clocks before any PC's for 6 hours, then the
 *   younger; a worse answer does not take a better one's place; no change to
 *   and fro between two answers; a date that can not be; the two apart: one
 *   line in the log; never set from a console;
 * - the pages' words (app/ontime_ui.h): "PC time, 12 min old" while the
 *   PC's is in use, "PC time too old" after it, nothing with the GPS's.
 * Dates and times made up. */
#include "host.h"
#include "../rtos/ontime.c"
#include "ontime_ui.h"
#include "civil.h"
#include "ft8_slot.h"
#include "timeset.h"

struct gps_state gps;
static int local = 1;                   /* the command came over the USB cable */

int remote_local(void) { return local; }

/* the log's lines, counted (host.c has the quiet one) */
static int host_log_count;
void log_write(enum log_level level, const char *tag, const char *fmt, ...)
{
    (void)level; (void)tag; (void)fmt;
    host_log_count++;
}

int same_text(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return 0;
    return *a == *b;
}

uint32_t parse_number(const char *s, int base, int *ok)
{
    uint32_t v = 0;
    int n = 0;

    for (; *s; s++, n++) {
        if (*s < '0' || *s > '9' || base != 10 || n >= 9) {
            *ok = 0;
            return 0;
        }
        v = v * 10 + (uint32_t)(*s - '0');
    }
    *ok = n > 0;
    return v;
}

#define H (60u * 60u * 1000u)
static struct ontime_pc no_net;         /* none came */

static int64_t ms_of(int y, int mo, int d, int hh, int mm, int ss, int ms)
{
    return (int64_t)timeset_unix_of(y, mo, d, hh, mm, ss) * 1000 + ms;
}

/* the GPS's sentence: this date and time, heard @ago ms before now */
static void gps_says(int y, int mo, int d, int hh, int mm, int ss, uint32_t ago)
{
    gps.on = gps.time_ok = 1;
    gps.year = y, gps.month = mo, gps.day = d;
    gps.hh = hh, gps.mm = mm, gps.ss = ss;
    gps.rmc_ms = host_rtos_ticks - ago;
}

static void power_on(void)
{
    memset(&gps, 0, sizeof gps);
    memset(&pc, 0, sizeof pc);
    memset(&net, 0, sizeof net);
    host_rtos_ticks = 5000;
    local = 1;
}

/* a console line: its words; what the command returned */
static int line(const char *a, const char *b, const char *c)
{
    char w[3][40];
    char *argv[4] = { w[0], w[1], w[2], "" };
    int argc = (a != 0) + (b != 0) + (c != 0);

    format(w[0], sizeof w[0], "%s", a ? a : "");
    format(w[1], sizeof w[1], "%s", b ? b : "");
    format(w[2], sizeof w[2], "%s", c ? c : "");
    host_text_clear();
    return ontime_cmd(argc, argv);
}

/* the PC gives @date @time over USB, its round trip @rt ms */
static void pc_gives(const char *date, const char *time, const char *rt)
{
    CHECK_EQ(line("set", date, time), CMD_OK);
    CHECK(host_text_has("time: held, "));
    CHECK_EQ(line("use", rt, 0), CMD_OK);
    CHECK(host_text_has("time use: ok"));
}

/* -------------------------------------------------- the GPS's, as before */

static void test_gps_as_before(void)
{
    static const int tod[][3] = { { 0, 0, 0 }, { 12, 34, 56 }, { 23, 59, 59 }, { 23, 59, 60 }, { 7, 0, 1 } };
    static const uint32_t ago[] = { 0, 1, 250, 999, 1000, 2999, 3000 };
    struct ontime o;

    power_on();
    CHECK_EQ(ontime_get(&o), ONTIME_NONE);      /* no GPS, no PC: none, as it was */
    CHECK_EQ(o.day_ms, -1);
    CHECK_EQ(ontime_day_ms(), -1);
    CHECK_EQ(ontime_unix_ms(), -1);
    CHECK_EQ(ontime_unix(), 0u);
    CHECK(!o.pc_old);
    for (unsigned i = 0; i < sizeof tod / sizeof tod[0]; i++)
        for (unsigned k = 0; k < sizeof ago / sizeof ago[0]; k++) {
            uint32_t now = host_rtos_ticks;
            int64_t sat;

            gps_says(2026, 12, 31, tod[i][0], tod[i][1], tod[i][2], ago[k]);
            CHECK_EQ(ontime_get(&o), ONTIME_GPS);
            /* FT8's, JS8's and WSPR's slots */
            CHECK_EQ(o.day_ms, ft8_utc_ms(gps.hh, gps.mm, gps.ss, gps.rmc_ms, now));
            CHECK_EQ(ontime_day_ms(), o.day_ms);
            /* the satellites' (apps/sat/sat_trk.c's utc_now as it was) */
            sat = (sat_days_from_civil(gps.year, gps.month, gps.day) * 86400LL + gps.hh * 3600 + gps.mm * 60 +
                   gps.ss) * 1000LL + (int32_t)(now - gps.rmc_ms);
            CHECK_EQ(o.unix_ms, sat);
            CHECK_EQ(ontime_unix_ms(), sat);
            /* POTA's, through the logbook's rule (timeset_unix) */
            CHECK_EQ(ontime_unix(), timeset_unix(&gps, now));
            CHECK_EQ(o.age_s, 0u);
        }
    gps_says(2026, 12, 31, 12, 0, 0, ONTIME_GPS_MS + 1);    /* not heard for over 3 s: none */
    CHECK_EQ(ontime_get(&o), ONTIME_NONE);
    CHECK_EQ(ft8_utc_ms(gps.hh, gps.mm, gps.ss, gps.rmc_ms, host_rtos_ticks), -1);
    gps_says(2026, 12, 31, 12, 0, 0, 0);
    gps.time_ok = 0;                    /* the receiver's own count, before a satellite told it */
    CHECK_EQ(ontime_day_ms(), -1);
    gps.time_ok = 1, gps.on = 0;
    CHECK_EQ(ontime_day_ms(), -1);
    gps.on = 1;
    gps.rmc_ms = host_rtos_ticks + 1;   /* an RMC after "now": not a time yet */
    CHECK_EQ(ontime_day_ms(), -1);
    gps_says(2026, 12, 31, 25, 0, 0, 0);    /* not a time of day: as ft8_utc_ms */
    CHECK_EQ(ontime_day_ms(), -1);
    gps_says(2026, 0, 0, 12, 0, 1, 500);    /* a time of day without a date: the slots go, nothing dated */
    CHECK_EQ(ontime_get(&o), ONTIME_GPS);
    CHECK_EQ(o.day_ms, 12 * 3600000 + 1500);
    CHECK_EQ(ontime_unix_ms(), -1);
    CHECK_EQ(ontime_unix(), 0u);
}

/* ------------------------------------------------------------- the rule */

static void test_parse(void)
{
    static const char *const bad[][2] = {
        { "2027-13-01", "12:00:00" }, { "2027-00-10", "12:00:00" }, { "2027-02-29", "12:00:00" },
        { "2027-04-31", "12:00:00" }, { "1999-12-31", "12:00:00" }, { "2100-01-01", "00:00:00" },
        { "27-01-01", "12:00:00" },   { "2027/01/01", "12:00:00" }, { "2027-01-01x", "12:00:00" },
        { "2027-1-01", "12:00:00" },  { "2027-01-01", "24:00:00" }, { "2027-01-01", "12:60:00" },
        { "2027-01-01", "12:00:60" }, { "2027-01-01", "12:00" },    { "2027-01-01", "12-00-00" },
        { "2027-01-01", "12:00:00." }, { "2027-01-01", "12:00:00.1234" }, { "2027-01-01", "12:00:00,5" },
        { "2027-01-01", "12:00:00.5x" }, { "2027-01-01", "1a:00:00" }, { "", "" }, { "2027-01-01", "" },
        { "-027-01-01", "12:00:00" }, { "2027-01-01", "12:00:0-" },
    };
    int64_t t = 7;

    CHECK_EQ(ontime_parse("2027-01-01", "12:34:56", &t), 0);
    CHECK_EQ(t, ms_of(2027, 1, 1, 12, 34, 56, 0));
    CHECK_EQ(ontime_parse("2027-01-01", "12:34:56.789", &t), 0);
    CHECK_EQ(t, ms_of(2027, 1, 1, 12, 34, 56, 789));
    CHECK_EQ(ontime_parse("2027-01-01", "12:34:56.5", &t), 0);     /* tenths, hundredths */
    CHECK_EQ(t, ms_of(2027, 1, 1, 12, 34, 56, 500));
    CHECK_EQ(ontime_parse("2027-01-01", "12:34:56.05", &t), 0);
    CHECK_EQ(t, ms_of(2027, 1, 1, 12, 34, 56, 50));
    CHECK_EQ(ontime_parse("2028-02-29", "23:59:59.999", &t), 0);   /* a leap year's day */
    CHECK_EQ(t, ms_of(2028, 2, 29, 23, 59, 59, 999));
    CHECK_EQ(ontime_parse("2000-01-01", "00:00:00", &t), 0);
    CHECK_EQ(ontime_parse("2099-12-31", "23:59:59", &t), 0);
    CHECK_EQ(t, ms_of(2099, 12, 31, 23, 59, 59, 0));
    t = 7;
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(ontime_parse(bad[i][0], bad[i][1], &t), -1);
        CHECK_EQ(t, 7);                 /* nothing written */
    }
}

static void test_pc_rule(void)
{
    struct ontime_gps g = { 0 };
    struct ontime_pc p;
    struct ontime o;
    int64_t t0 = ms_of(2027, 1, 1, 12, 0, 0, 250), u = 0;
    uint32_t at = 100000, age = 0;

    memset(&p, 0, sizeof p);
    /* "use" with nothing held */
    CHECK_EQ(ontime_pc_use(&p, 10, at), ONTIME_NOT_HELD);
    CHECK(!p.have);
    /* held is not used */
    CHECK_EQ(ontime_pc_hold(&p, t0, 0, at), ONTIME_OK);
    CHECK_EQ(ontime_rule(&g, &no_net, &p, at + 20, &o), ONTIME_NONE);
    CHECK(!o.pc_old);
    /* put to use: half the round trip added, its half and the step the error */
    CHECK_EQ(ontime_pc_use(&p, 100, at + 110), ONTIME_OK);
    CHECK_EQ(ontime_rule(&g, &no_net, &p, at + 110, &o), ONTIME_PC);
    CHECK_EQ(o.unix_ms, t0 + 50 + 110);
    CHECK_EQ(o.day_ms, 12 * 3600000 + 250 + 50 + 110);
    CHECK_EQ(o.age_s, 0u);
    CHECK_EQ(o.err_ms, 50u + ONTIME_STEP_MS);
    /* one "use" a "set" */
    CHECK_EQ(ontime_pc_use(&p, 100, at + 120), ONTIME_NOT_HELD);
    CHECK(p.have);
    /* it runs on by the tick; past midnight the day's ms start again */
    CHECK_EQ(ontime_rule(&g, &no_net, &p, at + 30 * 60000u, &o), ONTIME_PC);
    CHECK_EQ(o.unix_ms, t0 + 50 + 30 * 60000);
    CHECK_EQ(o.age_s, 1800u);
    CHECK_EQ(o.err_ms, 50u + ONTIME_STEP_MS + 180u);    /* 100 ppm of half an hour */
    /* fresh to the last ms of the 2 hours, and right to a second until then */
    CHECK_EQ(ontime_rule(&g, &no_net, &p, at + ONTIME_PC_MS, &o), ONTIME_PC);
    CHECK(o.err_ms <= ONTIME_WORST_MS);
    CHECK_EQ(o.age_s, 7200u);
    /* then none for the slots, and said to be too old */
    CHECK_EQ(ontime_rule(&g, &no_net, &p, at + ONTIME_PC_MS + 1, &o), ONTIME_NONE);
    CHECK_EQ(o.day_ms, -1);
    CHECK_EQ(o.unix_ms, 0);
    CHECK(o.pc_old);
    /* the clocks have it for 12 hours */
    CHECK(ontime_pc_now(&p, ONTIME_KEEP_MS, at + ONTIME_KEEP_MS - 1, &u, &age));
    CHECK_EQ(u, t0 + 50 + ONTIME_KEEP_MS - 1);
    CHECK_EQ(age, ONTIME_KEEP_MS - 1);
    CHECK(p.have);
    /* then forgotten, for good: the tick's count coming round does not bring it back */
    CHECK(!ontime_pc_now(&p, ONTIME_KEEP_MS, at + ONTIME_KEEP_MS, &u, &age));
    CHECK(!p.have);
    CHECK_EQ(ontime_rule(&g, &no_net, &p, at + 5, &o), ONTIME_NONE);     /* 2^32 ms on: "5 ms old" */
    CHECK(!o.pc_old);

    /* the worst round trip taken, and one ms more */
    CHECK_EQ(ontime_pc_hold(&p, t0, 0, at), ONTIME_OK);
    CHECK_EQ(ontime_pc_use(&p, ONTIME_RT_MAX_MS, at + 500), ONTIME_OK);
    CHECK_EQ(p.err_ms, ONTIME_RT_MAX_MS / 2 + ONTIME_STEP_MS);
    CHECK_EQ(ontime_pc_hold(&p, t0 + 777777, 0, at + 1000), ONTIME_OK);
    CHECK_EQ(ontime_pc_use(&p, ONTIME_RT_MAX_MS + 1, at + 1500), ONTIME_SLOW);
    CHECK_EQ(ontime_rule(&g, &no_net, &p, at + 2000, &o), ONTIME_PC);    /* what was in use stays */
    CHECK_EQ(o.unix_ms, t0 + ONTIME_RT_MAX_MS / 2 + 2000);
    CHECK_EQ(ontime_pc_use(&p, 10, at + 1600), ONTIME_NOT_HELD);    /* and the slow one is gone */
    /* a "use" that comes too late */
    CHECK_EQ(ontime_pc_hold(&p, t0 + 777777, 0, at + 3000), ONTIME_OK);
    CHECK_EQ(ontime_pc_use(&p, 10, at + 3000 + ONTIME_HELD_MS + 1), ONTIME_NOT_HELD);
    CHECK_EQ(ontime_pc_hold(&p, t0 + 777777, 0, at + 3000), ONTIME_OK);
    CHECK(!ontime_pc_now(&p, 0, at + 3000 + ONTIME_HELD_MS + 1, &u, &age));    /* ... dropped by the poll too */
    CHECK(!p.held);
    CHECK_EQ(ontime_pc_use(&p, 10, at + 3000), ONTIME_NOT_HELD);    /* 2^32 ms on */
    /* a date from before the firmware was built: nothing held, the one in use stays */
    CHECK_EQ(ontime_pc_hold(&p, t0 - 1, t0, at + 4000), ONTIME_EARLY);
    CHECK_EQ(ontime_pc_use(&p, 10, at + 4010), ONTIME_NOT_HELD);
    CHECK_EQ(ontime_rule(&g, &no_net, &p, at + 5000, &o), ONTIME_PC);
    CHECK_EQ(o.unix_ms, t0 + ONTIME_RT_MAX_MS / 2 + 5000);
    CHECK_EQ(ontime_pc_hold(&p, t0, t0, at + 4000), ONTIME_OK);     /* the day itself is taken */
}

static void test_gps_wins(void)
{
    struct ontime o;
    int64_t t0 = ms_of(2027, 1, 1, 12, 0, 0, 0);

    power_on();
    pc_gives("2027-01-01", "12:00:00.000", "20");
    host_rtos_ticks += 60000;
    CHECK_EQ(ontime_get(&o), ONTIME_PC);
    CHECK_EQ(o.unix_ms, t0 + 10 + 60000);
    /* the GPS has a time, 7 s from the PC's: it is the GPS's at once */
    gps_says(2027, 1, 1, 12, 1, 7, 100);
    CHECK_EQ(ontime_get(&o), ONTIME_GPS);
    CHECK_EQ(o.unix_ms, ms_of(2027, 1, 1, 12, 1, 7, 100));
    CHECK_EQ(ontime_day_ms(), 12 * 3600000 + 67100);
    CHECK_EQ(o.age_s, 0u);
    /* ... and for as long as its sentences come */
    host_rtos_ticks += ONTIME_GPS_MS - 100;
    CHECK_EQ(ontime_get(&o), ONTIME_GPS);
    /* it goes: the PC's again, as the PC gave it (the GPS's has not moved it) */
    host_rtos_ticks += 1;
    CHECK_EQ(ontime_get(&o), ONTIME_PC);
    CHECK_EQ(o.unix_ms, t0 + 10 + 60000 + ONTIME_GPS_MS - 100 + 1);
    /* the GPS switched off: the same */
    gps_says(2027, 1, 1, 12, 2, 0, 0);
    CHECK_EQ(ontime_get(&o), ONTIME_GPS);
    gps.on = 0;
    CHECK_EQ(ontime_get(&o), ONTIME_PC);
    /* the PC's too old, the GPS back: the GPS's, and nothing is "too old" */
    host_rtos_ticks += ONTIME_PC_MS;
    CHECK_EQ(ontime_get(&o), ONTIME_NONE);
    CHECK(o.pc_old);
    gps_says(2027, 1, 1, 14, 5, 0, 0);
    CHECK_EQ(ontime_get(&o), ONTIME_GPS);
    CHECK(!o.pc_old);
}

/* ---------------------------------------------------------- the console */

static void test_console(void)
{
    struct ontime o;
    uint32_t u = 0, age = 0;

    power_on();
    CHECK_EQ(line(0, 0, 0), CMD_OK);
    CHECK(host_text_has("time: none: no GPS time, and no PC's"));
    /* held, not used */
    CHECK_EQ(line("set", "2027-01-01", "12:00:00.250"), CMD_OK);
    CHECK(host_text_has("time: held, 2027-01-01 12:00:00.250 UTC"));
    CHECK_EQ(ontime_day_ms(), -1);
    CHECK(!ontime_pc(&u, &age));
    host_rtos_ticks += 30;
    CHECK_EQ(line("use", "100", 0), CMD_OK);
    CHECK(host_text_has("time use: ok"));
    CHECK(host_text_has("time: 2027-01-01 12:00:00.330 UTC, from the PC, 0 min old, within 52 ms"));
    CHECK_EQ(ontime_day_ms(), 12 * 3600000 + 330);
    CHECK_EQ(ontime_unix_ms(), ms_of(2027, 1, 1, 12, 0, 0, 330));
    CHECK_EQ(ontime_unix(), timeset_unix_of(2027, 1, 1, 12, 0, 0));
    CHECK(ontime_pc(&u, &age));
    CHECK_EQ(u, timeset_unix_of(2027, 1, 1, 12, 0, 0));
    CHECK_EQ(age, 0u);
    /* 12 minutes on */
    host_rtos_ticks += 12 * 60000;
    CHECK_EQ(line(0, 0, 0), CMD_OK);
    CHECK(host_text_has("time: 2027-01-01 12:12:00.330 UTC, from the PC, 12 min old, within 124 ms"));
    CHECK_EQ(ontime_get(&o), ONTIME_PC);
    CHECK_EQ(o.age_s, 720u);
    /* the GPS beside it: its time, and how far the PC's is from it */
    gps_says(2027, 1, 1, 12, 12, 0, 0);
    CHECK_EQ(line(0, 0, 0), CMD_OK);
    CHECK(host_text_has("time: 2027-01-01 12:12:00.000 UTC, from the GPS"));
    CHECK(host_text_has("the PC's, 12 min old: +330 ms from the GPS's"));
    gps_says(2027, 1, 1, 12, 12, 1, 0);
    CHECK_EQ(line(0, 0, 0), CMD_OK);
    CHECK(host_text_has("the PC's, 12 min old: -670 ms from the GPS's"));
    gps.on = 0;
    /* too old for the slots: said, with its age */
    host_rtos_ticks += ONTIME_PC_MS;
    CHECK_EQ(line(0, 0, 0), CMD_OK);
    CHECK(host_text_has("time: none: the PC's is 132 min old, too old for the slots (120 min at most): send it again"));
    CHECK(ontime_pc(&u, &age));         /* the clocks still have it */
    CHECK_EQ(age, 132u * 60u);
    /* forgotten */
    CHECK_EQ(line("clear", 0, 0), CMD_OK);
    CHECK(host_text_has("time: the PC's forgotten"));
    CHECK(!ontime_pc(&u, &age));
    CHECK_EQ(line(0, 0, 0), CMD_OK);
    CHECK(host_text_has("time: none: no GPS time, and no PC's"));
}

static void test_other_links(void)
{
    uint32_t u = 0, age = 0;

    power_on();
    /* the network console, the web page: nothing taken */
    local = 0;
    CHECK_EQ(line("set", "2027-01-01", "12:00:00.000"), CMD_OK);
    CHECK(host_text_has("time set: on the USB console only"));
    CHECK(!pc.held);
    local = 1;
    CHECK_EQ(line("use", "10", 0), CMD_OK);
    CHECK(host_text_has("time use: nothing held"));
    CHECK_EQ(ontime_day_ms(), -1);
    /* held over USB: not put to use from the network */
    CHECK_EQ(line("set", "2027-01-01", "12:00:00.000"), CMD_OK);
    local = 0;
    CHECK_EQ(line("use", "10", 0), CMD_OK);
    CHECK(host_text_has("time use: on the USB console only"));
    CHECK_EQ(ontime_day_ms(), -1);
    CHECK(pc.held);
    local = 1;
    CHECK_EQ(line("use", "10", 0), CMD_OK);
    CHECK(host_text_has("time use: ok"));
    CHECK_EQ(ontime_day_ms(), 12 * 3600000 + 5);
    /* in use: not forgotten, not replaced from the network; read there all the same */
    local = 0;
    CHECK_EQ(line("clear", 0, 0), CMD_OK);
    CHECK(host_text_has("time clear: on the USB console only"));
    CHECK_EQ(line("set", "2031-05-05", "01:02:03"), CMD_OK);
    CHECK(host_text_has("time set: on the USB console only"));
    CHECK(ontime_pc(&u, &age));
    CHECK_EQ(u, timeset_unix_of(2027, 1, 1, 12, 0, 0));
    CHECK_EQ(line(0, 0, 0), CMD_OK);
    CHECK(host_text_has("from the PC, 0 min old"));
    CHECK_EQ(line("bogus", 0, 0), CMD_USAGE);   /* not a word of it: the usage, on any link */
}

static void test_bad_input(void)
{
    power_on();
    CHECK_EQ(line("set", "2027-01-01", 0), CMD_USAGE);      /* no time */
    CHECK_EQ(line("set", 0, 0), CMD_USAGE);
    CHECK_EQ(line("use", 0, 0), CMD_USAGE);
    CHECK_EQ(line("clear", "now", 0), CMD_USAGE);
    CHECK_EQ(line("now", 0, 0), CMD_USAGE);
    CHECK_EQ(line("set", "2027-02-30", "12:00:00"), CMD_OK);
    CHECK(host_text_has("time set: not a UTC date and time"));
    CHECK(!pc.held);
    CHECK_EQ(line("set", "tomorrow", "noon"), CMD_OK);
    CHECK(host_text_has("time set: not a UTC date and time"));
    /* the PC's clock never set (2026-12-21 is before this test's firmware, ONTIME_FLOOR) */
    CHECK_EQ(line("set", "2026-12-21", "23:59:59.999"), CMD_OK);
    CHECK(host_text_has("time set: refused: that is before this firmware was built"));
    CHECK(!pc.held);
    CHECK_EQ(line("set", "2026-12-22", "00:00:00"), CMD_OK);
    CHECK(host_text_has("time: held, 2026-12-22 00:00:00.000 UTC"));
    /* "use": not a number; too slow a round trip */
    CHECK_EQ(line("use", "fast", 0), CMD_USAGE);
    CHECK(pc.held);
    CHECK_EQ(line("use", "401", 0), CMD_OK);
    CHECK(host_text_has("time use: refused: a round trip of 401 ms is too slow to be right to 0.2 s (400 at most)"));
    CHECK(!pc.held && !pc.have);
    CHECK_EQ(ontime_day_ms(), -1);
    /* "use" 6 s after "set" */
    CHECK_EQ(line("set", "2027-01-01", "12:00:00"), CMD_OK);
    host_rtos_ticks += ONTIME_HELD_MS + 1;
    CHECK_EQ(line("use", "10", 0), CMD_OK);
    CHECK(host_text_has("time use: nothing held (\"time set\" first, then this within 5 s)"));
    CHECK_EQ(ontime_day_ms(), -1);
}

/* nobody asks for 12 hours and more: the remote task's poll forgets it, and
 * 49.7 days on (the tick's count round again) it is not "5 s old" */
static void test_poll(void)
{
    uint32_t u = 0, age = 0, at;

    power_on();
    pc_gives("2027-01-01", "12:00:00.000", "20");
    at = host_rtos_ticks;
    host_rtos_ticks = at + ONTIME_KEEP_MS - 1;
    ontime_poll();
    CHECK(pc.have);
    host_rtos_ticks = at + ONTIME_KEEP_MS;
    ontime_poll();
    CHECK(!pc.have);
    host_rtos_ticks = at + 5000;
    CHECK_EQ(ontime_day_ms(), -1);
    CHECK(!ontime_pc(&u, &age));
    /* a "set" nobody followed with a "use": dropped the same way */
    CHECK_EQ(line("set", "2027-01-01", "12:00:00"), CMD_OK);
    at = host_rtos_ticks;
    host_rtos_ticks = at + ONTIME_HELD_MS + 1;
    ontime_poll();
    host_rtos_ticks = at + 10;
    CHECK_EQ(line("use", "10", 0), CMD_OK);
    CHECK(host_text_has("time use: nothing held"));
}

/* what a page says (app/ontime_ui.h) */
static void test_words(void)
{
    char t[48];

    power_on();
    format(t, sizeof t, "as it was");   /* no time at all: the page's own "no UTC time" stays */
    CHECK_EQ(ontime_old_words(t, sizeof t), 0);
    CHECK_STR(t, "as it was");
    CHECK_EQ(ontime_pc_words(t, sizeof t, 0), 0);
    CHECK_STR(t, "");
    pc_gives("2027-01-01", "12:00:00.000", "20");
    CHECK_EQ(ontime_pc_words(t, sizeof t, 0), 1);
    CHECK_STR(t, "PC time, 0 min old");
    host_rtos_ticks += 12 * 60000 + 59000;
    CHECK_EQ(ontime_pc_words(t, sizeof t, 0), 1);
    CHECK_STR(t, "PC time, 12 min old");
    CHECK_EQ(ontime_pc_words(t, sizeof t, 1), 1);
    CHECK_STR(t, "PC 12 min");
    format(t, sizeof t, "as it was");
    CHECK_EQ(ontime_old_words(t, sizeof t), 0);
    CHECK_STR(t, "as it was");
    /* the GPS has a time: the GPS's, and nothing to say */
    gps_says(2027, 1, 1, 12, 13, 0, 0);
    CHECK_EQ(ontime_pc_words(t, sizeof t, 0), 0);
    CHECK_STR(t, "");
    CHECK_EQ(ontime_old_words(t, sizeof t), 0);
    gps.on = 0;
    /* to the end of the 2 hours, then too old for the slots: said */
    host_rtos_ticks += ONTIME_PC_MS - (12 * 60000 + 59000);
    CHECK_EQ(ontime_pc_words(t, sizeof t, 1), 1);
    CHECK_STR(t, "PC 120 min");
    host_rtos_ticks += 1;
    CHECK_EQ(ontime_pc_words(t, sizeof t, 0), 0);
    CHECK_STR(t, "");
    CHECK_EQ(ontime_old_words(t, sizeof t), 1);
    CHECK_STR(t, "PC time too old: send it again");
    /* the GPS back: nothing to say */
    gps_says(2027, 1, 1, 14, 30, 0, 0);
    format(t, sizeof t, "as it was");
    CHECK_EQ(ontime_old_words(t, sizeof t), 0);
    CHECK_STR(t, "as it was");
    /* forgotten (12 hours), no GPS: no time at all again */
    gps.on = 0;
    host_rtos_ticks += ONTIME_KEEP_MS;
    CHECK_EQ(ontime_old_words(t, sizeof t), 0);
    CHECK_EQ(ontime_pc_words(t, sizeof t, 0), 0);
}

/* ------------------------------------------------------- the network's */

#define T0 ms_of(2027, 1, 1, 12, 0, 0, 0)

/* an answer: UTC @unix_ms now, @err ms */
static int net_gives(int64_t unix_ms, uint32_t err)
{
    return ontime_net_give(unix_ms, err, host_rtos_ticks);
}

static void test_net_order(void)
{
    struct ontime o;
    uint32_t u = 0, age = 0;

    /* alone: the slots, the clocks and the logbook have it */
    power_on();
    CHECK_EQ(net_gives(T0, 20), ONTIME_OK);
    host_rtos_ticks += 60000;
    CHECK_EQ(ontime_get(&o), ONTIME_NET);
    CHECK_EQ(o.unix_ms, T0 + 60000);
    CHECK_EQ(o.day_ms, 12 * 3600000 + 60000);
    CHECK_EQ(o.age_s, 60u);
    CHECK_EQ(o.err_ms, 20u + 6u);
    CHECK_EQ(ontime_day_ms(), o.day_ms);
    CHECK_EQ(ontime_unix_ms(), o.unix_ms);
    CHECK_EQ(ontime_net_slots(), 1);
    CHECK_EQ(ontime_net(&u, &age), 1);
    CHECK(u == T0 / 1000 + 60 && age == 60);
    CHECK_EQ(ontime_pc(&u, &age), 0);
    CHECK_EQ(ontime_clock(&u, &age), ONTIME_NET);

    /* before the PC's, though that one is younger and nearer */
    pc_gives("2027-01-01", "12:01:00.100", "4");
    CHECK_EQ(ontime_get(&o), ONTIME_NET);
    CHECK_EQ(o.unix_ms, T0 + 60000);
    CHECK_EQ(ontime_clock(&u, &age), ONTIME_NET);
    /* the GPS before both; it goes: the network's again */
    gps_says(2027, 1, 1, 12, 1, 7, 100);
    CHECK_EQ(ontime_get(&o), ONTIME_GPS);
    gps.on = 0;
    CHECK_EQ(ontime_get(&o), ONTIME_NET);

    /* turned OFF: gone, the PC's serves */
    ontime_net_clear();
    CHECK_EQ(ontime_get(&o), ONTIME_PC);
    CHECK_EQ(ontime_net(&u, &age), 0);
    CHECK_EQ(ontime_clock(&u, &age), ONTIME_PC);
}

/* each way it is not good for a slot: the PC's if that one is, else none */
static void test_net_falls_through(void)
{
    struct ontime o;
    uint32_t u = 0, age = 0;

    /* the error at its start: the PC's own limit, and one ms more */
    power_on();
    CHECK_EQ(ONTIME_SLOT_ERR_MS, 202);
    CHECK_EQ(net_gives(T0, ONTIME_SLOT_ERR_MS), ONTIME_OK);
    CHECK_EQ(ontime_get(&o), ONTIME_NET);
    power_on();
    CHECK_EQ(net_gives(T0, ONTIME_SLOT_ERR_MS + 1), ONTIME_OK);
    CHECK_EQ(ontime_get(&o), ONTIME_NONE);      /* alone: no slot on it */
    CHECK_EQ(o.day_ms, -1);
    CHECK(!o.pc_old);
    CHECK_EQ(ontime_net_slots(), 0);
    CHECK_EQ(ontime_clock(&u, &age), ONTIME_NET);       /* the clocks and the logbook have it */
    CHECK_EQ(ontime_net(&u, &age), 1);
    CHECK_EQ(line(0, 0, 0), CMD_OK);
    CHECK(host_text_has("the network's, 0 min old, within 203 ms: not for the slots"));
    pc_gives("2027-01-01", "12:00:00.050", "20");
    CHECK_EQ(ontime_get(&o), ONTIME_PC);        /* not "none": the PC's is good */
    CHECK_EQ(ontime_clock(&u, &age), ONTIME_NET);       /* ... and the clocks stay with the network's */
    host_rtos_ticks += ONTIME_PC_MS + 1;
    CHECK_EQ(ontime_get(&o), ONTIME_NONE);      /* both not good: none, and the PC's said to be old */
    CHECK(o.pc_old);

    /* its age: to the last ms of the 2 hours, right to a second all the time */
    power_on();
    net_gives(T0, ONTIME_SLOT_ERR_MS);
    host_rtos_ticks += ONTIME_PC_MS - 60000;
    pc_gives("2027-01-01", "13:59:00.000", "20");
    host_rtos_ticks += 60000;
    CHECK_EQ(ontime_get(&o), ONTIME_NET);
    CHECK(o.err_ms <= ONTIME_WORST_MS);
    host_rtos_ticks += 1;
    CHECK_EQ(ontime_get(&o), ONTIME_PC);
    /* a new answer: the network's again */
    CHECK_EQ(net_gives(T0 + 2 * (int64_t)H, 30), ONTIME_OK);
    CHECK_EQ(ontime_get(&o), ONTIME_NET);
    CHECK_EQ(o.age_s, 0u);
}

/* the clocks: 6 hours before any PC's, then the younger, 12 hours and gone */
static void test_net_clocks(void)
{
    uint32_t u = 0, age = 0, at;

    power_on();
    at = host_rtos_ticks;
    net_gives(T0, 20);
    host_rtos_ticks = at + ONTIME_NET_MS - 1;
    CHECK_EQ(line("set", "2027-01-01", "18:00:00"), CMD_OK);
    CHECK_EQ(line("use", "20", 0), CMD_OK);
    CHECK_EQ(ontime_clock(&u, &age), ONTIME_NET);
    host_rtos_ticks = at + ONTIME_NET_MS + 1;
    CHECK_EQ(ontime_net(&u, &age), 0);          /* the logbook: no 'N' any more */
    CHECK_EQ(ontime_clock(&u, &age), ONTIME_PC);
    CHECK_EQ(age, 0u);
    memset(&pc, 0, sizeof pc);
    CHECK_EQ(ontime_clock(&u, &age), ONTIME_NET);       /* alone: still the clocks' */
    CHECK(u == T0 / 1000 + 6 * 3600 && age == 6 * 3600);
    /* the PC's the older one */
    net_gives(T0 + ONTIME_NET_MS, 20);
    host_rtos_ticks += 1000;
    line("set", "2027-01-01", "18:00:01");
    line("use", "20", 0);
    net.at_ms += 1000, net.unix_ms += 1000;     /* as old as the PC's: the network's */
    host_rtos_ticks += ONTIME_NET_MS;
    CHECK_EQ(ontime_clock(&u, &age), ONTIME_NET);
    /* nobody asks: the poll forgets it, and the tick's count coming round does not bring it back */
    memset(&pc, 0, sizeof pc);
    at = net.at_ms;
    host_rtos_ticks = at + ONTIME_KEEP_MS - 1;
    ontime_poll();
    CHECK(net.have);
    host_rtos_ticks = at + ONTIME_KEEP_MS;
    ontime_poll();
    CHECK(!net.have);
    host_rtos_ticks = at + 5000;
    CHECK_EQ(ontime_day_ms(), -1);
    CHECK_EQ(ontime_clock(&u, &age), ONTIME_NONE);
}

/* the tick's count comes round while an answer is in use */
static void test_net_wrap(void)
{
    struct ontime o;

    power_on();
    host_rtos_ticks = 0xFFFFFFFFu - 999;
    net_gives(T0, 20);
    host_rtos_ticks += 5000;
    CHECK(host_rtos_ticks < 5000);
    CHECK_EQ(ontime_get(&o), ONTIME_NET);
    CHECK_EQ(o.unix_ms, T0 + 5000);
    CHECK_EQ(o.age_s, 5u);
}

static void test_net_answers(void)
{
    struct ontime o;
    int64_t floor = (int64_t)ONTIME_FLOOR * 1000;

    /* a date before the firmware, or 20 years after it: not taken, the one there stays */
    power_on();
    CHECK_EQ(net_gives(floor - 1, 20), ONTIME_EARLY);
    CHECK(!net.have);
    CHECK_EQ(net_gives(floor, 20), ONTIME_OK);
    CHECK_EQ(net_gives(floor + (int64_t)ONTIME_AHEAD_S * 1000 + 1, 20), ONTIME_EARLY);
    CHECK_EQ(net_gives(0, 20), ONTIME_EARLY);
    CHECK_EQ(net_gives(-5, 20), ONTIME_EARLY);
    CHECK_EQ(net.unix_ms, floor);

    /* one good for the slots stays when the next is not */
    power_on();
    net_gives(T0, 30);
    host_rtos_ticks += H;
    CHECK_EQ(net_gives(T0 + H + 90, 400), ONTIME_KEPT);
    CHECK_EQ(ontime_get(&o), ONTIME_NET);
    CHECK_EQ(o.unix_ms, T0 + H);
    /* ... until it is not good itself */
    host_rtos_ticks += H + 1;
    CHECK_EQ(net_gives(T0 + 2 * (int64_t)H + 90, 400), ONTIME_OK);
    CHECK_EQ(ontime_get(&o), ONTIME_NONE);
    /* a good one takes the place of one that is not */
    CHECK_EQ(net_gives(T0 + 2 * (int64_t)H, 202), ONTIME_OK);
    CHECK_EQ(ontime_get(&o), ONTIME_NET);
    /* both good: the drift counts against the old one. 30 ms and 10 min: 90 */
    power_on();
    net_gives(T0, 30);
    host_rtos_ticks += 600000;
    CHECK_EQ(net_gives(T0 + 600000, 91), ONTIME_KEPT);
    CHECK_EQ(net_gives(T0 + 600000, 90), ONTIME_OK);
    CHECK_EQ(net.err_ms, 90);
    /* an error over what is kept of it */
    power_on();
    CHECK_EQ(net_gives(T0, 4000000000u), ONTIME_OK);
    CHECK_EQ(net.err_ms, 60000);
}

/* hour after hour, every third answer slow, with a PC's time beside it: the
 * slots stay with the network's, and its time does not jump more than the
 * errors */
static void test_net_no_to_and_fro(void)
{
    struct ontime o;
    int64_t was = 0;

    power_on();
    net_gives(T0, 20);
    for (int m = 1; m <= 10 * 60; m++) {
        host_rtos_ticks += 60000;
        if (m % 60 == 0) {
            int slow = m / 60 % 3 == 0;

            line("set", "2027-01-01", "12:00:00");      /* the PC's, always fresh */
            line("use", "20", 0);
            pc.unix_ms = T0 + m * 60000LL + 40;
            net_gives(T0 + m * 60000LL + (slow ? 150 : 5), slow ? 500 : 25);
        }
        CHECK_EQ(ontime_get(&o), ONTIME_NET);
        if (was)
            CHECK(o.unix_ms - was >= 60000 - 30 && o.unix_ms - was <= 60000 + 30);
        was = o.unix_ms;
    }
}

static void test_net_apart(void)
{
    struct ontime o;
    int32_t ms = 0;

    power_on();
    CHECK_EQ(ontime_apart(&ms), 0);
    net_gives(T0, 50);
    CHECK_EQ(ontime_apart(&ms), 0);             /* one alone */
    pc_gives("2027-01-01", "12:00:00.000", "0");        /* its error: 2 ms */
    net.unix_ms = pc.unix_ms + 52;
    CHECK_EQ(ontime_apart(&ms), 0);             /* as far as both can be off */
    net.unix_ms = pc.unix_ms + 53;
    CHECK_EQ(ontime_apart(&ms), 1);
    CHECK_EQ(ms, 53);
    net.unix_ms = pc.unix_ms - 53;
    CHECK_EQ(ontime_apart(&ms), 1);
    CHECK_EQ(ms, -53);
    CHECK_EQ(ontime_get(&o), ONTIME_NET);       /* the order stays */
    CHECK_EQ(line(0, 0, 0), CMD_OK);
    CHECK(host_text_has("from the network, 0 min old"));
    CHECK(host_text_has("the network's is -53 ms from the PC's"));
    net.unix_ms = pc.unix_ms + 90000LL * 86400000;      /* does not run over */
    CHECK_EQ(ontime_apart(&ms), 1);
    CHECK_EQ(ms, 2000000000);
    /* the log: once, and anew only after they agreed */
    host_log_count = 0;
    for (int i = 0; i < 50; i++)
        ontime_poll();
    CHECK_EQ(host_log_count, 1);
    net.unix_ms = pc.unix_ms;
    ontime_poll();
    net.unix_ms = pc.unix_ms + 5000;
    ontime_poll();
    ontime_poll();
    CHECK_EQ(host_log_count, 2);
}

/* the consoles: shown, never set; "clear" is the PC's alone */
static void test_net_console(void)
{
    struct ontime o;

    power_on();
    net_gives(T0, 20);
    host_rtos_ticks += 12 * 60000;
    CHECK_EQ(line(0, 0, 0), CMD_OK);
    CHECK(host_text_has("time: 2027-01-01 12:12:00.000 UTC, from the network, 12 min old, within 92 ms"));
    gps_says(2027, 1, 1, 12, 12, 1, 0);
    CHECK_EQ(line(0, 0, 0), CMD_OK);
    CHECK(host_text_has("the network's, 12 min old: -1000 ms from the GPS's"));
    gps.on = 0;
    local = 0;
    CHECK_EQ(line("set", "2027-01-01", "12:00:00.000"), CMD_OK);
    CHECK(host_text_has("on the USB console only"));
    CHECK_EQ(line("clear", 0, 0), CMD_OK);
    CHECK_EQ(ontime_get(&o), ONTIME_NET);
    CHECK_EQ(o.unix_ms, T0 + 12 * 60000);
}

static void test_net_words(void)
{
    char t[48];

    power_on();
    net_gives(T0, 20);
    host_rtos_ticks += 12 * 60000 + 59000;
    CHECK_EQ(ontime_pc_words(t, sizeof t, 0), 1);
    CHECK_STR(t, "Network time, 12 min old");
    CHECK_EQ(ontime_pc_words(t, sizeof t, 1), 1);
    CHECK_STR(t, "NET 12 min");
    CHECK_STR(ntp_text(NTPT_CHOOSE, t, sizeof t), "Choose a server");
    CHECK_STR(ntp_text(NTPT_CLOCKS, t, sizeof t), "For clock and log, not for FT8");
    CHECK_STR(ntp_text(NTPT_APART, t, sizeof t), "%s from the PC's time");     /* the last line */
    CHECK_STR(ntp_text(NTPT_AGE, t, 8), "Network");
}

int main(void)
{
    test_gps_as_before();
    test_parse();
    test_pc_rule();
    test_gps_wins();
    test_console();
    test_other_links();
    test_bad_input();
    test_poll();
    test_words();
    test_net_order();
    test_net_falls_through();
    test_net_clocks();
    test_net_wrap();
    test_net_answers();
    test_net_no_to_and_fro();
    test_net_apart();
    test_net_console();
    test_net_words();
    return check_done("test_ontime");
}
