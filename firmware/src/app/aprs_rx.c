/* APRS receive: see aprs_rx.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "aprs_note.h"
#include "aprs_rx.h"
#include "../modes/dprs.h"
#include "aprs_digi.h"
#include "aprs_tx.h"
#include "gps.h"
#include "heap_room.h"
#include "log.h"
#include "shackbox_aprs.h"
#include "shackbox_radar.h"
#include "radio.h"

#undef LOG_TAG
#define LOG_TAG "aprs"

#define RATE     16000                  /* the feed (radio_want_audio: 48 kHz / 3) */
#define RING_N   (1u << 14)             /* 1 s of it */
#define CHUNK    320                    /* 20 ms in, 30 ms (480 samples) to the modem */
#define POLL_MS  20
#define SNAP_MS  1000
#define HOOK_MS  100                    /* aprs_rx_hook's poll */
#define STACK    8192                   /* words: 32 kB: 17 kB used on a radio with no frame heard
                                         * (the radar on); a good frame adds the library's handlers
                                         * (one 17 kB frame), so each frame's log line says what is left */
#define LIST_MAX 256                    /* the library's table */
/* the radar's stations fade from 30 minutes and are gone at 2 hours */
#define FADE_S   1800
#define EXPIRE_S 7200
#define KEEP_OUT 18                     /* pixels between drawn stations */
#define RING_GAP 36

static int16_t ring[RING_N];
static volatile uint32_t ring_w;
static volatile unsigned want;          /* APRS_RX_* bits: who wants it */
static const struct aprs_rx_hook *volatile hook;
static volatile uint16_t view_w = 400, view_h = 200;
static volatile uint32_t view_scale = 1000;
static volatile unsigned view_seq;
static TaskHandle_t task;
static SemaphoreHandle_t lock;
static struct aprs_snap shared, build;
static volatile uint32_t shared_seq;
static struct aprs_paths paths;         /* the path and time of each sender's last frame */
static struct aprs_pos pos_ring[APRS_POS_N];   /* the world map's positions (aprs_rx_pos) */
static volatile uint32_t pos_seq;
static uint32_t lost;
static volatile int no_mem;             /* the task (or the lock) not made: not the room in the heap */

/* the snapshot's scratch: all the task's */
static struct sbx_radar_item items[LIST_MAX];
static uint32_t age[LIST_MAX];
static uint16_t order[LIST_MAX];
static int32_t dist_m[LIST_MAX];
static int16_t brg[LIST_MAX];

void aprs_rx_sample(int16_t s)
{
    ring[ring_w % RING_N] = s;
    __asm__ volatile("" ::: "memory");  /* the sample in place before the count */
    ring_w++;
}

static void start(void);

/* the task is made when a user asks and none runs (none until APRS or the
 * BBS is used); with no user left it ends, unless the BBS has started */
void aprs_rx_use(unsigned who, int on)
{
    int make;

    if (on && !lock && (!heap_room(256) || !(lock = xSemaphoreCreateMutex()))) {    /* once: kept (aprs_rx_snap) */
        LOGW("no memory for the lock");
        no_mem = 1;
        return;
    }
    taskENTER_CRITICAL();
    want = on ? want | who : want & ~who;
    make = want && !task;
    taskEXIT_CRITICAL();
    if (make)
        start();
}

int aprs_rx_no_mem(void)
{
    return no_mem;
}

void aprs_rx_on(int on)
{
    aprs_rx_use(APRS_RX_PAGE, on);
}

void aprs_rx_hook(const struct aprs_rx_hook *h)
{
    hook = h;
}

void aprs_rx_view(uint16_t w, uint16_t h, uint32_t m_per_px)
{
    if (w != view_w || h != view_h || m_per_px != view_scale) {
        view_w = w;
        view_h = h;
        view_scale = m_per_px;
        view_seq++;
    }
}

uint32_t aprs_rx_seq(void)
{
    return shared_seq;
}

void aprs_rx_snap(struct aprs_snap *out)
{
    if (!lock) {
        memset(out, 0, sizeof *out);
        return;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    memcpy(out, &shared, sizeof *out);
    xSemaphoreGive(lock);
}

uint32_t aprs_rx_pos_seq(void)
{
    return pos_seq;
}

int aprs_rx_pos(uint32_t i, struct aprs_pos *out)
{
    int r = -1;

    taskENTER_CRITICAL();
    if (i < pos_seq && pos_seq - i <= APRS_POS_N) {
        *out = pos_ring[i % APRS_POS_N];
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

static uint32_t now_s(void)
{
    return (uint32_t)(xTaskGetTickCount() / configTICK_RATE_HZ);
}

/* the D-STAR callers' positions (aprs_rx_dstar), the newest of each */
static struct {
    struct dprs_pos p;
    uint32_t at;                        /* now_s() */
    uint8_t fresh;                      /* not with the APRS stations yet */
} dstar[APRS_DSTAR_N];
#define VIA_DSTAR "D-STAR"

void aprs_rx_dstar(const struct dprs_pos *p)
{
    int at = 0;

    if (!p->call[0])
        return;
    for (int i = 0; i < APRS_DSTAR_N; i++) {
        if (!strcmp(dstar[i].p.call, p->call)) {
            at = i;
            break;
        }
        if (!dstar[i].p.call[0] ? dstar[at].p.call[0] : dstar[at].p.call[0] && dstar[i].at < dstar[at].at)
            at = i;                     /* a free one, else the oldest */
    }
    taskENTER_CRITICAL();
    dstar[at].p = *p;
    dstar[at].at = now_s();
    dstar[at].fresh = 1;
    taskEXIT_CRITICAL();
}

/* the new ones to the library's table (the task's); 1: some went */
static int dstar_in(void)
{
    int some = 0;

    for (int i = 0; i < APRS_DSTAR_N; i++) {
        struct dprs_pos p;
        const struct aprs_heard *h;
        uint32_t at;
        char call[APRS_CALL];
        int k;

        if (!dstar[i].fresh)
            continue;
        taskENTER_CRITICAL();
        p = dstar[i].p;
        at = dstar[i].at;
        dstar[i].fresh = 0;
        taskEXIT_CRITICAL();
        for (k = 0; k < APRS_CALL - 1 && p.call[k]; k++)
            call[k] = p.call[k];
        call[k] = 0;
        h = aprs_paths_get(&paths, call);
        if (h && h->at > at)
            continue;                   /* heard on APRS since */
        /* no symbol with GPS data: the plain "X" */
        if (!sbx_aprs_station_place(call, p.lat_e6, p.lon_e6, p.sym[0] ? p.sym[0] : '/', p.sym[1] ? p.sym[1] : '.',
                                    now_s() - at)) {
            aprs_paths_put(&paths, call, VIA_DSTAR, at);
            some = 1;
        }
    }
    return some;
}

/* the stations heard from @since (sbx_aprs_seconds) on, with a position,
 * into the ring (the task's: it calls the library) */
static void positions(uint32_t since)
{
    int n = sbx_aprs_station_count();

    for (int i = 0; i < n && i < LIST_MAX; i++) {
        sbx_aprs_station s;
        struct aprs_pos p;
        const struct aprs_heard *h;
        int k;

        if (sbx_aprs_station_get(i, &s) || s.is_object || s.heard < since)
            continue;
        s.name[sizeof s.name - 1] = 0;
        h = aprs_paths_get(&paths, s.name);
        if (h && !strcmp(h->path, VIA_DSTAR))
            continue;                   /* the map has it from D-STAR already */
        if (!(s.lat >= -90.0 && s.lat <= 90.0 && s.lon >= -180.0 && s.lon <= 180.0) ||
            (s.lat == 0.0 && s.lon == 0.0))
            continue;                   /* none, or not a place */
        for (k = 0; k < APRS_CALL - 1 && s.name[k] && k < (int)sizeof s.name; k++)
            p.call[k] = s.name[k];
        p.call[k] = 0;
        p.lat_e6 = (int32_t)(s.lat * 1e6);
        p.lon_e6 = (int32_t)(s.lon * 1e6);
        taskENTER_CRITICAL();
        pos_ring[pos_seq % APRS_POS_N] = p;
        pos_seq++;
        taskEXIT_CRITICAL();
    }
}

/* each good frame (the library's, from sbx_aprs_rx_samples): its path */
static void frame_in(const char *tnc2, int len)
{
    char src[APRS_CALL], path[APRS_PATH], t[120];
    int n = len < (int)sizeof t - 1 ? len : (int)sizeof t - 1;

    if (!aprs_tnc2_split(tnc2, len, src, path))
        aprs_paths_put(&paths, src, path, now_s());
    memcpy(t, tnc2, (size_t)(n > 0 ? n : 0));
    t[n > 0 ? n : 0] = 0;
    LOGI("%s (stack: %u bytes never used)", t,
         (unsigned)(uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t)));
    aprs_note_frame(tnc2, len);         /* copied for the notices (aprs_note.h), read at the poll */
    if (hook && hook->frame)
        hook->frame(tnc2, len);
}

static void text_end(char *t, int n, int cap)
{
    t[n < 0 ? 0 : n < cap ? n : cap - 1] = 0;
}

/* the page's copy, from the library's table */
static void snapshot(void)
{
    struct aprs_snap *b = &build;
    uint32_t now = sbx_aprs_seconds(), mine = now_s();
    int n = sbx_aprs_station_count(), fix = gps.on && gps.fix;
    int32_t lat = gps.lat_e6, lon = gps.lon_e6;

    if (n > LIST_MAX)
        n = LIST_MAX;
    if (n < 0)
        n = 0;
    memset(b, 0, sizeof *b);
    b->frames = sbx_aprs_frames_ok();
    b->lost = lost;
    b->stations = n;
    b->fix = fix;
    b->m_per_px = view_scale;
    for (int i = 0; i < n; i++) {        /* how old each is: by our clock if we kept it */
        sbx_aprs_station s;
        const struct aprs_heard *h;

        dist_m[i] = -1;
        brg[i] = -1;
        age[i] = 0xFFFFFFFFu;
        if (sbx_aprs_station_get(i, &s))
            continue;
        s.name[sizeof s.name - 1] = 0;
        h = s.is_object ? 0 : aprs_paths_get(&paths, s.name);
        age[i] = h ? mine - h->at : now - s.heard;
    }
    aprs_order(age, n, order);
    if (fix) {
        /* every station's distance: a window wider than the Earth */
        if (!sbx_radar_set(lat, lon, 1000000, 480, 480, 1, 0xFFFFFFFFu)) {
            int k = sbx_radar_items(now, 0, items, LIST_MAX);

            for (int j = 0; j < k; j++)
                if (items[j].station < LIST_MAX) {
                    dist_m[items[j].station] = (int32_t)(items[j].dist_m & 0x7FFFFFFF);
                    brg[items[j].station] = (int16_t)items[j].bearing_deg;
                }
        }
    }
    for (int r = 0; r < n && b->n_rows < APRS_ROWS; r++) {
        int i = order[r];
        sbx_aprs_station s;
        struct aprs_row *w = &b->row[b->n_rows];
        const struct aprs_heard *h;

        if (age[i] == 0xFFFFFFFFu || sbx_aprs_station_get(i, &s))
            continue;
        s.name[sizeof s.name - 1] = 0;
        memcpy(w->call, s.name, sizeof s.name);
        w->call[APRS_CALL - 1] = 0;
        w->sym[0] = s.symbol_table >= ' ' && s.symbol_table < 0x7F ? s.symbol_table : ' ';
        w->sym[1] = s.symbol_code >= ' ' && s.symbol_code < 0x7F ? s.symbol_code : ' ';
        w->age_s = age[i];
        w->brg = brg[i];
        w->dist_m = dist_m[i];
        w->has_pos = s.lat >= -90.0 && s.lat <= 90.0 && s.lon >= -180.0 && s.lon <= 180.0 &&
                     !(s.lat == 0.0 && s.lon == 0.0);
        w->lat_e6 = w->has_pos ? (int32_t)(s.lat * 1e6) : 0;
        w->lon_e6 = w->has_pos ? (int32_t)(s.lon * 1e6) : 0;
        w->course = s.course >= 0 && s.course <= 360 ? s.course : -1;
        w->kmh = s.speed_knots >= 0.0f && s.speed_knots < 2000.0f ? (int16_t)(s.speed_knots * 1.852f + 0.5f) : -1;
        w->alt_m = s.altitude_ft > -2000.0f && s.altitude_ft < 200000.0f ? (int32_t)(s.altitude_ft * 0.3048f) : INT32_MIN;
        if (dist_m[i] >= 0)
            text_end(w->dist, sbx_radar_format_distance((uint32_t)dist_m[i], w->dist, sizeof w->dist - 1),
                     sizeof w->dist);
        text_end(w->comment, sbx_aprs_station_comment(i, w->comment, sizeof w->comment - 1),
                 sizeof w->comment);
        h = s.is_object ? 0 : aprs_paths_get(&paths, w->call);
        if (h)
            memcpy(w->path, h->path, sizeof w->path);
        b->n_rows++;
    }
    if (fix && !sbx_radar_set(lat, lon, view_scale, view_w, view_h, FADE_S, EXPIRE_S)) {
        struct sbx_radar_ring rg[APRS_RINGS];
        int k = sbx_radar_items(now, KEEP_OUT, items, APRS_DOTS);

        for (int j = 0; j < k; j++) {
            struct aprs_dot *d = &b->dot[b->n_dots];
            sbx_aprs_station s;

            if (sbx_aprs_station_get(items[j].station, &s))
                continue;
            s.name[sizeof s.name - 1] = 0;
            d->x = items[j].x;
            d->y = items[j].y;
            d->fade = items[j].fade;
            d->draw = items[j].draw;
            d->sym = items[j].symbol_code >= ' ' && items[j].symbol_code < 0x7F ? (char)items[j].symbol_code : ' ';
            memcpy(d->call, s.name, sizeof s.name);
            d->call[APRS_CALL - 1] = 0;
            b->n_dots++;
        }
        k = sbx_radar_rings(RING_GAP, rg, APRS_RINGS);
        for (int j = 0; j < k && j < APRS_RINGS; j++) {
            struct aprs_ring *g = &b->ring[b->n_rings++];

            g->r = rg[j].radius_px;
            text_end(g->label, sbx_radar_format_distance(rg[j].metres, g->label, sizeof g->label - 1),
                     sizeof g->label);
        }
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    b->seq = shared.seq + 1;
    memcpy(&shared, b, sizeof shared);
    xSemaphoreGive(lock);
    shared_seq = b->seq;
}

/* off, and no user left: the task ends, unless the BBS has started (its
 * hook's poll runs in this task while the BBS runs, its page open or not:
 * bbs.h). The handle let go first (in the critical section that reads
 * want), so that aprs_rx_use makes a new task from then on. */
static int leave(void)
{
    int bye;

    taskENTER_CRITICAL();
    bye = !want && !hook;
    if (bye)
        task = 0;
    taskEXIT_CRITICAL();
    return bye;
}

static void aprs_task(void *arg)
{
    static struct aprs_up up;
    static int16_t out[CHUNK * 3 / 2 + 2];
    uint32_t r = 0, frames = 0, pos_frames = 0, pos_since = 0;
    TickType_t snap_at = 0, hook_at = 0;
    unsigned seen_view = 0, users = 0;
    int on = 0;

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the library is built hard-float (VFP, NEON) */
    sbx_aprs_on_frame(frame_in);
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        aprs_smart_vfp();               /* SmartBeaconing's movement decision (hard-float: this VFP task) */
        aprs_digi_vfp();                /* the digipeater's library work and keying (hard-float too) */
        if (hook && hook->fast)
            hook->fast();
        if (hook && hook->poll && xTaskGetTickCount() - hook_at >= pdMS_TO_TICKS(HOOK_MS)) {
            hook_at = xTaskGetTickCount();
            hook->poll();
        }
        if (want != users) {
            users = want;
            snap_at = 0;                /* a copy at once */
            if (users & APRS_RX_PAGE)
                aprs_note_begin();      /* the notices, while the page is open */
            else
                aprs_note_end();
            if (!!users != on) {        /* the first user, or the last gone */
                on = !!users;
                radio_audio_use(RADIO_AUDIO_APRS, on);
                r = ring_w;
                aprs_up_init(&up);
                sbx_aprs_rx_start();
            }
        }
        if (!on) {
            if (leave())
                break;
            continue;
        }
        if (ring_w - r > RING_N - RATE / 4) {   /* the audio overran: on from the newest */
            r = ring_w;
            lost++;
            sbx_aprs_rx_start();
        }
        while (ring_w - r >= CHUNK) {
            int16_t x[CHUNK];
            int n;

            for (int i = 0; i < CHUNK; i++)
                x[i] = ring[(r + (uint32_t)i) % RING_N];
            r += CHUNK;
            n = aprs_up_run(&up, x, CHUNK, out);
            sbx_aprs_rx_samples(out, n);
        }
        if (sbx_aprs_frames_ok() != pos_frames) {     /* a frame: its station for the world map */
            uint32_t t = sbx_aprs_seconds();

            pos_frames = sbx_aprs_frames_ok();
            positions(pos_since);
            pos_since = t;
        }
        aprs_note_poll(now_s());        /* the frame copied, the positions: notices */
        if (!(users & APRS_RX_PAGE))
            continue;                   /* the BBS alone: no copy for the page */
        if (dstar_in())
            snap_at = 0;                /* a D-STAR caller: a copy at once */
        if (!snap_at || sbx_aprs_frames_ok() != frames || view_seq != seen_view ||
            xTaskGetTickCount() - snap_at >= pdMS_TO_TICKS(SNAP_MS)) {
            frames = sbx_aprs_frames_ok();
            seen_view = view_seq;
            snap_at = xTaskGetTickCount() | 1;
            snapshot();
        }
    }
    aprs_note_end();
    vTaskDelete(0);                     /* the stack back to the heap (the idle task frees it) */
}

static void start(void)
{
    no_mem = !heap_room(HEAP_TASK(STACK)) ||
             xTaskCreate(aprs_task, "aprs", STACK, 0, tskIDLE_PRIORITY + 1, &task) != pdPASS;
    if (no_mem) {
        task = 0;                       /* as ft8: time-sliced */
        LOGW("no room for the task (%u bytes free)", (unsigned)xPortGetFreeHeapSize());
    }
}
