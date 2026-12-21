/* app/wx.c (MENU > DIGITAL > WEATHER's words) on shackbox-modes' weather
 * data: its PC build when it is there (src/Makefile, WX_HOST_LIB), the
 * simulator's stand-in otherwise (WX_FAKE_LIB: only what the stand-in can
 * say is checked then). Units switch one at a time and the saved byte
 * keeps only the unit bits; the lines come out in the units chosen; the
 * planner names what it would fetch only with Wi-Fi joined and a
 * position, and the page's file round-trips. Nothing here opens a
 * connection: sbx_wx_next only writes a URL. */
#include "host.h"
#include "../app/wx.c"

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

    sbx_wx_set_units(0);
    CHECK_STR(sbx_wx_unit_label(0), "F");
    CHECK_STR(sbx_wx_unit_label(1), "mph");
    CHECK_STR(sbx_wx_unit_label(2), "inHg");
    CHECK_STR(sbx_wx_unit_label(3), "mi");
    sbx_wx_set_units(SBX_WX_UNIT_C | SBX_WX_UNIT_KMH | SBX_WX_UNIT_HPA | SBX_WX_UNIT_KM);
    CHECK_STR(sbx_wx_unit_label(0), "C");
    CHECK_STR(sbx_wx_unit_label(1), "km/h");
    CHECK_STR(sbx_wx_unit_label(2), "hPa");
    CHECK_STR(sbx_wx_unit_label(3), "km");
    sbx_wx_set_units(SBX_WX_UNIT_C);
    CHECK_STR(sbx_wx_unit_label(0), "C");
    CHECK_STR(sbx_wx_unit_label(1), "mph");
    sbx_wx_set_units(0);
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
    for (int r = SBX_WX_RES_POINTS; r <= SBX_WX_RES_GEOMAG; r++)
        CHECK(strcmp(wx_res_name(r), "?") != 0);
    CHECK_STR(wx_res_name(0), "?");
    CHECK_STR(wx_res_name(10), "?");
    CHECK_STR(wx_res_name(-3), "?");
}

static void test_lines(void)
{
    struct sbx_wx_period p;
    struct sbx_wx_current c;
    struct sbx_wx_space s;
    char t[160], small[12];

    sbx_wx_set_units(0);
    memset(&p, 0, sizeof p);
    p.has_temp = 1, p.temp_x10 = 283, p.pop = 40, p.wind_lo_x10 = 50, p.wind_hi_x10 = 100;
    memcpy(p.wind_dir_name, "NW", 3);
    memcpy(p.name, "Tonight", 8);
    memcpy(p.text, "Chance Snow", 12);
    wx_period_text(&p, t, sizeof t);
    CHECK_STR(t, "Tonight  28F  40%  NW 5-10 mph  Chance Snow");
    p.has_temp = 0, p.pop = -1, p.wind_hi_x10 = -1;
    wx_period_text(&p, t, sizeof t);
    CHECK_STR(t, "Tonight   NW 5 mph  Chance Snow");
    p.wind_lo_x10 = -1;
    wx_period_text(&p, t, sizeof t);
    CHECK_STR(t, "Tonight   Chance Snow");
    wx_period_text(&p, small, sizeof small);    /* cut, still ended */
    CHECK(strlen(small) < sizeof small);

    memset(&c, 0xFF, sizeof c);
    c.has_temp = 1, c.temp_x10 = 280, c.has_feels = 1, c.feels_x10 = 200;
    c.wind_x10 = 120, c.gust_x10 = 200, c.press = 3012, c.press_dec = 2, c.rh = 65;
    memcpy(c.wind_dir_name, "NW", 3);
    memcpy(c.text, "Light Snow", 11);
    wx_current_text(&c, t, sizeof t);
    CHECK_STR(t, "Now 28F (feels 20F), NW 12 mph gusts 20, 30.12 inHg, 65%  Light Snow");
    sbx_wx_set_units(SBX_WX_UNIT_C | SBX_WX_UNIT_KMH | SBX_WX_UNIT_HPA);
    c.temp_x10 = -22, c.has_feels = 0, c.gust_x10 = -1, c.press = 10192, c.press_dec = 1, c.rh = -1;
    c.text[0] = 0;
    wx_current_text(&c, t, sizeof t);
    CHECK_STR(t, "Now -2C, NW 12 km/h, 1019.2 hPa");
    sbx_wx_set_units(0);

    memset(&s, 0xFF, sizeof s);
    wx_space_text(&s, t, sizeof t);
    CHECK_STR(t, "");                   /* nothing known: nothing said */
    s.sfi_x10 = 1520, s.kp_x100 = 233, s.a = 8, s.r = 0, s.s = 0, s.g = 1;
    wx_space_text(&s, t, sizeof t);
    CHECK_STR(t, "SFI 152  Kp 2.33  A 8  R0 S0 G1");
    s.r = -1;
    wx_space_text(&s, t, sizeof t);
    CHECK_STR(t, "SFI 152  Kp 2.33  A 8");
}

/* the planner only says what it would fetch (the page asks it only with
 * Wi-Fi joined: it does not know Wi-Fi itself), and why there is nothing */
static void test_planner(void)
{
    struct sbx_wx_status st;
    char url[256];
    uint32_t now = 1797000000u;        /* 2026-12 */
    int r, n = 0, points = 0;

    sbx_wx_reset();
    sbx_wx_set_background(0);
    sbx_wx_set_net(0, 0);
    sbx_wx_set_position(0, 0, 0, "");
    /* no position: only space weather, never the NWS (it needs a place) */
    while (n < 12 && (r = sbx_wx_next(now, 1, url, sizeof url))) {
        n++;
        CHECK(r >= SBX_WX_RES_SCALES && r <= SBX_WX_RES_GEOMAG);
        CHECK(!strncmp(url, "https://services.swpc.noaa.gov/", 31));
    }
    CHECK(n < 12);                      /* each asked once, then nothing due */
    sbx_wx_reset();
    CHECK_EQ(sbx_wx_status(now, &st), 0);
    CHECK_EQ(st.reason, SBX_WX_WHY_WIFI_OFF);
    CHECK_EQ(st.age, -1);
    CHECK_EQ(st.periods, 0);
    CHECK_STR(sbx_wx_reason_text(st.reason), "Wi-Fi is off");
    sbx_wx_set_net(1, 0);
    sbx_wx_status(now, &st);
    CHECK_EQ(st.reason, SBX_WX_WHY_NOT_JOINED);
    sbx_wx_set_net(1, 1);
    sbx_wx_status(now, &st);
    CHECK_EQ(st.reason, SBX_WX_WHY_NO_POSITION);
    for (int r = SBX_WX_WHY_WIFI_OFF; r <= SBX_WX_WHY_WAITING; r++)
        CHECK(sbx_wx_reason_text(r)[0] != 0);   /* never a bare "no data" */
    /* joined, a grid square: the first thing it would ask for is the grid point */
    sbx_wx_set_position(0, 0, 0, "FN31");
    for (n = 0; n < 12 && (r = sbx_wx_next(now, 1, url, sizeof url)); n++)
        if (r == SBX_WX_RES_POINTS) {
            points++;
            CHECK(!strncmp(url, "https://api.weather.gov/points/", 31));
        }
    CHECK_EQ(points, 1);
    sbx_wx_status(now, &st);
    CHECK_EQ(st.pos_src, 2);
    sbx_wx_reset();
}

/* WEATHER.BIN: the library's record read back; anything else refused */
static void test_cache(void)
{
    static uint8_t rec[4096];
    struct sbx_wx_status st;
    uint32_t n = sbx_wx_cache_size();

    CHECK(n > 12 && n <= sizeof rec);
    memset(rec, 0, sizeof rec);
    CHECK_EQ(sbx_wx_cache_load(rec, n), -1);    /* zeros: not a record */
    CHECK_EQ(sbx_wx_cache_load((const uint8_t *)"SB", 2), -1);
#ifndef WX_FAKE_LIB
    sbx_wx_reset();
    CHECK_EQ(sbx_wx_cache_save(rec, n), (int)n);
    CHECK(!memcmp(rec, "SBWX", 4));
    CHECK_EQ(sbx_wx_cache_load(rec, n), 0);
    CHECK_EQ(sbx_wx_cache_load(rec, n - 1), -1);    /* cut short: refused */
    rec[n / 2] ^= 0x55;
    CHECK_EQ(sbx_wx_cache_load(rec, n), -1);        /* damaged: refused */
    CHECK_EQ(sbx_wx_status(1797000000u, &st), 0);
    CHECK_EQ(st.periods, 0);                        /* a refused record changed nothing */
#else
    memcpy(rec, "SBWX", 4);
    rec[8] = 1;
    CHECK_EQ(sbx_wx_cache_load(rec, n), 0);
    CHECK_EQ(sbx_wx_status(1, &st), 0);
    CHECK(st.periods > 0);
#endif
    sbx_wx_reset();
}

int main(void)
{
    test_units();
    test_numbers();
    test_lines();
    test_planner();
    test_cache();
    return check_done("wx");
}
