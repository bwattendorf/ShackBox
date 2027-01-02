/* apps/weather/wx.c (MENU > MAPS > WEATHER's words) on shackbox-modes' weather
 * data: its PC build when it is there (src/Makefile, WX_HOST_LIB), the
 * simulator's stand-in otherwise (WX_FAKE_LIB: only what the stand-in can
 * say is checked then). Units switch one at a time and the saved byte
 * keeps only the unit bits; the lines come out in the units chosen; the
 * planner names what it would fetch only with Wi-Fi joined and a
 * position, and the page's file round-trips. Nothing here opens a
 * connection: sbx_wx_next only writes a URL. */
#include "host.h"
#include "../apps/weather/wx.c"

static void *W;                         /* the library's state, lent as the page lends it */

static void test_units(void)
{
    CHECK_EQ(wx_units_of(0), 0);
    CHECK_EQ(wx_units_of(0xFF), 0x0F);  /* a damaged byte: only the unit bits */
    CHECK_EQ(wx_units_switch(0, 0), SBX_WX_UNIT_C);
    CHECK_EQ(wx_units_switch(SBX_WX_UNIT_C, 0), 0);
    CHECK_EQ(wx_units_switch(0, 1), SBX_WX_UNIT_KMH);
    CHECK_EQ(wx_units_switch(0, 2), SBX_WX_UNIT_HPA);
    CHECK_EQ(wx_units_switch(0, 3), SBX_WX_UNIT_KM);
    CHECK_EQ(wx_units_switch(SBX_WX_UNIT_C | 0xF0, 1), SBX_WX_UNIT_C | SBX_WX_UNIT_KMH);
    CHECK_EQ(wx_units_switch(SBX_WX_UNIT_C, 4), SBX_WX_UNIT_C);   /* no such quantity: as it was */
    CHECK_EQ(wx_units_switch(SBX_WX_UNIT_C, -1), SBX_WX_UNIT_C);

    sbx_wx_set_units_in(W, 0);
    CHECK_STR(sbx_wx_unit_label_in(W, 0), "F");
    CHECK_STR(sbx_wx_unit_label_in(W, 1), "mph");
    CHECK_STR(sbx_wx_unit_label_in(W, 2), "inHg");
    CHECK_STR(sbx_wx_unit_label_in(W, 3), "mi");
    sbx_wx_set_units_in(W, SBX_WX_UNIT_C | SBX_WX_UNIT_KMH | SBX_WX_UNIT_HPA | SBX_WX_UNIT_KM);
    CHECK_STR(sbx_wx_unit_label_in(W, 0), "C");
    CHECK_STR(sbx_wx_unit_label_in(W, 1), "km/h");
    CHECK_STR(sbx_wx_unit_label_in(W, 2), "hPa");
    CHECK_STR(sbx_wx_unit_label_in(W, 3), "km");
    sbx_wx_set_units_in(W, SBX_WX_UNIT_C);
    CHECK_STR(sbx_wx_unit_label_in(W, 0), "C");
    CHECK_STR(sbx_wx_unit_label_in(W, 1), "mph");
    sbx_wx_set_units_in(W, 0);
}

static void test_numbers(void)
{
    char t[32];

    CHECK_EQ(wx_round10(0), 0);
    CHECK_EQ(wx_round10(14), 1);
    CHECK_EQ(wx_round10(15), 2);
    CHECK_EQ(wx_round10(-25), -3);
    CHECK_EQ(wx_round10(-24), -2);
    CHECK_EQ(wx_round10(283), 28);
    wx_age_text(45 * 60, t, sizeof t);
    CHECK_STR(t, "45 min");
    wx_age_text(3 * 3600 + 20 * 60, t, sizeof t);
    CHECK_STR(t, "3 h 20 min");
    wx_age_text(2 * 86400 + 5, t, sizeof t);
    CHECK_STR(t, "2 days");
    wx_age_text(-1, t, sizeof t);
    CHECK_STR(t, "?");
    for (int r = SBX_WX_RES_POINTS; r <= SBX_WX_RES_WORLD; r++)
        CHECK(strcmp(wx_res_name(r), "?") != 0);
    CHECK_STR(wx_res_name(SBX_WX_RES_WORLD), "the forecast");
    CHECK_STR(wx_res_name(0), "?");
    CHECK_STR(wx_res_name(11), "?");
    CHECK_STR(wx_res_name(-3), "?");
}

/* a good forecast of the world source, with no town: not "no forecast" */
static void test_place(void)
{
    struct sbx_wx_status st;

    memset(&st, 0, sizeof st);
    st.age = 60;
    CHECK_EQ(wx_place(&st), WX_PLACE_NONE);
    st.source = 1;
    CHECK_EQ(wx_place(&st), WX_PLACE_HERE);
    strcpy(st.city, "Boston");
    CHECK_EQ(wx_place(&st), WX_PLACE_TOWN);
    st.source = 0;
    CHECK_EQ(wx_place(&st), WX_PLACE_TOWN);
}

static void test_lines(void)
{
    struct sbx_wx_period p;
    struct sbx_wx_current c;
    struct sbx_wx_space s;
    struct sbx_wx_day d;
    struct sbx_wx_hour h;
    char t[160], small[12];

    sbx_wx_set_units_in(W, 0);
    memset(&p, 0, sizeof p);
    p.has_temp = 1, p.temp_x10 = 283, p.pop = 40, p.wind_lo_x10 = 50, p.wind_hi_x10 = 100;
    memcpy(p.wind_dir_name, "NW", 3);
    memcpy(p.name, "Tonight", 8);
    memcpy(p.text, "Chance Snow", 12);
    wx_period_text(W, &p, t, sizeof t);
    CHECK_STR(t, "Tonight  28F  40%  NW 5-10 mph  Chance Snow");
    p.has_temp = 0, p.pop = -1, p.wind_hi_x10 = -1;
    wx_period_text(W, &p, t, sizeof t);
    CHECK_STR(t, "Tonight   NW 5 mph  Chance Snow");
    p.wind_lo_x10 = -1;
    wx_period_text(W, &p, t, sizeof t);
    CHECK_STR(t, "Tonight   Chance Snow");
    wx_period_text(W, &p, small, sizeof small);    /* cut, still ended */
    CHECK(strlen(small) < sizeof small);

    memset(&c, 0xFF, sizeof c);
    c.has_temp = 1, c.temp_x10 = 280, c.has_feels = 1, c.feels_x10 = 200;
    c.wind_x10 = 120, c.gust_x10 = 200, c.press = 3012, c.press_dec = 2, c.rh = 65;
    memcpy(c.wind_dir_name, "NW", 3);
    memcpy(c.text, "Light Snow", 11);
    wx_current_text(W, &c, t, sizeof t);
    CHECK_STR(t, "Now 28F (feels 20F), NW 12 mph gusts 20, 30.12 inHg, 65%  Light Snow");
    sbx_wx_set_units_in(W, SBX_WX_UNIT_C | SBX_WX_UNIT_KMH | SBX_WX_UNIT_HPA);
    c.temp_x10 = -22, c.has_feels = 0, c.gust_x10 = -1, c.press = 10192, c.press_dec = 1, c.rh = -1;
    c.text[0] = 0;
    wx_current_text(W, &c, t, sizeof t);
    CHECK_STR(t, "Now -2C, NW 12 km/h, 1019.2 hPa");
    sbx_wx_set_units_in(W, 0);

    memset(&s, 0xFF, sizeof s);
    wx_space_text(&s, t, sizeof t);
    CHECK_STR(t, "");                   /* nothing known: nothing said */
    s.sfi_x10 = 1520, s.kp_x100 = 233, s.a = 8, s.r = 0, s.s = 0, s.g = 1;
    wx_space_text(&s, t, sizeof t);
    CHECK_STR(t, "SFI 152  Kp 2.33  A 8  R0 S0 G1");
    s.r = -1;
    wx_space_text(&s, t, sizeof t);
    CHECK_STR(t, "SFI 152  Kp 2.33  A 8");

    /* The world source's day and hour lines (high/low; the hour in UTC).
     * 1766534400 is 2025-12-24 00:00 UTC, a Wednesday; 1766577600 is 12:00. */
    sbx_wx_set_units_in(W, 0);          /* US units */
    memset(&d, 0, sizeof d);
    d.date = 1766534400u;
    d.has_hi = 1, d.hi_x10 = 71, d.has_lo = 1, d.lo_x10 = -34;
    d.pop = 60, d.wind_hi_x10 = 180, d.wind_dir = 315;
    memcpy(d.wind_dir_name, "NW", 3);
    memcpy(d.text, "Light rain", 11);
    wx_day_text(W, &d, t, sizeof t);
    CHECK_STR(t, "Wed  7/-3F  60%  NW 18 mph  Light rain");
    d.has_lo = 0, d.pop = -1, d.wind_hi_x10 = -1, d.text[0] = 0;
    wx_day_text(W, &d, t, sizeof t);
    CHECK_STR(t, "Wed  7F");
    wx_day_text(W, &d, small, sizeof small);   /* cut, still ended */
    CHECK(strlen(small) < sizeof small);

    memset(&h, 0, sizeof h);
    h.time = 1766577600u;               /* 12:00 UTC */
    h.has_temp = 1, h.temp_x10 = 53, h.pop = 20, h.wind_x10 = 148, h.wind_dir = 230;
    memcpy(h.wind_dir_name, "SW", 3);
    memcpy(h.text, "Overcast", 9);
    wx_hour_text(W, &h, t, sizeof t);
    CHECK_STR(t, "12z 5F  20%  SW 15 mph  Overcast");
    h.has_temp = 0, h.pop = -1, h.wind_x10 = -1, h.text[0] = 0;
    wx_hour_text(W, &h, t, sizeof t);
    CHECK_STR(t, "12z");
}

/* the planner only says what it would fetch (the page asks it only with
 * Wi-Fi joined: it does not know Wi-Fi itself), and why there is nothing */
static void test_planner(void)
{
    struct sbx_wx_status st;
    char url[256];
    uint32_t now = 1797000000u;        /* 2026-12 */
    int r, n = 0, points = 0;

    sbx_wx_reset_in(W);
    sbx_wx_set_background_in(W, 0);
    sbx_wx_set_net_in(W, 0, 0);
    sbx_wx_set_position_in(W, 0, 0, 0, "");
    /* no position: only space weather, never the NWS (it needs a place) */
    while (n < 12 && (r = sbx_wx_next_in(W, now, 1, url, sizeof url))) {
        n++;
        CHECK(r >= SBX_WX_RES_SCALES && r <= SBX_WX_RES_GEOMAG);
        CHECK(!strncmp(url, "https://services.swpc.noaa.gov/", 31));
    }
    CHECK(n < 12);                      /* each asked once, then nothing due */
    sbx_wx_reset_in(W);
    CHECK_EQ(sbx_wx_status_in(W, now, &st), 0);
    CHECK_EQ(st.reason, SBX_WX_WHY_WIFI_OFF);
    CHECK_EQ(st.age, -1);
    CHECK_EQ(st.periods, 0);
    CHECK_STR(sbx_wx_reason_text(st.reason), "Wi-Fi is off");
    sbx_wx_set_net_in(W, 1, 0);
    sbx_wx_status_in(W, now, &st);
    CHECK_EQ(st.reason, SBX_WX_WHY_NOT_JOINED);
    sbx_wx_set_net_in(W, 1, 1);
    sbx_wx_status_in(W, now, &st);
    CHECK_EQ(st.reason, SBX_WX_WHY_NO_POSITION);
    for (int r = SBX_WX_WHY_WIFI_OFF; r <= SBX_WX_WHY_WAITING; r++)
        CHECK(sbx_wx_reason_text(r)[0] != 0);   /* never a bare "no data" */
    /* joined, a grid square: the first thing it would ask for is the grid point */
    sbx_wx_set_position_in(W, 0, 0, 0, "FN31");
    for (n = 0; n < 12 && (r = sbx_wx_next_in(W, now, 1, url, sizeof url)); n++)
        if (r == SBX_WX_RES_POINTS) {
            points++;
            CHECK(!strncmp(url, "https://api.weather.gov/points/", 31));
        }
    CHECK_EQ(points, 1);
    sbx_wx_status_in(W, now, &st);
    CHECK_EQ(st.pos_src, 2);
    sbx_wx_reset_in(W);
}

/* WEATHER.BIN: the library's record read back; anything else refused */
static void test_cache(void)
{
    static uint8_t rec[4096];
    struct sbx_wx_status st;
    uint32_t n = sbx_wx_cache_size();

    CHECK(n > 12 && n <= sizeof rec);
    memset(rec, 0, sizeof rec);
    CHECK_EQ(sbx_wx_cache_load_in(W, rec, n), -1);    /* zeros: not a record */
    CHECK_EQ(sbx_wx_cache_load_in(W, (const uint8_t *)"SB", 2), -1);
#ifndef WX_FAKE_LIB
    sbx_wx_reset_in(W);
    CHECK_EQ(sbx_wx_cache_save_in(W, rec, n), (int)n);
    CHECK(!memcmp(rec, "SBWX", 4));
    CHECK_EQ(sbx_wx_cache_load_in(W, rec, n), 0);
    CHECK_EQ(sbx_wx_cache_load_in(W, rec, n - 1), -1);    /* cut short: refused */
    rec[n / 2] ^= 0x55;
    CHECK_EQ(sbx_wx_cache_load_in(W, rec, n), -1);        /* damaged: refused */
    CHECK_EQ(sbx_wx_status_in(W, 1797000000u, &st), 0);
    CHECK_EQ(st.periods, 0);                        /* a refused record changed nothing */
#else
    memcpy(rec, "SBWX", 4);
    rec[8] = 1;
    CHECK_EQ(sbx_wx_cache_load_in(W, rec, n), 0);
    CHECK_EQ(sbx_wx_status_in(W, 1, &st), 0);
    CHECK(st.periods > 0);
#endif
    sbx_wx_reset_in(W);
}

/* the state lent: made, refused before it is made and after it is done
 * (the page shows empty lines then, never a crash) */
static void test_lent(void)
{
    static uint8_t mem[8192];
    char t[160];
    struct sbx_wx_period p;

    memset(&p, 0, sizeof p);
    memcpy(p.name, "Today", 6);
    p.has_temp = 1, p.temp_x10 = 100, p.pop = -1, p.wind_lo_x10 = -1, p.wind_hi_x10 = -1;
#ifndef WX_FAKE_LIB
    CHECK(sbx_wx_work_size() > 0 && sbx_wx_work_size() + 1 <= sizeof mem);
    CHECK_EQ(sbx_wx_work_init(mem + 1, sbx_wx_work_size() - 1), -2);       /* short: refused */
    CHECK_EQ(sbx_wx_work_init(0, sbx_wx_work_size()), -1);
    CHECK_STR(sbx_wx_unit_label_in(mem + 1, 0), "");                         /* not made */
    CHECK_EQ(sbx_wx_work_init(mem + 1, sbx_wx_work_size()), 0);              /* any alignment */
    CHECK_STR(sbx_wx_unit_label_in(mem + 1, 0), "F");
    sbx_wx_work_done(mem + 1);
    CHECK_STR(sbx_wx_unit_label_in(mem + 1, 0), "");                         /* done: refused */
#endif
    CHECK_STR(sbx_wx_unit_label_in(0, 0), "");
    CHECK_EQ(sbx_wx_units_in(0), 0);
    wx_period_text(0, &p, t, sizeof t);  /* no state: the number without its unit */
    CHECK_STR(t, "Today  10");
}

int main(void)
{
    static uint8_t mem[8192];

    test_lent();
    CHECK(sbx_wx_work_size() <= sizeof mem - 1);
    CHECK_EQ(sbx_wx_work_init(mem + 1, sbx_wx_work_size()), 0);
    W = mem + 1;
    test_units();
    test_numbers();
    test_place();
    test_lines();
    test_planner();
    test_cache();
    sbx_wx_work_done(W);
    return check_done("wx");
}
