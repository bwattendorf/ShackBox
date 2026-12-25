/* "Who heard my call" in the firmware: see heard_run.h. The Wi-Fi task
 * drives the planner and keeps the map's spots; the GUI task (world_ui.c)
 * copies them to draw. */
#define LOG_TAG "heard"
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "gps.h"
#include "settings.h"
#include "timeset.h"
#include "hc_feed.h"                    /* hc_unix */
#include "wspr_rx.h"                    /* our grid (GPS, else the settings) */
#include "heard.h"
#include "heard_run.h"
#include "shackbox_heard.h"
#include "https_get.h"
#include "../wifi/wifi.h"

void heard_run_settings(struct heard_run_set *out)
{
    SETTINGS_FIELD(ft8_call, &out->ft8_call);
    SETTINGS_FIELD(heard, &out->heard);
}

#if HEARD_BUILD

/* the map the GUI draws, and the planner's times: the Wi-Fi task's, read
 * by the GUI under a brief critical section (heard_run_feed / _snapshot) */
static struct heard_map map;
static struct heard_plan plan;
static int started;
static uint32_t last_s = 0xFFFFFFFFu;

/* what the console sees, taken each second here (never the map read from
 * the console's task) */
static volatile struct {
    int on, ready, built;
    int32_t wait_s;
    int n;
    uint32_t fetches;                   /* queries the planner sent */
} seen;

/* the GPS's UTC, Unix seconds; 0 not known (as pskrep_run.c's) */
static uint32_t utc_now(uint32_t now_ms)
{
    uint32_t at, t;
    int y, mo, d, hh, mm, ss;

    if (!timeset_ok(&gps, now_ms))
        return 0;
    do {
        at = gps.rmc_ms;
        y = gps.year, mo = gps.month, d = gps.day;
        hh = gps.hh, mm = gps.mm, ss = gps.ss;
    } while (at != gps.rmc_ms);
    t = hc_unix(y, mo, d, hh, mm, ss);
    return t ? t + (now_ms - at) / 1000u : 0;
}

/* The HTTPS fetch itself is NOT WIRED YET: no firmware opens the socket to
 * wspr.live or PSKReporter. The planner, the query (https_get_build over
 * the library's target) and the pacing are here; when the transport lands
 * -- wifi/tcp_stream.h, secure, the same path the weather and propagation
 * fetches will share -- it sends @req, reads the answer (https_get_status
 * / _body_offset / _content_length), and hands the body to
 * sbx_heard_parse_* -> heard_run_feed -> the cache write. Until then this
 * does nothing and nothing is fetched. Returns 0 (no body). */
static int heard_fetch(int which, const char *req, int req_len)
{
    (void)which;
    (void)req;
    (void)req_len;
    return 0;                           /* stub: the socket is not wired */
}

/* build a due query into @target and send it (the stub). The planner is
 * paced on the attempt, so a query is tried at most once an interval. */
static void do_query(int which, const char *call, int call_len, int64_t utc)
{
    char target[512];
    char req[640];
    int32_t tn;
    int rn;
    const char *host;

    if (which == HEARD_DO_WSPR) {
        host = sbx_heard_wspr_host();
        /* one byte kept for the NUL below */
        tn = sbx_heard_wspr_query((const uint8_t *)call, (uint32_t)call_len, 24, 200, (uint8_t *)target,
                                  sizeof target - 1);
    } else {
        host = sbx_heard_psk_host();
        tn = sbx_heard_psk_query((const uint8_t *)call, (uint32_t)call_len, 86400, 200, 0, 0, (uint8_t *)target,
                                 sizeof target - 1);
    }
    if (tn <= 0 || tn >= (int32_t)sizeof target)        /* refused (bad call, no room), or oddly long */
        return;
    target[tn] = 0;
    rn = https_get_build(req, sizeof req, host, 443, target, HEARD_USER_AGENT, 0);
    (void)heard_fetch(which, req, rn > 0 ? rn : 0);
    heard_plan_sent(&plan, which, utc);
    seen.fetches++;
    if (!seen.built) {
        seen.built = 1;
        LOGI("Heard Map: the query is built and paced, but the HTTPS fetch is not wired yet; nothing fetched "
             "(docs/cloud/heard-fetch.md)");
    }
}

void heard_run_poll(uint32_t now_ms, const struct heard_run_set *s)
{
    uint32_t mono_s = now_ms / 1000u;
    struct heard_in in;
    char call[sizeof s->ft8_call + 1], grid[8];
    int64_t utc;
    int act, ready, call_len;

    if (mono_s == last_s)
        return;
    last_s = mono_s;
    if (!started) {
        heard_plan_init(&plan);
        started = 1;
    }
    utc = (int64_t)utc_now(now_ms);
    memcpy(call, s->ft8_call, sizeof s->ft8_call);
    call[sizeof s->ft8_call] = 0;
    wspr_rx_grid(grid);                 /* the GPS's, else the settings' */
    call_len = (int)strlen(call);
    ready = heard_active(s->heard) && call[0] && grid[0] && wifi_address(0) != 0;

    in.on = heard_active(s->heard);
    in.ready = ready;
    in.now_utc = utc;
    in.wspr_min_s = sbx_heard_wspr_min_interval_s();
    in.psk_min_s = sbx_heard_psk_min_interval_s();
    act = heard_plan_step(&plan, &in);
    if (act != HEARD_DO_NONE)
        do_query(act, call, call_len, utc);

    taskENTER_CRITICAL();
    seen.on = heard_active(s->heard);
    seen.ready = ready;
    seen.wait_s = heard_plan_wait_s(&plan, &in);
    seen.n = map.n;
    taskEXIT_CRITICAL();
}

void heard_run_feed(const sbx_heard_spot *sp, int n, int have_own, int32_t own_lat_e6, int32_t own_lon_e6,
                    int64_t as_of_utc)
{
    if (n < 0)
        n = 0;
    if (n > HEARD_MAX)
        n = HEARD_MAX;
    taskENTER_CRITICAL();
    if (sp && n > 0)
        memcpy(map.s, sp, sizeof(sbx_heard_spot) * (unsigned)n);
    map.n = n;
    map.have_own = have_own ? 1 : 0;
    map.own_lat_e6 = own_lat_e6;
    map.own_lon_e6 = own_lon_e6;
    map.as_of_utc = as_of_utc;
    map.seq++;
    taskEXIT_CRITICAL();
}

void heard_run_snapshot(struct heard_map *out)
{
    if (!out)
        return;
    taskENTER_CRITICAL();
    *out = map;
    taskEXIT_CRITICAL();
}

uint32_t heard_run_seq(void)
{
    uint32_t v;

    taskENTER_CRITICAL();
    v = map.seq;
    taskEXIT_CRITICAL();
    return v;
}

void heard_run_info(void)
{
    int on, ready, n;
    int32_t wait_s;
    uint32_t fetches;

    taskENTER_CRITICAL();
    on = seen.on;
    ready = seen.ready;
    wait_s = seen.wait_s;
    n = seen.n;
    fetches = seen.fetches;
    taskEXIT_CRITICAL();
    if (!HEARD_FETCH_WIRED) {
        say("heard: not yet: the HTTPS fetch is not wired, so SET > Function > Heard Map is greyed and nothing "
            "is fetched (docs/cloud/heard-fetch.md)\n");
        return;
    }
    if (!on) {
        say("heard: off (SET > Function > Heard Map ON; a call, a locator and Wi-Fi needed); %d spots on the map\n",
            n);
        return;
    }
    say("heard: on, %s; %d stations on the map; %lu queries paced; the HTTPS fetch is not wired yet "
        "(docs/cloud/heard-fetch.md)%s",
        ready ? "ready" : "waiting for a call, a locator, Wi-Fi or the time", n, (unsigned long)fetches, "");
    if (ready && wait_s >= 0)
        say(", next query in %ld s\n", (long)wait_s);
    else
        say("\n");
}

#else /* !HEARD_BUILD */

void heard_run_poll(uint32_t now_ms, const struct heard_run_set *s)
{
    (void)now_ms;
    (void)s;
}

void heard_run_feed(const sbx_heard_spot *sp, int n, int have_own, int32_t own_lat_e6, int32_t own_lon_e6,
                    int64_t as_of_utc)
{
    (void)sp;
    (void)n;
    (void)have_own;
    (void)own_lat_e6;
    (void)own_lon_e6;
    (void)as_of_utc;
}

void heard_run_snapshot(struct heard_map *out)
{
    if (out) {
        struct heard_map z = { 0 };

        *out = z;
    }
}

uint32_t heard_run_seq(void)
{
    return 0;
}

void heard_run_info(void)
{
    say("heard: not in this build (HEARD_BUILD 0, app/heard_run.h)\n");
}

#endif
