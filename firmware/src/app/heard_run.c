/* "Who heard my call" in the firmware: see heard_run.h. The remote task
 * drives the planner, fetches (net_get.h) and keeps the map's spots and
 * their card file; the GUI task (world_ui.c) copies them to draw. */
#define LOG_TAG "heard"
#include "FreeRTOS.h"
#include "task.h"
#include "fat.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "gps.h"
#include "lookup_net.h"                 /* lookup_net_busy: the operator waits for that one */
#include "maiden.h"
#include "net_get.h"
#include "sd_paths.h"
#include "settings.h"
#include "timeset.h"
#include "wspr_rx.h"                    /* our grid (GPS, else the settings) */
#include "heard.h"
#include "heard_run.h"
#include "shackbox_heard.h"
#include "../wifi/wifi.h"

void heard_run_settings(struct heard_run_set *out)
{
    SETTINGS_FIELD(ft8_call, &out->ft8_call);
    SETTINGS_FIELD(heard, &out->heard);
}

#if HEARD_BUILD

#define DATE         0x5B87             /* 2025-12-07: as cfg_file.c */
#define ANSWER       32768              /* HEARD_ROWS rows, about 150 bytes each here, 250 there */
#define HEARD_ROWS   100
#define WSPR_EVERY_S 300                /* wspr.live allows one much sooner; a new report comes every few minutes */
#define FILE_EVERY_S 600                /* HEARD.BIN written at most so often */

/* the map the GUI draws: the remote task's, read by the GUI under a brief
 * critical section (heard_run_feed / _snapshot) */
static struct heard_map map;
/* the remote task's */
static struct heard_plan plan;
static int started, file_read;
static uint32_t last_s = 0xFFFFFFFFu;
static int fails[2];                    /* in a row: [0] wspr.live, [1] PSKReporter */
static char of[13];                     /* the call the map's spots are of */
static uint32_t filed_s;                /* HEARD.BIN last written, the task's seconds; 0 not yet */
static int unfiled;

/* one fetch: from the heap while it runs */
static struct fetch {
    struct net_get g;
    int which;                          /* HEARD_DO_* */
    int32_t lat_e6, lon_e6;             /* our place when it was asked */
    char path[640];
    sbx_heard_spot in[HEARD_MAX], all[HEARD_MAX];
    uint8_t buf[ANSWER];
} *f;

/* what the console sees */
static volatile struct {
    int on, ready;
    int32_t wait_s;
    int n;
    uint32_t fetches, answers;
    int last;                           /* the last fetch's end, NG_* */
    int http;
} seen;

static const char *name_of(int which)
{
    return which == HEARD_DO_WSPR ? "wspr.live" : "PSKReporter";
}

/* a due query on its way: 1, or 0 not (no heap, or not a call to ask about) */
static int fetch_start(int which, const char *call, const char *grid, uint32_t utc, uint32_t now_ms)
{
    const uint32_t len = (uint32_t)strlen(call);
    const char *host = which == HEARD_DO_WSPR ? sbx_heard_wspr_host() : sbx_heard_psk_host();
    int32_t n;

    if (!heap_room(sizeof *f) || !(f = pvPortMalloc(sizeof *f)))
        return 0;
    f->which = which;
    n = maiden_pos(grid, &f->lat_e6, &f->lon_e6) ? -1
      : which == HEARD_DO_WSPR ? sbx_heard_wspr_query((const uint8_t *)call, len, HEARD_AGE_S / 3600, HEARD_ROWS,
                                                      (uint8_t *)f->path, sizeof f->path - 1)
                               : sbx_heard_psk_query((const uint8_t *)call, len, HEARD_AGE_S, HEARD_ROWS, 0, 0,
                                                     (uint8_t *)f->path, sizeof f->path - 1);
    if (n > 0 && n < (int32_t)sizeof f->path) {
        f->path[n] = 0;
        if (net_get_start(&f->g, host, f->path, HEARD_USER_AGENT, f->buf, sizeof f->buf, utc, now_ms) == NG_BUSY)
            return 1;
    }
    vPortFree(f);
    f = 0;
    return 0;
}

static void fetch_end(void)
{
    net_get_stop(&f->g);
    vPortFree(f);
    f = 0;
}

/* the answer into the map */
static void fetch_take(uint32_t utc)
{
    int src = f->which == HEARD_DO_WSPR ? SBX_HEARD_SRC_WSPR_LIVE : SBX_HEARD_SRC_PSKREPORTER, n, old;
    uint32_t len;
    const uint8_t *body = net_get_body(&f->g, &len);

    n = src == SBX_HEARD_SRC_WSPR_LIVE
      ? sbx_heard_parse_wspr(body, len, f->lat_e6, f->lon_e6, utc, HEARD_AGE_S, f->in, HEARD_MAX)
      : sbx_heard_parse_psk(body, len, f->lat_e6, f->lon_e6, utc, HEARD_AGE_S, f->in, HEARD_MAX);
    if (n < 0)
        n = 0;
    taskENTER_CRITICAL();
    old = map.n;
    memcpy(f->all, map.s, sizeof f->all);
    taskEXIT_CRITICAL();
    n = heard_merge(f->all, old, f->in, n, src);
    heard_run_feed(f->all, n, 1, f->lat_e6, f->lon_e6, utc);
    unfiled = 1;
}

/* a step of the fetch under way */
static void fetch_step(uint32_t utc, uint32_t now_ms)
{
    int r = net_get_step(&f->g, now_ms), which = f->which == HEARD_DO_PSK;

    if (r == NG_BUSY)
        return;
    seen.last = r;
    seen.http = f->g.http;
    if (r == NG_OK || r == NG_CUT) {    /* cut: the rows that came whole, the newest of wspr.live's */
        fetch_take(utc);
        fails[which] = 0;
        seen.answers++;
    } else {
        if (fails[which] < 16)
            fails[which]++;
        LOGW("%s: no answer (%d, HTTP %d)", name_of(f->which), r, f->g.http);
    }
    fetch_end();
}

/* HEARD.BIN as the last run left it, once; nothing while the map has any */
static void file_load(void)
{
    uint32_t dir, cluster, size;
    uint8_t *t;
    int n, own = 0;
    int32_t lat = 0, lon = 0;
    int64_t as_of = 0;

    file_read = 1;
    if ((!ic705_dir && card_open()) || !ic705_dir || sdp_file_dir(SDF_HEARD, &dir) ||
        fat_find_in(dir, sdp_file_name(SDF_HEARD), 0, &cluster, &size) || !size || size > HEARD_CACHE_MAX)
        return;
    n = (int)((size + 511) / 512 * 512);
    if (!heap_room((unsigned)n + sizeof map.s) || !(t = pvPortMalloc((unsigned)n + sizeof map.s)))
        return;
    if (!fat_load(cluster, size, t, (uint32_t)n)) {
        sbx_heard_spot *s = (sbx_heard_spot *)(void *)(t + n);

        n = heard_cache_read(t, size, s, HEARD_MAX, &own, &lat, &lon, &as_of);
        if (n > 0 && !map.n)
            heard_run_feed(s, n, own, lat, lon, as_of);
    }
    vPortFree(t);
}

static void file_save(uint32_t mono_s)
{
    uint32_t dir;
    uint8_t *t;
    int n;

    filed_s = mono_s ? mono_s : 1;
    unfiled = 0;
    if (!ic705_dir || sdp_file_dir(SDF_HEARD, &dir) || !heap_room(HEARD_CACHE_MAX) || !(t = pvPortMalloc(HEARD_CACHE_MAX)))
        return;
    /* the map is written by this task alone: read here without the lock */
    n = heard_cache_write(t, HEARD_CACHE_MAX, map.s, map.n, map.have_own, map.own_lat_e6, map.own_lon_e6, map.as_of_utc);
    if (n > 0 && fat_done(fat_write(dir, sdp_file_name(SDF_HEARD), t, (uint32_t)n, DATE, 0)))
        LOGW("%s: not written", HEARD_FILE);
    vPortFree(t);
}

void heard_run_poll(uint32_t now_ms)
{
    uint32_t mono_s = now_ms / 1000u, utc;
    struct heard_run_set set;
    struct heard_in in;
    char call[sizeof set.ft8_call + 1], grid[8];
    int act, on, ready;

    if (f) {
        if (lookup_net_busy())          /* the operator waits for the one link: this one comes again */
            fetch_end();
        else
            fetch_step(timeset_unix(&gps, now_ms), now_ms);
        if (f)
            return;
    }
    if (mono_s == last_s)
        return;
    last_s = mono_s;
    heard_run_settings(&set);
    on = heard_active(set.heard);
    if (!on) {                          /* OFF (the default): nothing asked, nothing on the map */
        if (seen.on && map.n)
            heard_run_feed(0, 0, 0, 0, 0, 0);
        file_read = 0;
        seen.on = seen.ready = seen.n = 0;
        return;
    }
    if (!started) {
        heard_plan_init(&plan);
        started = 1;
    }
    memcpy(call, set.ft8_call, sizeof set.ft8_call);
    call[sizeof set.ft8_call] = 0;
    if (strcmp(call, of)) {             /* another call than the spots on the map are of */
        if (of[0])
            heard_run_feed(0, 0, 0, 0, 0, 0);
        memcpy(of, call, sizeof of);
    }
    if (!file_read)
        file_load();
    if (unfiled && (!filed_s || mono_s - filed_s >= FILE_EVERY_S))
        file_save(mono_s);
    utc = timeset_unix(&gps, now_ms);
    wspr_rx_grid(grid);                 /* the GPS's, else the settings' */
    ready = call[0] && grid[0] && wifi_address(0) != 0;
    in.on = 1;
    in.ready = ready;
    in.now_utc = utc;
    in.wspr_min_s = sbx_heard_wspr_min_interval_s();
    if (in.wspr_min_s < WSPR_EVERY_S)
        in.wspr_min_s = WSPR_EVERY_S;
    in.wspr_min_s = heard_plan_interval(in.wspr_min_s, fails[0]);
    in.psk_min_s = heard_plan_interval(sbx_heard_psk_min_interval_s(), fails[1]);
    act = lookup_net_busy() ? HEARD_DO_NONE : heard_plan_step(&plan, &in);
    if (act != HEARD_DO_NONE) {
        heard_plan_sent(&plan, act, in.now_utc);        /* the attempt counts, whatever comes of it */
        if (fetch_start(act, call, grid, utc, now_ms))
            seen.fetches++;
    }
    seen.on = 1;
    seen.ready = ready && utc;
    seen.wait_s = heard_plan_wait_s(&plan, &in);
    seen.n = map.n;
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

int heard_run_state(void)
{
    return !seen.on ? HEARD_S_OFF : seen.ready ? HEARD_S_ON : HEARD_S_WAIT;
}

int heard_run_find(const char *call, sbx_heard_spot *out, int64_t *as_of_utc)
{
    unsigned len = (unsigned)strlen(call);
    int found = 0;

    if (!len || len > sizeof map.s[0].call)
        return 0;
    taskENTER_CRITICAL();
    for (int i = 0; i < map.n && !found; i++) {
        const char *c = map.s[i].call;

        if (memcmp(c, call, len) || (len < sizeof map.s[i].call && c[len]))
            continue;
        *out = map.s[i];
        *as_of_utc = map.as_of_utc;
        found = 1;
    }
    taskEXIT_CRITICAL();
    return found;
}

int heard_run_json(char *out, uint32_t cap)
{
    struct heard_map *m;
    int n;

    if (!heap_room(sizeof *m) || !(m = pvPortMalloc(sizeof *m)))
        return 0;
    heard_run_snapshot(m);
    n = heard_json(out, cap, m->s, m->n, heard_run_state(), m->have_own, m->own_lat_e6, m->own_lon_e6,
                   timeset_unix(&gps, (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS)), m->as_of_utc);
    vPortFree(m);
    return n;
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
    if (!HEARD_FETCH_WIRED) {
        say("heard: not in this build (HEARD_FETCH_WIRED 0, app/heard.h)\n");
        return;
    }
    if (!seen.on) {
        say("heard: off (SET > Function > Heard Map ON; a call, a locator and Wi-Fi needed); %d stations on the map\n",
            seen.n);
        return;
    }
    say("heard: on, %s; %d stations on the map; %lu queries, %lu answers", seen.ready ? "ready"
        : "waiting for a call, a locator, Wi-Fi or the time", seen.n, (unsigned long)seen.fetches,
        (unsigned long)seen.answers);
    if (seen.fetches)
        say(", the last: %s", seen.last == NG_OK || seen.last == NG_CUT ? "an answer" : seen.last == NG_NOT_CHECKED
            ? "the server could not be checked (SET > WLAN Set > Root certificates)" : seen.last ? "none" : "under way");
    if (seen.ready && seen.wait_s >= 0)
        say(", next query in %ld s\n", (long)seen.wait_s);
    else
        say("\n");
}

#else /* !HEARD_BUILD */

void heard_run_poll(uint32_t now_ms)
{
    (void)now_ms;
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

int heard_run_state(void)
{
    return HEARD_S_OFF;
}

int heard_run_find(const char *call, sbx_heard_spot *out, int64_t *as_of_utc)
{
    (void)call;
    (void)out;
    (void)as_of_utc;
    return 0;
}

int heard_run_json(char *out, uint32_t cap)
{
    return heard_json(out, cap, 0, 0, HEARD_S_OFF, 0, 0, 0, 0, 0);
}

void heard_run_info(void)
{
    say("heard: not in this build (HEARD_BUILD 0, app/heard_run.h)\n");
}

#endif
