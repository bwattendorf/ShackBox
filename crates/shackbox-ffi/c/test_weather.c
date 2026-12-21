/* Host check of the WEATHER C interface the way the firmware would use
 * it: the planner asks for each resource, the hand-made answers in
 * crates/weather/tests/data stand in for the network, then the page's
 * getters, the units switch, the why-no-data line, a rate limit, a place
 * outside the US and the cache record; then the library's own HTTP path
 * (request, feed, finish, redirects) on saved real answers.
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shackbox_weather.h"

#define DATA "../../weather/tests/data/"
/* The page's state, lent at an odd address as a heap may give. */
static void *W;
/* The answer buffer, lent per request (sbx_wx_fetch_buf_size()). */
static uint8_t *ABUF;
static uint32_t ABUF_LEN;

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

/* One connection's worth: the saved HTTP answer tests/data/http/<file>
 * fed in pieces of `step`, then the connection ended with `how`. */
static int over_the_wire(uint32_t now, const char *file, uint32_t step, int how)
{
    char host[32];
    uint8_t req[400];
    int n = sbx_wx_request_in(W, host, sizeof host, req, sizeof req);
    if (n <= 0 || (strcmp(host, "api.weather.gov") && strcmp(host, "services.swpc.noaa.gov"))) return 100;
    if (memcmp(req, "GET /", 5) != 0 || !strstr((char *)req, "\r\nUser-Agent: ShackBox\r\n")) return 101;
    uint32_t len = 0;
    uint8_t *b = file ? load(file, &len) : NULL;
    if (file && !b) return 99;
    for (uint32_t i = 0; i < len; i += step) {
        uint32_t k = len - i < step ? len - i : step;
        if (sbx_wx_feed_in(W, b + i, k, ABUF, ABUF_LEN) != SBX_WX_FEED_MORE) break;
    }
    free(b);
    return sbx_wx_finish_in(W, now, how, ABUF, ABUF_LEN);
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
    /* Wi-Fi down (off, or on but not joined): nothing is asked for even
     * with the page open and a position. */
    sbx_wx_set_net_in(W, 0, 0);
    if (sbx_wx_next_in(W, NOW, 1, url, sizeof url) != 0) FAIL("fetched with Wi-Fi off");
    sbx_wx_set_net_in(W, 1, 0);
    if (sbx_wx_next_in(W, NOW, 1, url, sizeof url) != 0) FAIL("fetched with Wi-Fi not joined");
    sbx_wx_set_net_in(W, 1, 1);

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

    /* The library's own HTTP path, on real answers saved once (a made-up
     * position, 40.5 N 75.5 W): request, feed, finish, redirects. */
    ABUF_LEN = sbx_wx_fetch_buf_size();
    if (ABUF_LEN != 16384) FAIL("answer buffer size %u", ABUF_LEN);
    ABUF = malloc(ABUF_LEN);
    if (!ABUF) FAIL("no memory");
    sbx_wx_reset_in(W);
    sbx_wx_set_position_in(W, 1, 40500000, -75500000, NULL);
    t = NOW + 100000;
    {
        char host[32];
        uint8_t req[400];
        if (sbx_wx_request_in(W, host, sizeof host, req, sizeof req) != -1) FAIL("request with nothing started");
        if (sbx_wx_finish_in(W, t, SBX_WX_END_CLOSED, ABUF, ABUF_LEN) != SBX_WX_DONE_BAD_RES) FAIL("finish with nothing started");
    }
    static const struct { int res; const char *file; uint32_t step; } wire[] = {
        { SBX_WX_RES_ALERTS, "http/alerts.http", 1 },
        { SBX_WX_RES_FORECAST, "http/forecast.http", 7 },
        { SBX_WX_RES_STATIONS, "http/stations.http", 3 },   /* chunked */
        { SBX_WX_RES_OBS, "http/obs.http", 1000 },
        { SBX_WX_RES_SCALES, "http/scales.http", 2 },
        { SBX_WX_RES_KP, "http/kp.http", 64 },
        { SBX_WX_RES_F107, "http/f107.http", 1460 },
        { SBX_WX_RES_GEOMAG, "http/geomag.http", 5 },
    };
    res = sbx_wx_next_in(W, t, 1, url, sizeof url);
    if (res != SBX_WX_RES_POINTS || strcmp(url, "https://api.weather.gov/points/40.5,-75.5")) FAIL("wire points %d %s", res, url);
    /* The NWS's precision redirect, then the answer at the new path. */
    int r = over_the_wire(t, "http/redirect_precision.http", 50, SBX_WX_END_CLOSED);
    if (r != SBX_WX_DONE_REDIRECT) FAIL("redirect %d", r);
    {
        char host[32];
        uint8_t req[400];
        int k = sbx_wx_request_in(W, host, sizeof host, req, sizeof req);
        if (k <= 0 || memcmp(req, "GET /points/40.1235,-75.5 HTTP/1.1\r\nHost: api.weather.gov\r\n", 59)) FAIL("redirected request");
    }
    r = over_the_wire(t, "http/points.http", 13, SBX_WX_END_CLOSED);
    if (r != SBX_WX_DONE_OK) FAIL("points over the wire %d", r);
    for (unsigned i = 0; i < sizeof wire / sizeof wire[0]; i++) {
        t += 3;
        res = sbx_wx_next_in(W, t, 1, url, sizeof url);
        if (res != wire[i].res) FAIL("wire order %u: %d (%s)", i, res, url);
        r = over_the_wire(t, wire[i].file, wire[i].step, SBX_WX_END_CLOSED);
        if (r != SBX_WX_DONE_OK) FAIL("%s: %d", wire[i].file, r);
    }
    sbx_wx_status_in(W, t, &st);
    if (st.reason != SBX_WX_WHY_OK || st.periods < 10 || !st.have_current || !st.station[0] || !st.city[0]) FAIL("wire status %d %d %d '%s'", st.reason, st.periods, st.have_current, st.station);
    {
        struct sbx_wx_space wsp;
        sbx_wx_space_in(W, &wsp);
        if (wsp.sfi_x10 <= 0 || wsp.kp_x100 < 0 || wsp.a < 0 || wsp.r < 0) FAIL("wire space %d %d %d %d", wsp.sfi_x10, wsp.kp_x100, wsp.a, wsp.r);
    }
    /* A cut answer, no connection, a 429 over the wire. */
    sbx_wx_reset_in(W);
    t += 10000;
    res = sbx_wx_next_in(W, t, 1, url, sizeof url);
    {
        /* Feed the first half of the points answer, then a reset. */
        uint32_t hlen = 0;
        uint8_t *hb = load("http/points.http", &hlen);
        if (!hb) FAIL("load points");
        if (sbx_wx_feed_in(W, hb, hlen / 2, ABUF, ABUF_LEN) != SBX_WX_FEED_MORE) FAIL("half fed");
        free(hb);
        if (sbx_wx_finish_in(W, t, SBX_WX_END_RESET, ABUF, ABUF_LEN) != SBX_WX_DONE_PARSE) FAIL("cut answer");
    }
    t += 3;
    res = sbx_wx_next_in(W, t, 1, url, sizeof url);
    if (res != SBX_WX_RES_ALERTS) FAIL("after the cut: %d", res);  /* points backs off */
    if (over_the_wire(t, NULL, 1, SBX_WX_END_NO_CONNECTION) != SBX_WX_DONE_NO_ANSWER) FAIL("no connection");
    t += 3;
    res = sbx_wx_next_in(W, t, 1, url, sizeof url);
    {
        static const char a429[] = "HTTP/1.1 429 Too Many Requests\r\nRetry-After: 30\r\nContent-Length: 0\r\n\r\n";
        if (sbx_wx_feed_in(W, (const uint8_t *)a429, sizeof a429 - 1, ABUF, ABUF_LEN) != SBX_WX_FEED_DONE) FAIL("429 fed");
        if (sbx_wx_finish_in(W, t, SBX_WX_END_CLOSED, ABUF, ABUF_LEN) != SBX_WX_DONE_RATE_LIMITED) FAIL("429 over the wire");
    }
    if (sbx_wx_feed_in(W, (const uint8_t *)"x", 1, NULL, 0) != SBX_WX_FEED_ERROR) FAIL("feed without a buffer");
    free(ABUF);

    sbx_wx_work_done(W);
    {
        struct sbx_wx_status d;
        if (sbx_wx_status_in(W, t, &d) != SBX_WX_BAD_WORK) FAIL("done but used");
        char host[32];
        uint8_t req[400], one[8];
        if (sbx_wx_request_in(W, host, sizeof host, req, sizeof req) != SBX_WX_BAD_WORK) FAIL("request after done");
        if (sbx_wx_feed_in(W, (const uint8_t *)"x", 1, one, sizeof one) != SBX_WX_BAD_WORK) FAIL("feed after done");
        if (sbx_wx_finish_in(W, t, SBX_WX_END_CLOSED, one, sizeof one) != SBX_WX_BAD_WORK) FAIL("finish after done");
    }
    free(mem);
    printf("weather: ok (state %u bytes, cache record %u bytes)\n", sbx_wx_work_size(), n);
    return 0;
}
