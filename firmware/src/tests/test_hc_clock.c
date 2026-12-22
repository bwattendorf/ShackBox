/* hc_clock.c: the HamClock app's UTC from the hand-over, then the GPS */
#include "host.h"
#include "hc_clock.h"
#include "timeset.h"

static struct gps_state g;

static void gps_at(uint32_t ms, int hh, int mm, int ss)
{
    g.on = 1;
    g.time_ok = 1;
    g.year = 2026, g.month = 12, g.day = 22;
    g.hh = hh, g.mm = mm, g.ss = ss;
    g.rmc_ms = ms;
}

int main(void)
{
    struct hc_clock c = { 0, 0, 0 };
    uint32_t u, t0 = timeset_unix_of(2026, 12, 22, 0, 0, 0);

    /* nothing: no hand-over time, no GPS */
    CHECK_EQ(hc_clock_now(&c, &g, 0, &u), HC_T_NONE);
    CHECK_EQ(u, 0u);
    /* the app's start: ShackBox's UTC at once, with no GPS, running on */
    hc_clock_start(&c, t0, 0);
    CHECK_EQ(hc_clock_now(&c, &g, 0, &u), HC_T_SHACKBOX);
    CHECK_EQ(u, t0);
    CHECK_EQ(hc_clock_now(&c, &g, 65500, &u), HC_T_SHACKBOX);
    CHECK_EQ(u, t0 + 65);
    /* the GPS has the time: it wins (here 3 s ahead of ShackBox's) */
    gps_at(70000, 0, 1, 13);
    CHECK_EQ(hc_clock_now(&c, &g, 70500, &u), HC_T_GPS);
    CHECK_EQ(u, t0 + 73);
    /* lost again: the GPS's time runs on */
    g.time_ok = 0;
    CHECK_EQ(hc_clock_now(&c, &g, 80500, &u), HC_T_HELD);
    CHECK_EQ(u, t0 + 83);
    /* no hand-over time (ShackBox had none): nothing until the GPS */
    hc_clock_start(&c, 0, 0);
    CHECK_EQ(hc_clock_now(&c, &g, 1000, &u), HC_T_NONE);
    gps_at(2000, 0, 0, 2);
    CHECK_EQ(hc_clock_now(&c, &g, 2000, &u), HC_T_GPS);
    CHECK_EQ(u, t0 + 2);
    /* the ms clock wrapping */
    hc_clock_start(&c, t0, 0xFFFFF000u);
    g.on = 0;
    CHECK_EQ(hc_clock_now(&c, &g, 0x1000u, &u), HC_T_SHACKBOX);
    CHECK_EQ(u, t0 + 8);
    return check_done("test_hc_clock");
}
