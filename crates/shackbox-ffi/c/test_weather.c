/* Host check of the WEATHER C interface the way the firmware would use
 * it: the planner asks for each resource, the hand-made answers in
 * crates/weather/tests/data stand in for the network, then the page's
 * getters, the units switch, the why-no-data line, a rate limit, a place
 * outside the US and the cache record.
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shackbox_weather.h"

#define DATA "../../weather/tests/data/"
/* The page's state, lent at an odd address as a heap may give. */
static void *W;

#define FAIL(...) do { printf("FAIL weather: " __VA_ARGS__); printf("\n"); return 1; } while (0)

static uint8_t *load(const char *name, uint32_t *len)
{
    char path[256];
    snprintf(path, sizeof path, DATA "%s", name);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t *b = malloc(65536);
    *len = (uint32_t)fread(b, 1, 65536, f);
    fclose(f);
    return b;
}

static int answer(int res, uint32_t now, const char *file)
{
    uint32_t len = 0;
    uint8_t *b = load(file, &len);
    if (!b) return 99;
    int r = sbx_wx_done_in(W, res, now, 200, b, len, -1, -1);
    free(b);
    return r;
}

/* 2026-12-20 16:30 UTC. */
#define NOW 1797784200u

int main(void)
{
    char url[256];
    uint32_t need = sbx_wx_work_size();
    uint8_t *mem = malloc(need + 1);
    if (!mem) FAIL("no memory");
    W = mem + 1;
    if (sbx_wx_work_init(NULL, need) != -1 || sbx_wx_work_init(W, need - 1) != -2) FAIL("refusals");
    if (sbx_wx_next_in(W, NOW, 1, url, sizeof url) != 0 || sbx_wx_units_in(W) != 0) FAIL("not made yet");
    if (sbx_wx_work_init(W, need) != 0) FAIL("init");
    if (strcmp(sbx_wx_user_agent(), "ShackBox") != 0) FAIL("user agent");
    if (strcmp(sbx_wx_accept(SBX_WX_RES_FORECAST), "application/geo+json") != 0) FAIL("accept");

    struct sbx_wx_status st;
    sbx_wx_set_net_in(W, 0, 0);
    sbx_wx_set_position_in(W, 0, 0, 0, NULL);
    sbx_wx_status_in(W, NOW, &st);
    if (st.reason != SBX_WX_WHY_WIFI_OFF || st.age != -1) FAIL("wifi off: %d", st.reason);
    sbx_wx_set_net_in(W, 1, 1);
    sbx_wx_status_in(W, NOW, &st);
    if (st.reason != SBX_WX_WHY_NO_POSITION) FAIL("no position: %d", st.reason);
    /* Page closed, background OFF (default): nothing. */
    if (sbx_wx_next_in(W, NOW, 0, url, sizeof url) != 0) FAIL("fetched with page closed");

    /* A made-up grid, no GPS fix: its centre is used. */
    sbx_wx_set_position_in(W, 0, 0, 0, "FN20");
    sbx_wx_status_in(W, NOW, &st);
    if (st.reason != SBX_WX_WHY_WAITING || st.pos_src != 2) FAIL("waiting: %d %d", st.reason, st.pos_src);

    static const struct { int res; const char *file; const char *url; } steps[] = {
        { SBX_WX_RES_POINTS, "points.json", "https://api.weather.gov/points/40.5,-75" },
        { SBX_WX_RES_ALERTS, "alerts.json", "https://api.weather.gov/alerts/active?point=40.5,-75" },
        { SBX_WX_RES_FORECAST, "forecast.json", "https://api.weather.gov/gridpoints/XYZ/61,87/forecast" },
        { SBX_WX_RES_STATIONS, "stations.json", "https://api.weather.gov/gridpoints/XYZ/61,87/stations" },
        { SBX_WX_RES_OBS, "obs.json", "https://api.weather.gov/stations/KXYZ/observations/latest" },
        { SBX_WX_RES_SCALES, "noaa-scales.json", "https://services.swpc.noaa.gov/products/noaa-scales.json" },
        { SBX_WX_RES_KP, "kp.json", "https://services.swpc.noaa.gov/products/noaa-planetary-k-index.json" },
        { SBX_WX_RES_F107, "f107.json", "https://services.swpc.noaa.gov/json/f107_cm_flux.json" },
        { SBX_WX_RES_GEOMAG, "geomag.txt", "https://services.swpc.noaa.gov/text/daily-geomagnetic-indices.txt" },
    };
    uint32_t t = NOW;
    for (unsigned i = 0; i < sizeof steps / sizeof steps[0]; i++) {
        int res = sbx_wx_next_in(W, t, 1, url, sizeof url);
        if (res != steps[i].res) FAIL("step %u: asked %d", i, res);
        if (strcmp(url, steps[i].url) != 0) FAIL("step %u url %s", i, url);
        /* One request at a time, and not again at once. */
        if (sbx_wx_next_in(W, t + 1, 1, url, sizeof url) != 0) FAIL("two at once");
        int r = answer(res, t, steps[i].file);
        if (r != SBX_WX_DONE_OK) FAIL("step %u done %d", i, r);
        t += 3;
    }
    if (sbx_wx_next_in(W, t, 1, url, sizeof url) != 0) FAIL("more after the round");

    sbx_wx_status_in(W, t, &st);
    if (st.reason != SBX_WX_WHY_OK || st.periods != 7 || st.have_current != 1) FAIL("status %d %d", st.reason, st.periods);
    if (strcmp(st.city, "Sampleton") || strcmp(st.state, "PA") || strcmp(st.station, "KXYZ")) FAIL("place");

    struct sbx_wx_period p;
    if (sbx_wx_period_in(W, 0, &p) || p.temp_x10 != 340 || p.wind_hi_x10 != 100 || p.pop != 20 || strcmp(p.wind_dir_name, "NW") || strcmp(p.name, "This Afternoon"))
        FAIL("period 0 (US): %d %d %d %s", p.temp_x10, p.wind_hi_x10, p.pop, p.wind_dir_name);
    if (sbx_wx_period_in(W, 7, &p) != -1 || sbx_wx_period_in(W, -1, &p) != -1) FAIL("period range");
    if (strcmp(sbx_wx_unit_label_in(W, 0), "F") || strcmp(sbx_wx_unit_label_in(W, 2), "inHg")) FAIL("US labels");

    struct sbx_wx_current c;
    if (sbx_wx_current_in(W, &c) || c.temp_x10 != 300 || c.press != 3001 || c.press_dec != 2 || c.rh != 78 || strcmp(c.text, "Light Snow"))
        FAIL("current (US): %d %d %d", c.temp_x10, c.press, c.rh);

    sbx_wx_set_units_in(W, SBX_WX_UNIT_C | SBX_WX_UNIT_KMH | SBX_WX_UNIT_HPA | SBX_WX_UNIT_KM);
    sbx_wx_period_in(W, 0, &p);
    sbx_wx_current_in(W, &c);
    if (p.temp_x10 != 11 || p.wind_hi_x10 != 161 || c.temp_x10 != -11 || c.press != 10163 || c.press_dec != 1 || c.vis_x10 != 40)
        FAIL("metric: %d %d %d %d %d", p.temp_x10, p.wind_hi_x10, c.temp_x10, c.press, c.vis_x10);
    if (strcmp(sbx_wx_unit_label_in(W, 1), "km/h")) FAIL("metric label");
    sbx_wx_set_units_in(W, 0);

    struct sbx_wx_alert a;
    if (st.alerts != 2 || st.alerts_red != 1) FAIL("alert counts %d %d", st.alerts, st.alerts_red);
    if (sbx_wx_alert_in(W, t, 0, &a) || !a.red || strcmp(a.event, "Winter Storm Warning")) FAIL("alert 0");
    if (sbx_wx_alert_in(W, t, 1, &a) || a.red || strcmp(a.event, "Winter Weather Advisory")) FAIL("alert 1");
    if (sbx_wx_alert_in(W, t, 2, &a) != -1) FAIL("alert 2");

    struct sbx_wx_space s;
    sbx_wx_space_in(W, &s);
    if (s.sfi_x10 != 1523 || s.kp_x100 != 267 || s.a != 10 || s.r != 1 || s.g_fc[2] != 2 || s.r_minor_pct[0] != 35)
        FAIL("space %d %d %d %d", s.sfi_x10, s.kp_x100, s.a, s.r);

    /* Cache: save, forget, load back. */
    uint32_t n = sbx_wx_cache_size();
    uint8_t *rec = malloc(n);
    if (sbx_wx_cache_save_in(W, rec, n - 1) != -1) FAIL("small buffer");
    if (sbx_wx_cache_save_in(W, rec, n) != (int)n) FAIL("save");
    sbx_wx_reset_in(W);
    sbx_wx_status_in(W, t, &st);
    if (st.periods != 0 || st.reason != SBX_WX_WHY_WAITING) FAIL("reset");
    rec[100] ^= 1;
    if (sbx_wx_cache_load_in(W, rec, n) != -1) FAIL("damaged record loaded");
    rec[100] ^= 1;
    if (sbx_wx_cache_load_in(W, rec, n) != 0) FAIL("load");
    /* Hours later with Wi-Fi off: the old forecast and its age. */
    sbx_wx_set_net_in(W, 0, 0);
    sbx_wx_status_in(W, t + 7 * 3600, &st);
    if (st.reason != SBX_WX_WHY_WIFI_OFF || st.periods != 7 || st.age < 7 * 3600) FAIL("offline cache %d %d", st.reason, st.age);
    /* Restored data is not fetched again at once. */
    sbx_wx_set_net_in(W, 1, 1);
    if (sbx_wx_next_in(W, t + 10, 1, url, sizeof url) != 0) FAIL("refetched restored data: %s", url);
    free(rec);

    /* Rate limit: the NWS is held, SWPC still allowed. */
    sbx_wx_reset_in(W);
    int res = sbx_wx_next_in(W, t, 1, url, sizeof url);
    if (res != SBX_WX_RES_POINTS) FAIL("points after reset");
    if (sbx_wx_done_in(W, res, t, 429, NULL, 0, -1, 120) != SBX_WX_DONE_RATE_LIMITED) FAIL("429");
    sbx_wx_status_in(W, t, &st);
    if (st.reason != SBX_WX_WHY_RATE_LIMITED) FAIL("why rate limited %d", st.reason);
    res = sbx_wx_next_in(W, t + 5, 1, url, sizeof url);
    if (res != SBX_WX_RES_SCALES) FAIL("swpc during the hold: %d", res);
    sbx_wx_done_in(W, res, t + 5, 0, NULL, 0, -1, -1);

    /* A place outside the US: 404 from /points. */
    sbx_wx_reset_in(W);
    sbx_wx_set_position_in(W, 1, 51500000, -100000, NULL);
    res = sbx_wx_next_in(W, t, 1, url, sizeof url);
    if (res != SBX_WX_RES_POINTS || strcmp(url, "https://api.weather.gov/points/51.5,-0.1")) FAIL("outside url %s", url);
    uint32_t len;
    uint8_t *b = load("problem_404.json", &len);
    if (sbx_wx_done_in(W, res, t, 404, b, len, -1, -1) != SBX_WX_DONE_OUTSIDE) FAIL("404");
    free(b);
    sbx_wx_status_in(W, t, &st);
    if (st.reason != SBX_WX_WHY_OUTSIDE || strcmp(sbx_wx_reason_text(st.reason), "No NWS forecast for this position (US only)")) FAIL("why outside");

    sbx_wx_work_done(W);
    {
        struct sbx_wx_status d;
        if (sbx_wx_status_in(W, t, &d) != SBX_WX_BAD_WORK) FAIL("done but used");
    }
    free(mem);
    printf("weather: ok (state %u bytes, cache record %u bytes)\n", sbx_wx_work_size(), n);
    return 0;
}
