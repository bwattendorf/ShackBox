/* timeset.c: SET > Time Set's lines from the GPS's time */
#include "host.h"
#include "../app/timeset.c"

static int same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

static struct gps_state g;

static void at(int hh, int mm, int ss)
{
    g.on = 1;
    g.time_ok = 1;
    g.hh = hh, g.mm = mm, g.ss = ss;
    g.day = 15, g.month = 12, g.year = 2026;
    g.rmc_ms = 50000;
}

static void lines(void)
{
    char t[32];

    at(12, 34, 56);
    CHECK(timeset_ok(&g, 50000 + TIMESET_STALE_MS));
    CHECK(!timeset_ok(&g, 50000 + TIMESET_STALE_MS + 1));
    timeset_date(t, sizeof t, &g, 51000);
    CHECK(same(t, "2026-12-15"));
    timeset_utc(t, sizeof t, &g, 51000);
    CHECK(same(t, "12:34:56"));
    timeset_local(t, sizeof t, &g, 51000, -20);     /* UTC-05:00 */
    CHECK(same(t, "07:34:56"));
    timeset_local(t, sizeof t, &g, 51000, 0);
    CHECK(same(t, "12:34:56"));
    timeset_local(t, sizeof t, &g, 51000, 22);      /* UTC+05:30 */
    CHECK(same(t, "18:04:56"));
    at(2, 10, 0);
    timeset_local(t, sizeof t, &g, 51000, -20);     /* the day before */
    CHECK(same(t, "21:10:00 -1d"));
    timeset_local(t, sizeof t, &g, 51000, -56);     /* UTC-14:00 */
    CHECK(same(t, "12:10:00 -1d"));
    at(23, 50, 9);
    timeset_local(t, sizeof t, &g, 51000, 4);       /* the day after */
    CHECK(same(t, "00:50:09 +1d"));
    timeset_local(t, sizeof t, &g, 51000, 56);
    CHECK(same(t, "13:50:09 +1d"));
    /* quarter hours (SET > Time Set's steps), as the CLOCK page's Local
     * line shows them (world_ui.c: settings.utc_offset_q) */
    at(12, 34, 56);
    timeset_local(t, sizeof t, &g, 51000, 23);      /* UTC+05:45 */
    CHECK(same(t, "18:19:56"));
    timeset_local(t, sizeof t, &g, 51000, -14);     /* UTC-03:30 */
    CHECK(same(t, "09:04:56"));
    timeset_local(t, sizeof t, &g, 51000, -38);     /* UTC-09:30 */
    CHECK(same(t, "03:04:56"));
    at(2, 10, 0);
    timeset_local(t, sizeof t, &g, 51000, -14);
    CHECK(same(t, "22:40:00 -1d"));
    at(23, 50, 9);
    timeset_local(t, sizeof t, &g, 51000, 51);      /* UTC+12:45 */
    CHECK(same(t, "12:35:09 +1d"));
    timeset_local(t, sizeof t, &g, 51000, 23);
    CHECK(same(t, "05:35:09 +1d"));
    timeset_local(t, sizeof t, &g, 51000, -38);
    CHECK(same(t, "14:20:09"));
    /* a quarter hour over midnight either way, and onto it */
    at(0, 0, 0);
    timeset_local(t, sizeof t, &g, 51000, 1);
    CHECK(same(t, "00:15:00"));
    timeset_local(t, sizeof t, &g, 51000, -1);
    CHECK(same(t, "23:45:00 -1d"));
    at(23, 45, 30);
    timeset_local(t, sizeof t, &g, 51000, 1);
    CHECK(same(t, "00:00:30 +1d"));
    at(23, 50, 9);
    timeset_sync(t, sizeof t, &g, 51000);
    CHECK(same(t, "from the GPS"));
    timeset_sync(t, sizeof t, &g, 62000);
    CHECK(same(t, "lost 12 s ago"));
    timeset_utc(t, sizeof t, &g, 62000);            /* stale: not shown */
    CHECK(same(t, "--"));
    timeset_date(t, sizeof t, &g, 62000);
    CHECK(same(t, "--"));
    timeset_local(t, sizeof t, &g, 62000, 4);
    CHECK(same(t, "--"));
    g.time_ok = 0;
    timeset_sync(t, sizeof t, &g, 51000);
    CHECK(same(t, "waiting for the GPS"));
    timeset_utc(t, sizeof t, &g, 51000);
    CHECK(same(t, "--"));
    g.on = 0;
    timeset_sync(t, sizeof t, &g, 51000);
    CHECK(same(t, "GPS off"));
    /* the task clock wrapping */
    at(1, 2, 3);
    g.rmc_ms = 0xFFFFFF00u;
    CHECK(timeset_ok(&g, 0x100u));
    CHECK(!timeset_ok(&g, 0xFFFFFF00u + TIMESET_STALE_MS + 1));
}

/* Unix seconds both ways */
static void unix_time(void)
{
    struct timeset_tm t;
    uint32_t last = 0;

    CHECK_EQ(timeset_unix_of(2000, 1, 1, 0, 0, 0), 946684800u);
    CHECK_EQ(timeset_unix_of(2026, 12, 22, 0, 0, 0), 1797897600u);
    CHECK_EQ(timeset_unix_of(2028, 2, 29, 23, 59, 59), 1835481599u);
    CHECK_EQ(timeset_unix_of(2027, 2, 29, 0, 0, 0), 0u);    /* not a leap year */
    CHECK_EQ(timeset_unix_of(2100, 2, 29, 0, 0, 0), 0u);    /* nor is 2100 */
    CHECK_EQ(timeset_unix_of(2026, 13, 1, 0, 0, 0), 0u);
    CHECK_EQ(timeset_unix_of(2026, 4, 31, 0, 0, 0), 0u);
    /* every day from 2020 to 2040: one day apart, and back again */
    for (int y = 2020; y < 2040; y++)
        for (int m = 1; m <= 12; m++)
            for (int d = 1; d <= 31; d++) {
                uint32_t u = timeset_unix_of(y, m, d, 23, 59, 58);

                if (!u)
                    continue;
                if (last)
                    CHECK_EQ(u - last, 86400u);
                last = u;
                timeset_civil(u, &t);
                CHECK(t.year == y && t.month == m && t.day == d && t.hh == 23 && t.mm == 59 && t.ss == 58);
            }
    /* the GPS's time: its RMC and the ms since; 0 while not current */
    at(12, 34, 56);
    CHECK_EQ(timeset_unix(&g, 50000), timeset_unix_of(2026, 12, 15, 12, 34, 56));
    CHECK_EQ(timeset_unix(&g, 52500), timeset_unix_of(2026, 12, 15, 12, 34, 58));
    CHECK_EQ(timeset_unix(&g, 50000 + TIMESET_STALE_MS + 1), 0u);
    g.time_ok = 0;
    CHECK_EQ(timeset_unix(&g, 50000), 0u);
    g.time_ok = 1;
    g.on = 0;
    CHECK_EQ(timeset_unix(&g, 50000), 0u);
}

int main(void)
{
    lines();
    unix_time();
    return check_done("test_timeset");
}
