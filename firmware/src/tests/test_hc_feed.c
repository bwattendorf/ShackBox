/* hc_feed.c: the HamClock web page's feed. UTC from the GPS's date and
 * time (leap years, bad dates refused); the head (our place from the GPS's
 * fix, else the grid set, only 4 of its characters read; UTC only while
 * the GPS's time is current; the mode's name); solar file kinds by name;
 * every call taking the lock gives it back, and a lock not to be had
 * skips the turn. With the host build of shackbox-modes (as test_acars_rx):
 * the library's memory lent from the heap only while Wi-Fi is on (none:
 * stations dropped, the JSON and solar files answered HC_FEED_OFF; a heap
 * without the room: not lent, lent at a later turn that has it; the card's
 * solar files read again once lent; given back whole when Wi-Fi goes off);
 * stations in, the JSON out (head, stations, never half a record at any
 * size), stations expired after an hour, an SWPC file read in, a bad one
 * refused. Made-up calls and grids only. */
#include <stdio.h>
#include "rtos.h"                       /* first: the counted heap the feed lends from */
#include "../app/hc_feed.c"
#include "heap_room.h"
#include "lib.h"
#include "radio.h"
#include "settings.h"
#include "shackbox_hamclock.h"
#include "maiden.h"
#include "timeset.h"
#include "wifi.h"

struct gps_state gps;
struct radio_state radio;
static char set_grid[6];
static uint32_t now_s = 1000;
static int locks, unlocks, refuse;
static int wifi_on, reloads;

uint32_t wifi_address(int *on)
{
    if (on)
        *on = wifi_on;
    return 0;
}

void hc_solar_reload(void)
{
    reloads++;
}

uint32_t world_feed_now(void)
{
    return now_s;
}

void settings_get(struct settings *s)
{
    memset(s, 0, sizeof *s);
    memcpy(s->ft8_grid, set_grid, sizeof s->ft8_grid);
}

int hc_lock(void)
{
    if (refuse)
        return 0;
    locks++;
    return 1;
}

void hc_unlock(void)
{
    unlocks++;
}

#ifdef HC_NO_LIB
/* without the library's PC build: its calls refused, said once below */
uint32_t sbx_hamclock_work_size(void) { return 8; }
int sbx_hamclock_work_init(void *mem, uint32_t len) { (void)mem; (void)len; return -1; }
void sbx_hamclock_work_done(void *work) { (void)work; }
void sbx_hamclock_expire_in(void *work, uint32_t now, uint32_t max_age) { (void)work; (void)now; (void)max_age; }
int sbx_hamclock_spot_in(void *work, const char *call, int src, int fix, const char *grid, int32_t lat_e6,
                         int32_t lon_e6, const char *mode, uint32_t khz, int snr, uint32_t now)
{
    return SBX_HC_BAD_WORK;
}
int sbx_hamclock_solar_file_in(void *work, int kind, const uint8_t *buf, uint32_t len) { return SBX_HC_BAD_WORK; }
int sbx_hamclock_json_in(void *work, uint32_t now, uint32_t utc, int has_own, int32_t own_lat_e6, int32_t own_lon_e6,
                         const char *grid, uint32_t hz, const char *mode, char *out, uint32_t cap)
{
    return SBX_HC_BAD_WORK;
}
void sbx_hamclock_hotspot_expire_in(void *work, uint32_t now, uint32_t max_age) { (void)work; (void)now; (void)max_age; }
int sbx_hamclock_hotspot_caller_in(void *work, const char *call, const char *mode, int dir, uint32_t tg, const char *room,
                                   int fix, const char *grid, int32_t lat_e6, int32_t lon_e6, uint32_t now)
{
    return SBX_HC_BAD_WORK;
}
int sbx_hamclock_hotspot_json_in(void *work, uint32_t now, int on, const char *mode, uint32_t tg, const char *room,
                                 char *out, uint32_t cap)
{
    return SBX_HC_BAD_WORK;
}
int sbx_hamclock_space_rec_in(void *work, const uint8_t *rec, uint32_t rec_len) { return SBX_HC_BAD_WORK; }
int sbx_hamclock_space_kept_json_in(void *work, uint32_t utc, uint32_t now, int wx_why, char *out, uint32_t cap)
{
    return SBX_HC_BAD_WORK;
}
#endif

static void test_unix(void)
{
    CHECK_EQ(hc_unix(2000, 1, 1, 0, 0, 0), 946684800u);    /* the well-known value */
    CHECK_EQ(hc_unix(2000, 3, 1, 0, 0, 0) - hc_unix(2000, 2, 28, 0, 0, 0), 2 * 86400);  /* 2000 leap */
    CHECK_EQ(hc_unix(2024, 3, 1, 0, 0, 0) - hc_unix(2024, 2, 28, 0, 0, 0), 2 * 86400);
    CHECK_EQ(hc_unix(2026, 3, 1, 0, 0, 0) - hc_unix(2026, 2, 28, 0, 0, 0), 86400);
    CHECK_EQ(hc_unix(2100, 3, 1, 0, 0, 0) - hc_unix(2100, 2, 28, 0, 0, 0), 86400);     /* 2100 not */
    CHECK_EQ(hc_unix(2027, 1, 1, 0, 0, 0) - hc_unix(2026, 12, 31, 23, 59, 59), 1);
    CHECK_EQ(hc_unix(2026, 12, 18, 12, 34, 56) - hc_unix(2026, 12, 18, 0, 0, 0), 12 * 3600 + 34 * 60 + 56);
    /* every day of 2000..2104 one day after the one before */
    {
        uint32_t prev = hc_unix(2000, 1, 1, 0, 0, 0);
        int bad = 0, days = 0;

        for (int y = 2000; y <= 2104; y++)
            for (int m = 1; m <= 12; m++)
                for (int d = 1; d <= 31; d++) {
                    uint32_t t = hc_unix(y, m, d, 0, 0, 0);

                    if (!t)
                        continue;
                    days++;
                    if (days > 1 && t - prev != 86400)
                        bad++;
                    prev = t;
                }
        CHECK_EQ(bad, 0);
        CHECK_EQ(days, 105 * 365 + 26);  /* 26 leap years in 2000..2104 */
    }
    CHECK_EQ(hc_unix(1999, 12, 31, 23, 59, 59), 0);
    CHECK_EQ(hc_unix(2026, 2, 29, 0, 0, 0), 0);
    CHECK_EQ(hc_unix(2026, 4, 31, 0, 0, 0), 0);
    CHECK_EQ(hc_unix(2026, 13, 1, 0, 0, 0), 0);
    CHECK_EQ(hc_unix(2026, 0, 1, 0, 0, 0), 0);
    CHECK_EQ(hc_unix(2026, 1, 0, 0, 0, 0), 0);
    CHECK_EQ(hc_unix(2026, 1, 1, 24, 0, 0), 0);
    CHECK_EQ(hc_unix(2026, 1, 1, 0, 60, 0), 0);
    CHECK_EQ(hc_unix(2026, 1, 1, -1, 0, 0), 0);
}

static void gps_at(int on, int fix, int time_ok, uint32_t rmc_ms)
{
    memset(&gps, 0, sizeof gps);
    gps.on = on;
    gps.fix = fix;
    gps.time_ok = time_ok;
    gps.year = 2026, gps.month = 12, gps.day = 18, gps.hh = 12, gps.mm = 0, gps.ss = 0;
    gps.rmc_ms = rmc_ms;
    gps.lat_e6 = 41500000;
    gps.lon_e6 = -73000000;
}

static void test_head(void)
{
    struct hc_head h;
    int32_t lat, lon;
    uint32_t noon = hc_unix(2026, 12, 18, 12, 0, 0);

    /* the GPS's fix and time: its place, no grid (the library works it out), UTC moved on */
    gps_at(1, 1, 1, 50000);
    hc_head_make(&h, &gps, 52500, "FN42", 14074000, RADIO_USB, 777);
    CHECK_EQ(h.at_s, 777);
    CHECK_EQ(h.utc, noon + 2);
    CHECK_EQ(h.has_own, 1);
    CHECK_EQ(h.lat_e6, 41500000);
    CHECK_EQ(h.lon_e6, -73000000);
    CHECK_STR(h.grid, "");
    CHECK_EQ(h.hz, 14074000);
    CHECK_STR(h.mode, "USB");

    /* the time not heard for long: not known; no fix: the grid set */
    gps_at(1, 0, 1, 50000);
    hc_head_make(&h, &gps, 50000 + TIMESET_STALE_MS + 1, "FN42", 0, RADIO_FM, 1);
    CHECK_EQ(h.utc, 0);
    CHECK_EQ(h.has_own, 1);
    CHECK_EQ(maiden_pos("FN42", &lat, &lon), 0);
    CHECK_EQ(h.lat_e6, lat);
    CHECK_EQ(h.lon_e6, lon);
    CHECK_STR(h.grid, "FN42");
    CHECK_STR(h.mode, "FM");

    /* GPS off: its last fix not used; a grid with no 0 after its 4
     * characters: only those read */
    {
        char g6[6] = { 'F', 'N', '3', '1', 'X', 'X' };

        gps_at(0, 1, 1, 0);
        hc_head_make(&h, &gps, 0, g6, 0, RADIO_CW, 1);
        CHECK_EQ(h.has_own, 1);
        CHECK_STR(h.grid, "FN31");
        CHECK_EQ(h.utc, 0);
    }
    /* no place at all */
    hc_head_make(&h, &gps, 0, "ZZ99", 0, RADIO_CW, 1);
    CHECK_EQ(h.has_own, 0);
    hc_head_make(&h, &gps, 0, "FN3", 0, RADIO_CW, 1);
    CHECK_EQ(h.has_own, 0);
    hc_head_make(&h, &gps, 0, "", 0, RADIO_CW, 1);
    CHECK_EQ(h.has_own, 0);
    hc_head_make(&h, &gps, 0, 0, 0, -1, 1);
    CHECK_EQ(h.has_own, 0);
    CHECK_STR(h.mode, "");

    CHECK_STR(hc_mode_name(RADIO_LSB), "LSB");
    CHECK_STR(hc_mode_name(RADIO_NXDN48), "NXDN-N");
    CHECK_STR(hc_mode_name(RADIO_MODES), "");
    /* every mode's name fits */
    for (int m = 0; m < RADIO_MODES; m++)
        CHECK(strlen(hc_mode_name(m)) > 0 && strlen(hc_mode_name(m)) < HC_MODE);
}

static void test_kinds(void)
{
    CHECK_EQ(hc_solar_kind("kp"), SBX_HC_KP_JSON);
    CHECK_EQ(hc_solar_kind("F107"), SBX_HC_F107_JSON);
    CHECK_EQ(hc_solar_kind("xray"), SBX_HC_XRAY_JSON);
    CHECK_EQ(hc_solar_kind("DSolar"), SBX_HC_DAILY_SOLAR);
    CHECK_EQ(hc_solar_kind("dgeomag"), SBX_HC_DAILY_GEOMAG);
    CHECK_EQ(hc_solar_kind("kpx"), -1);
    CHECK_EQ(hc_solar_kind("k"), -1);
    CHECK_EQ(hc_solar_kind(""), -1);
    CHECK_EQ(hc_solar_kind(0), -1);
}

static char out[HC_JSON_MAX + 1];

static void test_lock(void)
{
    /* every call gives the lock back */
    locks = unlocks = 0;
    hc_feed_spot("K1ABC", SBX_HC_FT8, SBX_HC_AT_GRID, "FN42", 0, 0, 0, 14075, -12);
    (void)hc_feed_json(out, sizeof out - 1);
    (void)hc_feed_solar(SBX_HC_KP_JSON, (const uint8_t *)"x", 1);
    hc_feed_poll();
    (void)hc_feed_space(out, sizeof out - 1);
    (void)hc_feed_callers(out, sizeof out - 1);
    (void)hc_feed_wx((const uint8_t *)"x", 1);
    hc_feed_hotspot(1, "DMR", 91, 0);
    hc_feed_caller("K1ABC", "DMR", 1, 91, 0, SBX_HC_NO_PLACE, 0, 0, now_s);
    CHECK_EQ(locks, 9);
    CHECK_EQ(unlocks, 9);
    /* not to be had: skipped, nothing given back */
    refuse = 1;
    locks = unlocks = 0;
    CHECK_EQ(hc_feed_json(out, sizeof out - 1), -1);
    CHECK_EQ(hc_feed_solar(SBX_HC_KP_JSON, (const uint8_t *)"[]", 2), -1);
    hc_feed_spot("K1ABC", SBX_HC_FT8, SBX_HC_AT_GRID, "FN42", 0, 0, 0, 0, 0);
    hc_feed_poll();
    CHECK_EQ(hc_feed_space(out, sizeof out - 1), -1);
    CHECK_EQ(hc_feed_callers(out, sizeof out - 1), -1);
    CHECK_EQ(hc_feed_wx((const uint8_t *)"x", 1), -1);
    hc_feed_hotspot(0, 0, 0, 0);
    hc_feed_caller("K1ABC", "DMR", 1, 91, 0, SBX_HC_NO_PLACE, 0, 0, now_s);
    CHECK_EQ(unlocks, 0);
    refuse = 0;
    CHECK_EQ(hc_feed_space(0, 100), -1);
    CHECK_EQ(hc_feed_callers(0, 100), -1);
    CHECK_EQ(hc_feed_wx(0, 100), -1);
    /* NULLs refused before the lock */
    CHECK_EQ(hc_feed_json(0, 100), -1);
    CHECK_EQ(hc_feed_solar(SBX_HC_KP_JSON, 0, 0), -1);
    CHECK_EQ(locks, 0);
}

#ifndef HC_NO_LIB
/* the JSON is whole: braces and brackets balanced outside strings, ends in } */
static int whole(const char *j, int n)
{
    int depth = 0, str = 0;

    for (int i = 0; i < n; i++) {
        if (str) {
            if (j[i] == '"')
                str = 0;
            continue;
        }
        if (j[i] == '"')
            str = 1;
        else if (j[i] == '{' || j[i] == '[')
            depth++;
        else if (j[i] == '}' || j[i] == ']')
            depth--;
        if (depth < 0)
            return 0;
    }
    return n > 0 && !str && depth == 0 && j[n - 1] == '}';
}

/* @what in @j's first @n bytes */
static int has(const char *j, int n, const char *what)
{
    int w = (int)strlen(what);

    for (int i = 0; i + w <= n; i++)
        if (!memcmp(j + i, what, (unsigned)w))
            return 1;
    return 0;
}

static void test_lend(void)
{
    static const char kp[] = "[{\"time_tag\":\"2026-12-17T21:00:00\",\"Kp\":1.67,\"a_running\":6,\"station_count\":8}]";
    size_t before = xPortGetFreeHeapSize();
    uint32_t need = sbx_hamclock_work_size();
    void *fill;
    int n;

    /* Wi-Fi off: nothing lent, stations dropped, the rest says so */
    wifi_on = 0;
    reloads = 0;
    hc_feed_poll();
    CHECK(!hc_feed_lent());
    hc_feed_spot("K1ABC", SBX_HC_FT8, SBX_HC_AT_GRID, "FN42", 0, 0, 0, 14075, -12);
    CHECK_EQ(hc_feed_json(out, sizeof out - 1), HC_FEED_OFF);
    CHECK_EQ(hc_feed_solar(SBX_HC_KP_JSON, (const uint8_t *)kp, sizeof kp - 1), HC_FEED_OFF);
    CHECK_EQ(xPortGetFreeHeapSize(), before);
    CHECK_EQ(reloads, 0);

    /* on, but the heap without the room: not lent, asked again */
    fill = pvPortMalloc(xPortGetFreeHeapSize() - HEAP_MARGIN - need / 2);
    CHECK(fill != 0);
    wifi_on = 1;
    hc_feed_poll();
    hc_feed_poll();
    CHECK(!hc_feed_lent());
    CHECK_EQ(reloads, 0);
    vPortFree(fill);

    /* room: lent at the next turn, empty, the card's files to be read into it */
    hc_feed_poll();
    CHECK(hc_feed_lent());
    CHECK(xPortGetFreeHeapSize() <= before - need);
    CHECK_EQ(reloads, 1);
    hc_feed_poll();                     /* once only */
    CHECK_EQ(reloads, 1);
    n = hc_feed_json(out, sizeof out - 1);
    CHECK(n > 0 && whole(out, n));
    CHECK(!has(out, n, "K1ABC"));       /* the one heard while off was not kept */
    hc_feed_spot("K1ABC", SBX_HC_FT8, SBX_HC_AT_GRID, "FN42", 0, 0, 0, 14075, -12);
    CHECK_EQ(hc_feed_solar(SBX_HC_KP_JSON, (const uint8_t *)kp, sizeof kp - 1), 0);
    n = hc_feed_json(out, sizeof out - 1);
    CHECK(n > 0 && has(out, n, "K1ABC") && has(out, n, "\"kp\":1.67"));

    /* off: given back whole, the stations gone with it */
    wifi_on = 0;
    hc_feed_poll();
    CHECK(!hc_feed_lent());
    CHECK_EQ(xPortGetFreeHeapSize(), before);
    CHECK_EQ(hc_feed_json(out, sizeof out - 1), HC_FEED_OFF);
    wifi_on = 1;
    hc_feed_poll();
    n = hc_feed_json(out, sizeof out - 1);
    CHECK(n > 0 && !has(out, n, "K1ABC") && !has(out, n, "\"kp\""));
    wifi_on = 0;
    hc_feed_poll();
}

/* the solar panel and the hotspot's callers */
static void test_panels(void)
{
    static const char kp[] = "[{\"time_tag\":\"2026-12-17T21:00:00\",\"Kp\":1.67,\"a_running\":6,\"station_count\":8}]";
    char call[] = "K1AAA";
    int n, last = 0;

    wifi_on = 0;
    hc_feed_poll();
    CHECK_EQ(hc_feed_space(out, sizeof out - 1), HC_FEED_OFF);
    CHECK_EQ(hc_feed_callers(out, sizeof out - 1), HC_FEED_OFF);
    CHECK_EQ(hc_feed_wx((const uint8_t *)"x", 1), HC_FEED_OFF);
    CHECK(HC_SPACE_MAX == SBX_HC_SPACE_MAX);

    wifi_on = 1;
    now_s = 20000;
    hc_feed_poll();
    /* nothing known: said, whole, no band guessed */
    n = hc_feed_space(out, HC_SPACE_MAX);
    CHECK(n > 0 && whole(out, n));
    CHECK(has(out, n, "\"ok\":false") && has(out, n, "\"why\":1") && !has(out, n, "\"good\""));
    CHECK_EQ(hc_feed_wx((const uint8_t *)"not a record", 12), -1);
    CHECK_EQ(hc_feed_solar(SBX_HC_KP_JSON, (const uint8_t *)kp, sizeof kp - 1), 0);
    n = hc_feed_space(out, HC_SPACE_MAX);
    CHECK(n > 0 && whole(out, n) && has(out, n, "\"ok\":true") && has(out, n, "\"kp\":1.67"));

    /* the hotspot off, on, linked to a talk group, to a room */
    hc_feed_hotspot(0, 0, 0, 0);
    n = hc_feed_callers(out, HC_HOT_MAX);
    CHECK(n > 0 && whole(out, n) && has(out, n, "\"on\":false") && has(out, n, "\"callers\":[]"));
    hc_feed_hotspot(1, "DMR", 3100, "TS2");
    n = hc_feed_callers(out, HC_HOT_MAX);
    CHECK(has(out, n, "\"on\":true") && has(out, n, "\"mode\":\"DMR\"") && has(out, n, "\"tg\":3100") && !has(out, n, "TS2"));
    hc_feed_hotspot(1, "M17", 0, "M17-ABC A");
    n = hc_feed_callers(out, HC_HOT_MAX);
    CHECK(has(out, n, "\"room\":\"M17-ABC A\""));
    hc_feed_hotspot(1, "YSF", 0, "bad\"room");       /* left out, the rest still sent */
    n = hc_feed_callers(out, HC_HOT_MAX);
    CHECK(n > 0 && whole(out, n) && has(out, n, "\"mode\":\"YSF\"") && !has(out, n, "bad"));

    hc_feed_caller("N0CALL", "DMR", 1, 91, "", SBX_HC_AT_PREFIX, 39000000, -98000000, now_s - 30);
    hc_feed_caller("K1ABC", "M17", 0, 0, "ALL", SBX_HC_NO_PLACE, 0, 0, now_s);
    hc_feed_caller("K1XYZ", "YSF", 1, 0, "bad\"room", SBX_HC_AT_POS, 42500000, -71000000, now_s);
    hc_feed_caller("no good!", "DMR", 1, 91, 0, SBX_HC_NO_PLACE, 0, 0, now_s);
    n = hc_feed_callers(out, HC_HOT_MAX);
    CHECK(n > 0 && whole(out, n));
    CHECK(has(out, n, "\"call\":\"N0CALL\"") && has(out, n, "\"tg\":91") && has(out, n, "\"age\":30"));
    CHECK(has(out, n, "\"dir\":\"rf\"") && has(out, n, "\"room\":\"ALL\"") && has(out, n, "K1XYZ") && !has(out, n, "bad"));
    CHECK(!has(out, n, "no good"));
    /* the most there can be fits; at every size whole or nothing */
    for (int i = 0; i < 16; i++) {
        call[2] = (char)('A' + i);
        hc_feed_caller(call, "D-STAR", 1, 0, "ABCDEFGHIJKLMNOP", SBX_HC_AT_POS, -42500000, -171000000, now_s);
    }
    n = hc_feed_callers(out, HC_HOT_MAX);
    CHECK(n > 0 && whole(out, n) && has(out, n, "K1AAA") && has(out, n, "K1PAA"));
    for (uint32_t cap = 0; cap <= (uint32_t)n; cap++) {
        int k = hc_feed_callers(out, cap);

        if (k > 0 && (!whole(out, k) || k > (int)cap || k < last)) {
            CHECK(!"the callers whole at every size");
            break;
        }
        if (k > 0)
            last = k;
    }
    CHECK_EQ(last, n);
    /* an hour on: gone */
    now_s += HC_EXPIRE_S + 61;
    hc_feed_poll();
    n = hc_feed_callers(out, HC_HOT_MAX);
    CHECK(n > 0 && has(out, n, "\"callers\":[]"));
    wifi_on = 0;
    hc_feed_poll();
}

static void test_feed(void)
{
    static const char kp[] = "[{\"time_tag\":\"2026-12-17T21:00:00\",\"Kp\":1.67,\"a_running\":6,\"station_count\":8}]";
    int n, last = 0;

    /* a fresh feed: Wi-Fi switched on */
    wifi_on = 1;
    hc_feed_poll();
    CHECK(hc_feed_lent());
    now_s = 5000;
    memcpy(set_grid, "FN31", 4);
    gps_at(1, 0, 1, 1000);
    host_rtos_ticks = 1500;
    radio.hz = 14074000;
    radio.mode = RADIO_USB;
    hc_feed_poll();
    hc_feed_spot("K1ABC", SBX_HC_FT8, SBX_HC_AT_GRID, "FN42", 0, 0, 0, 14075, -12);
    hc_feed_spot("N0CALL-9", SBX_HC_APRS, SBX_HC_AT_POS, 0, 41250000, -72750000, 0, 144390, SBX_HC_NO_SNR);
    hc_feed_spot("N0CALL", SBX_HC_DV, SBX_HC_AT_PREFIX, 0, 39000000, -98000000, "DMR", 0, SBX_HC_NO_SNR);
    hc_feed_spot("bad call!", SBX_HC_FT8, SBX_HC_AT_GRID, "FN42", 0, 0, 0, 0, 0);   /* refused */
    now_s = 5010;
    n = hc_feed_json(out, sizeof out - 1);
    CHECK(n > 0 && whole(out, n));
    CHECK(has(out, n, "\"v\":1"));
    CHECK(has(out, n, "\"now\":5010"));
    /* UTC: the GPS's at the poll, 10 s on */
    {
        char want[32];

        snprintf(want, sizeof want, "\"utc\":%u", (unsigned)(hc_unix(2026, 12, 18, 12, 0, 0) + 10));
        CHECK(has(out, n, want));
    }
    CHECK(has(out, n, "\"grid\":\"FN31"));
    CHECK(has(out, n, "\"hz\":14074000"));
    CHECK(has(out, n, "\"band\":\"20m\""));
    CHECK(has(out, n, "\"mode\":\"USB\""));
    CHECK(has(out, n, "\"call\":\"K1ABC\""));
    CHECK(has(out, n, "\"snr\":-12"));
    CHECK(has(out, n, "\"call\":\"N0CALL-9\""));
    CHECK(has(out, n, "\"mode\":\"DMR\""));
    CHECK(has(out, n, "\"fix\":\"prefix\""));
    CHECK(!has(out, n, "bad call"));
    CHECK(!has(out, n, "\"solar\""));
    /* at every size: whole JSON or nothing, longer with more room */
    for (uint32_t cap = 0; cap <= (uint32_t)n; cap++) {
        int k = hc_feed_json(out, cap);

        if (k > 0 && (!whole(out, k) || k > (int)cap || k < last)) {
            CHECK(!"whole and growing at every size");
            break;
        }
        if (k > 0)
            last = k;
    }
    CHECK_EQ(last, n);

    /* an SWPC file: its values in the feed; a bad one refused */
    CHECK_EQ(hc_feed_solar(SBX_HC_KP_JSON, (const uint8_t *)kp, sizeof kp - 1), 0);
    CHECK_EQ(hc_feed_solar(SBX_HC_KP_JSON, (const uint8_t *)kp, 20), -1);
    CHECK_EQ(hc_feed_solar(99, (const uint8_t *)kp, sizeof kp - 1), -1);
    n = hc_feed_json(out, sizeof out - 1);
    CHECK(n > 0 && whole(out, n));
    CHECK(has(out, n, "\"kp\":1.67"));

    /* no GPS time, no grid, no frequency: those left out */
    memset(set_grid, 0, sizeof set_grid);
    gps_at(0, 0, 0, 0);
    radio.hz = 0;
    hc_feed_poll();
    n = hc_feed_json(out, sizeof out - 1);
    CHECK(n > 0 && whole(out, n));
    CHECK(!has(out, n, "\"utc\""));
    CHECK(!has(out, n, "\"own\""));
    CHECK(!has(out, n, "\"radio\""));

    /* an hour on: gone, at the next minute's expiry */
    now_s = 5000 + HC_EXPIRE_S + 61;
    hc_feed_poll();
    n = hc_feed_json(out, sizeof out - 1);
    CHECK(n > 0 && whole(out, n));
    CHECK(!has(out, n, "K1ABC"));
    CHECK(!has(out, n, "N0CALL"));
    wifi_on = 0;
    hc_feed_poll();
    CHECK(!hc_feed_lent());
}
#endif

int main(void)
{
    test_unix();
    test_head();
    test_kinds();
    test_lock();
#ifdef HC_NO_LIB
    printf("test_hc_feed: no PC build of shackbox-modes with sbx_hamclock_*: the feed itself not tested\n");
#else
    test_lend();
    test_panels();
    test_feed();
#endif
    return check_done("test_hc_feed");
}
