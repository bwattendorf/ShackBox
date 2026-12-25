/* The NETS app's pure helpers (apps/nets/nets_band.c, nets_view.c,
 * nets_clock.c): the band a frequency is in, the day/band filter, the
 * local and UTC time of a meeting, the weekday, a net's days as text, the
 * tune mode, and the clock. The schedule itself (on now, next, DST) is the
 * library's (crates/netfinder, its own tests); here is only what the
 * firmware adds around it. Made-up nets, calls and frequencies only. */
#include "host.h"
#include "lib.h"
#include "kit_radio.h"
#include "nets_band.h"
#include "nets_clock.h"
#include "nets_view.h"

/* 2026-12-21 is a Monday; days since 1970 = 20808 (Howard Hinnant). */
#define DAY 86400u
#define MON_DAY 20808u
#define U(h, m) (MON_DAY * DAY + (uint32_t)(h) * 3600u + (uint32_t)(m) * 60u)

static struct sbx_net net(uint32_t hz, int mode, int repeat, int days, int weekday)
{
    struct sbx_net n;

    memset(&n, 0, sizeof n);
    n.freq_hz = hz;
    n.mode = mode;
    n.repeat = repeat;
    n.days = days;
    n.weekday = weekday;
    n.dur_min = 60;
    return n;
}

static void bands(void)
{
    CHECK_EQ(nets_band_of(1800000), 0);           /* 160m low edge */
    CHECK_EQ(nets_band_of(2000000), NETS_BAND_OTHER); /* hi edge is exclusive */
    CHECK_EQ(nets_band_of(14266500), 5);          /* 20m */
    CHECK_STR(nets_band_name(5), "20m");
    CHECK_EQ(nets_band_of(146520000), 12);        /* 2m */
    CHECK_STR(nets_band_name(12), "2m");
    CHECK_EQ(nets_band_of(446000000), 14);        /* 70cm */
    CHECK_STR(nets_band_name(14), "70cm");
    CHECK_EQ(nets_band_of(5000000), NETS_BAND_OTHER);
    CHECK_EQ(nets_band_of(0), NETS_BAND_OTHER);
    CHECK(nets_band_count() > 10);
    CHECK_STR(nets_band_name(-1), "");
    CHECK_STR(nets_band_name(nets_band_count()), "");
}

static void filter(void)
{
    struct sbx_net daily = net(14200000, SBX_NET_MODE_USB, SBX_NET_REPEAT_DAILY, 0, 0);
    struct sbx_net mon = net(146520000, SBX_NET_MODE_FM, SBX_NET_REPEAT_WEEKLY, 1 << 1, 0);
    struct sbx_net tue = net(446000000, SBX_NET_MODE_FM, SBX_NET_REPEAT_MONTHLY, 0b1010, 2);
    struct nets_filter f;

    /* meets-on-weekday by rule */
    CHECK(nets_meets_wd(&daily, 0) && nets_meets_wd(&daily, 6));
    CHECK(nets_meets_wd(&mon, 1) && !nets_meets_wd(&mon, 0));
    CHECK(nets_meets_wd(&tue, 2) && !nets_meets_wd(&tue, 1));
    CHECK(!nets_meets_wd(&daily, 7) && !nets_meets_wd(&daily, -1));

    /* All: everything passes */
    f.day = NETS_DAY_ALL;
    f.band = NETS_BAND_ALL;
    CHECK(nets_passes(&daily, &f, 1) && nets_passes(&mon, &f, 1));

    /* band filter */
    f.band = 5;                         /* 20m */
    CHECK(nets_passes(&daily, &f, 1) && !nets_passes(&mon, &f, 1));
    f.band = 12;                        /* 2m */
    CHECK(!nets_passes(&daily, &f, 1) && nets_passes(&mon, &f, 1));

    /* day filter */
    f.band = NETS_BAND_ALL;
    f.day = 0;                          /* Sunday */
    CHECK(nets_passes(&daily, &f, 0) && !nets_passes(&mon, &f, 0));
    f.day = 1;                          /* Monday */
    CHECK(nets_passes(&mon, &f, 0));
    f.day = NETS_DAY_TODAY;             /* today = Monday */
    CHECK(nets_passes(&mon, &f, 1) && !nets_passes(&mon, &f, 0));
    CHECK(nets_passes(&tue, &f, 2) && !nets_passes(&tue, &f, 1));
}

static void times(void)
{
    char o[8];

    nets_utc_hhmm(U(20, 5), o, sizeof o);
    CHECK_STR(o, "20:05");
    nets_utc_hhmm(U(0, 0), o, sizeof o);
    CHECK_STR(o, "00:00");

    /* UTC-5: 20:00 UTC -> 15:00 same day */
    nets_loc_hhmm(U(20, 0), -300, o, sizeof o);
    CHECK_STR(o, "15:00");
    CHECK_EQ(nets_loc_daydelta(U(20, 0), -300), 0);
    CHECK_EQ(nets_weekday_at(U(20, 0), -300), 1);     /* Monday */

    /* UTC+10: 20:00 UTC Monday -> 06:00 Tuesday */
    nets_loc_hhmm(U(20, 0), 600, o, sizeof o);
    CHECK_STR(o, "06:00");
    CHECK_EQ(nets_loc_daydelta(U(20, 0), 600), 1);
    CHECK_EQ(nets_weekday_at(U(20, 0), 600), 2);      /* Tuesday */

    /* UTC-5: 02:00 UTC Monday -> 21:00 Sunday (previous day) */
    nets_loc_hhmm(U(2, 0), -300, o, sizeof o);
    CHECK_STR(o, "21:00");
    CHECK_EQ(nets_loc_daydelta(U(2, 0), -300), -1);
    CHECK_EQ(nets_weekday_at(U(2, 0), -300), 0);      /* Sunday */
}

static const char *const WD[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };

static void days_text(void)
{
    struct sbx_net n;
    char o[64];

    n = net(0, 0, SBX_NET_REPEAT_DAILY, 0, 0);
    nets_days_text(&n, WD, "Daily", "Last", o, sizeof o);
    CHECK_STR(o, "Daily");

    n = net(0, 0, SBX_NET_REPEAT_WEEKLY, (1 << 1) | (1 << 3) | (1 << 5), 0);
    nets_days_text(&n, WD, "Daily", "Last", o, sizeof o);
    CHECK_STR(o, "Mon Wed Fri");

    n = net(0, 0, SBX_NET_REPEAT_WEEKLY, 0x7f, 0);    /* all seven */
    nets_days_text(&n, WD, "Daily", "Last", o, sizeof o);
    CHECK_STR(o, "Daily");

    n = net(0, 0, SBX_NET_REPEAT_MONTHLY, 0b1010, 2); /* 2nd & 4th Tue */
    nets_days_text(&n, WD, "Daily", "Last", o, sizeof o);
    CHECK_STR(o, "2nd 4th Tue");

    n = net(0, 0, SBX_NET_REPEAT_MONTHLY, SBX_NET_WEEK_LAST, 0); /* Last Sun */
    nets_days_text(&n, WD, "Daily", "Last", o, sizeof o);
    CHECK_STR(o, "Last Sun");
}

static void modes(void)
{
    CHECK_EQ(nets_kit_mode(SBX_NET_MODE_CW, 7000000), KIT_CW);
    CHECK_EQ(nets_kit_mode(SBX_NET_MODE_FM, 146520000), KIT_FM);
    CHECK_EQ(nets_kit_mode(SBX_NET_MODE_DSTAR, 146520000), KIT_FM);
    CHECK_EQ(nets_kit_mode(SBX_NET_MODE_LSB, 3900000), KIT_LSB);
    CHECK_EQ(nets_kit_mode(SBX_NET_MODE_FT8, 14074000), KIT_USB);
    CHECK_EQ(nets_kit_mode(SBX_NET_MODE_PSK, 3580000), KIT_LSB);
    CHECK_STR(nets_mode_name(SBX_NET_MODE_FM), "FM");
    CHECK_STR(nets_mode_name(SBX_NET_MODE_USB), "USB");
    CHECK_STR(nets_mode_name(SBX_NET_MODE_DSTAR), "DSTAR");
    CHECK_STR(nets_mode_name(-1), "?");
    CHECK_STR(nets_mode_name(99), "?");
}

static void clock(void)
{
    struct nets_clock c;
    uint32_t u;

    nets_clock_start(&c, 1000, 5000);
    CHECK_EQ(c.src, NETS_T_SHACKBOX);
    CHECK_EQ(nets_clock_now(&c, 0, 7000, &u), NETS_T_SHACKBOX);
    CHECK_EQ(u, 1002u);
    CHECK_EQ(nets_clock_now(&c, 2000, 8000, &u), NETS_T_GPS);
    CHECK_EQ(u, 2000u);
    CHECK_EQ(nets_clock_now(&c, 0, 9000, &u), NETS_T_HELD);  /* GPS once, counted on */
    CHECK_EQ(u, 2001u);

    nets_clock_start(&c, 0, 0);
    CHECK_EQ(c.src, NETS_T_NONE);
    CHECK_EQ(nets_clock_now(&c, 0, 1000, &u), NETS_T_NONE);
    CHECK_EQ(u, 0u);
}

int main(void)
{
    bands();
    filter();
    times();
    days_text();
    modes();
    clock();
    return check_done("test_nets");
}
