/* MENU > DIGITAL > SAT's task: see sat_trk.h */
#define LOG_TAG "sat"
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "fat.h"
#include "gps.h"
#include "heap_room.h"
#include "kit_radio.h"
#include "kit_uplink.h"
#include "log.h"
#include "maiden.h"
#include "remote.h"
#include "sat_list.h"
#include "sat_look.h"
#include "sat_trk.h"
#include "sat_tune.h"
#include "sat_up.h"
#include "settings.h"
#include "timeset.h"
#include "sd_paths.h"

#define STACK      1024                 /* words: 4 kB. Measured (gcc -fstack-usage): the task
                                         * 248 bytes, sat_list_build 992 (+ sat_tle_parse 72),
                                         * sat_orbit_init 784; the search: sat_next_pass 224,
                                         * probe 72, view 208, sat_orbit_prop 360; log_write
                                         * 632: under 2 kB with the saved VFP context. Each
                                         * stop logs what was never used */
#define SLICE_MS   50                   /* the dial turned: looked at within this */
#define TICK_MS    250                  /* the look, and TRACK, four times a second */
#define BUDGET_MS  60                   /* pass searching at most this long a tick */
#define DAY_MS     86400000LL
#define HOLD_MS    (10 * 60000LL)       /* TRACK holds the AOS frequency this long before */
#define RETRY_MS   3600000LL            /* no pass in the 24 h: searched again an hour on */
#define MOVED_E6   20000                /* our place moved this far (0.02 deg): passes again */

/* the page's requests */
static struct {
    int open, track, sel;
    int up, trim, arm;
    int32_t turn;                       /* the dial's Hz not yet taken by the task */
    int picked;                         /* 1: the operator touched a row; else the soonest pass */
    int centre;                         /* back to the downlink listed first */
} want = { .sel = -1 };
static struct sat_status st;            /* the results, under the critical section */
static TaskHandle_t task;

/* the files: read by the remote task, handed over */
static volatile int file_want;          /* 1: read them */
static volatile int file_res;           /* 0 not yet, else SAT_ST_OK or why not */
static char *tle_buf, *sats_buf;        /* the reader's to make, the task's to free */
static uint32_t tle_n, sats_n;

struct ctx {
    struct sat_set set;
    struct sat_pass pass[SAT_MAX];
    int64_t retry[SAT_MAX];             /* 0: pass[] good while it lasts; > 0 none till then; < 0 bad */
    struct sat_orbit orb;               /* scratch for the search */
    struct sat_orbit sel_orb;           /* the chosen one */
    int sel_ok, sel_for;                /* sel_orb is set up for satellite sel_for */
    int64_t path_aos;                   /* the path drawn is the pass from this AOS */
    struct sat_obs obs;
    int have_obs;
    int32_t obs_lat, obs_lon;
    struct settings set_copy;
    struct sat_tune tune;
    int tracking, mode_sent, track_for;
    int up_live;                        /* this turn said where the PTT sends */
    int loaded;
    struct sat_status out;              /* made here, then copied to st */
};

/* ------------------------------------------------- the card (remote task) */

static int read_file(uint32_t dir, const char *name, uint32_t max, char **buf, uint32_t *n)
{
    uint32_t cluster, size, room;
    char *b;

    *buf = 0;
    *n = 0;
    if (fat_find_in(dir, name, 0, &cluster, &size))
        return SAT_ST_NOFILE;
    if (size > max) {
        LOGW("%s: %lu bytes, past %lu", name, (unsigned long)size, (unsigned long)max);
        return SAT_ST_TOOBIG;
    }
    room = (size + 511) / 512 * 512;    /* whole sectors are read */
    if (!room)
        room = 512;
    if (!heap_room(room) || !(b = pvPortMalloc(room)))
        return SAT_ST_NOMEM;
    if (size && fat_load(cluster, size, (uint8_t *)b, room)) {
        vPortFree(b);
        LOGW("%s: not read", name);
        return SAT_ST_TOOBIG;
    }
    *buf = b;
    *n = size;
    return SAT_ST_OK;
}

static int load(void)
{
    uint32_t dir, size;
    int r;

    if (!ic705_dir && card_open())
        return SAT_ST_NOCARD;
    if (!ic705_dir)
        return SAT_ST_NOCARD;
    if (fat_find_in(ic705_dir, SDP_SAT_DIR, 1, &dir, &size))
        return SAT_ST_NOFILE;
    r = read_file(dir, SDP_SAT_TLE, SAT_TLE_MAX, &tle_buf, &tle_n);
    if (r != SAT_ST_OK)
        return r;
    r = read_file(dir, SDP_SAT_SATS, SAT_SATS_MAX, &sats_buf, &sats_n);
    if (r == SAT_ST_NOFILE)             /* optional */
        r = SAT_ST_OK;
    if (r != SAT_ST_OK) {
        vPortFree(tle_buf);
        tle_buf = 0;
    }
    LOGI("TLE.TXT %lu bytes, SATS.TXT %s", (unsigned long)tle_n, sats_buf ? "read" : "none");
    return r;
}

static void drop_files(void)
{
    char *a, *b;

    taskENTER_CRITICAL();
    a = tle_buf;
    b = sats_buf;
    tle_buf = sats_buf = 0;
    taskEXIT_CRITICAL();
    if (a)
        vPortFree(a);
    if (b)
        vPortFree(b);
}

void sat_file_poll(void)
{
    int r;

    if (!file_want)
        return;
    drop_files();                       /* left from a read nobody took */
    r = load();
    taskENTER_CRITICAL();
    file_want = 0;
    file_res = r;
    taskEXIT_CRITICAL();
    if (!want.open)                     /* closed meanwhile: nobody will take them */
        drop_files();
}

/* --------------------------------------------------------- the task */

static int64_t utc_now(void)
{
    uint32_t now = (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS, at;
    int y, mo, d, hh, mm, ss;

    if (!timeset_ok(&gps, now))
        return -1;
    do {                                /* the GPS task writes them: a steady copy */
        at = gps.rmc_ms;
        y = gps.year, mo = gps.month, d = gps.day;
        hh = gps.hh, mm = gps.mm, ss = gps.ss;
    } while (at != gps.rmc_ms);
    return (sat_days_from_civil(y, mo, d) * 86400LL + hh * 3600 + mm * 60 + ss) * 1000LL + (int32_t)(now - at);
}

static int kit_mode_of(int m)
{
    switch (m) {
    case SAT_MODE_FM:  return KIT_FM;
    case SAT_MODE_USB: return KIT_USB;
    case SAT_MODE_LSB: return KIT_LSB;
    case SAT_MODE_CW:  return KIT_CW;
    case SAT_MODE_AM:  return KIT_AM;
    default:           return -1;
    }
}

static int16_t deg(double x)
{
    return (int16_t)(x < 0 ? x - 0.5 : x + 0.5);
}

/* our place: the fix, else the grid; 0 none */
static int place(struct ctx *c, int32_t *lat, int32_t *lon, int32_t *h, int *from_grid)
{
    if (gps.on && gps.fix) {
        *lat = gps.lat_e6;
        *lon = gps.lon_e6;
        *h = gps.alt_dm / 10;
        *from_grid = 0;
        return 1;
    }
    settings_get(&c->set_copy);
    {
        char g[5] = { c->set_copy.ft8_grid[0], c->set_copy.ft8_grid[1], c->set_copy.ft8_grid[2],
                      c->set_copy.ft8_grid[3], 0 };

        *h = 0;
        *from_grid = 1;
        return !maiden_pos(g, lat, lon);
    }
}

static void search(struct ctx *c, int i, int64_t now)
{
    int r;

    if (sat_orbit_init(&c->orb, &c->set.e[i].tle, 0)) {
        c->retry[i] = -1;
        return;
    }
    r = sat_next_pass(&c->orb, &c->obs, now, now + DAY_MS, 0.0, &c->pass[i]);
    c->retry[i] = r > 0 ? 0 : r == 0 ? now + RETRY_MS : -1;
}

static int stale_pass(const struct ctx *c, int i, int64_t now)
{
    if (c->retry[i] < 0)
        return 0;
    if (c->retry[i] > 0)
        return now >= c->retry[i];
    return c->pass[i].los_ms < now;     /* over: the next one */
}

static void make_rows(struct ctx *c, int64_t now)
{
    struct sat_status *o = &c->out;
    uint8_t used[SAT_MAX] = { 0 };

    o->n_rows = 0;
    o->searched = 0;
    for (int i = 0; i < c->set.n; i++)
        o->searched += !(c->retry[i] > 0 && c->retry[i] <= now);   /* not still due */
    while (o->n_rows < SAT_ROWS) {
        int best = -1;

        for (int i = 0; i < c->set.n; i++)
            if (!used[i] && !c->retry[i] && c->pass[i].los_ms >= now &&
                (best < 0 || c->pass[i].aos_ms < c->pass[best].aos_ms))
                best = i;
        if (best < 0)
            break;
        used[best] = 1;
        {
            struct sat_row *r = &o->rows[o->n_rows++];
            const struct sat_pass *p = &c->pass[best];
            const struct sat_entry *e = &c->set.e[best];

            memcpy(r->name, e->name, sizeof r->name);
            r->name[sizeof r->name - 1] = 0;
            r->sat = (uint8_t)best;
            r->up = p->aos_ms <= now;
            r->mode = e->mode;
            r->age = (uint8_t)sat_tle_age(&e->tle, now);
            r->max_el = deg(p->max_el_deg);
            r->aos_az = deg(p->aos_az_deg);
            r->los_az = deg(p->los_az_deg);
            r->aos_ms = p->aos_ms;
            r->los_ms = p->los_ms;
            r->down_hz = e->down_hz;
        }
    }
}

static int age_note(int age)
{
    switch (age) {
    case SAT_AGE_OLD:    return SAT_NOTE_AGE_OLD;
    case SAT_AGE_STALE:  return SAT_NOTE_AGE_STALE;
    case SAT_AGE_FUTURE: return SAT_NOTE_AGE_FUTURE;
    default:             return SAT_NOTE_NONE;
    }
}

/* UPLINK: where the operator's PTT sends now. Held but for the one case */
static void uplink(struct ctx *c, const struct sat_entry *e, const struct sat_view *v, const struct kit_rx *rx)
{
    static const uint8_t said[] = {
        [KIT_UP_ON] = SAT_UP_ON, [KIT_UP_LOCKED] = SAT_UP_LOCKED, [KIT_UP_SEGMENT] = SAT_UP_REFUSED,
        [KIT_UP_PAIR] = SAT_UP_PAIR, [KIT_UP_TONE] = SAT_UP_REFUSED,
    };
    struct sat_status *o = &c->out;
    struct kit_uplink u = { .down_hz = rx->hz };
    uint32_t at;
    int step = e->mode == SAT_MODE_FM ? 100 : 10;

    if (!o->up_want)
        return;
    o->up_state = SAT_UP_NONE;
    if (!e->up.hz)
        return;
    o->up_state = SAT_UP_OUTSIDE;
    at = sat_up_at(e, c->tune.offset, want.trim);
    if (!at)
        return;
    u.hz = (uint32_t)((sat_uplink_hz(at, v->rate_km_s) + step / 2) / step * step);
    u.centre_hz = e->up.hz;
    u.half_hz = sat_up_room(e);
    u.mode = kit_mode_of(sat_up_mode(e));
    u.tone_dhz = o->up_tone;
    o->up_hz = u.hz;
    o->up_state = SAT_UP_WAITING;
    if (v->el_deg < 0.0 || (rx->mode != kit_mode_of(e->mode) && !kit_uplink_sending()))
        return;                         /* set, or the radio not in its mode (yet) */
    o->up_state = said[kit_uplink_set(&u)];
    c->up_live = 1;                     /* set, or held with its reason */
}

/* the chosen satellite: its look now, its pass's path, TRACK, UPLINK */
static void chosen(struct ctx *c, int64_t now)
{
    struct sat_status *o = &c->out;
    struct sat_view v;
    int s = want.sel;
    const struct sat_entry *e;
    const struct sat_pass *p;

    if ((s < 0 || s >= c->set.n || (!want.picked && !want.track)) && o->n_rows)
        s = want.sel = o->rows[0].sat;
    o->sel = s;
    o->sel_row = -1;
    for (int i = 0; i < o->n_rows; i++)
        if (o->rows[i].sat == s)
            o->sel_row = i;
    if (s < 0 || s >= c->set.n)
        return;
    e = &c->set.e[s];
    if (c->sel_for != s) {
        c->sel_for = s;
        c->sel_ok = !sat_orbit_init(&c->sel_orb, &e->tle, 0);
        c->path_aos = -1;
        o->path_n = 0;
    }
    if (o->note == SAT_NOTE_NONE)
        o->note = age_note(sat_tle_age(&e->tle, now));
    if (!c->sel_ok || sat_view_at(&c->sel_orb, &c->obs, now, &v)) {
        o->note = SAT_NOTE_NO_POSITION;
        return;
    }
    o->have_now = 1;
    o->az_cdeg = (int32_t)(v.az_deg * 100.0);
    o->el_cdeg = (int32_t)(v.el_deg * 100.0);
    o->range_km = (int32_t)v.range_km;
    o->rate_m_s = (int32_t)(v.rate_km_s * 1000.0);
    o->heard_hz = e->down_hz ? (uint32_t)sat_doppler_hz(e->down_hz, v.rate_km_s) : 0;
    /* the pass's path */
    p = c->retry[s] == 0 ? &c->pass[s] : 0;
    if (p && p->aos_ms != c->path_aos) {
        int64_t span = p->los_ms - p->aos_ms;

        c->path_aos = p->aos_ms;
        o->path_n = 0;
        for (int i = 0; i < SAT_PATH; i++) {
            struct sat_view w;

            if (sat_view_at(&c->sel_orb, &c->obs, p->aos_ms + span * i / (SAT_PATH - 1), &w))
                break;
            o->path_az[i] = deg(w.az_deg);
            o->path_el[i] = deg(w.el_deg < 0 ? 0 : w.el_deg);
            o->path_n = i + 1;
        }
    } else if (!p) {
        o->path_n = 0;
        c->path_aos = -1;
    }
    o->up_linear = e->up.half_hz != 0;
    o->up_arm = e->up.arm != 0;
    o->up_tone = want.arm && e->up.arm ? e->up.arm : e->up.tone;
    o->up_mode = (uint8_t)sat_up_mode(e);
    o->up_trim = (int16_t)want.trim;
    /* TRACK: the receive frequency only */
    o->track = want.track;
    o->dial_hz = 0;
    if (!want.track || c->track_for != s) {
        c->tracking = 0;
        c->track_for = s;
    }
    if (!want.track)
        return;
    if (!e->down_hz) {
        o->note = SAT_NOTE_NO_DOWNLINK;
        return;
    }
    if (!c->tracking) {
        sat_tune_start(&c->tune);
        c->tracking = 1;
        c->mode_sent = 0;
    }
    {
        int32_t turn;
        int centre;

        taskENTER_CRITICAL();
        turn = want.turn;
        centre = want.centre;
        want.turn = 0;
        want.centre = 0;
        taskEXIT_CRITICAL();
        if (centre)
            c->tune.offset = 0;
        if (turn)
            sat_tune_turn(&c->tune, turn);
        o->dial_hz = c->tune.offset;
    }
    {
        int64_t heard = -1;
        struct kit_rx rx;
        uint32_t hz;

        if (v.el_deg >= 0.0) {
            heard = o->heard_hz;
        } else if (p && p->aos_ms > now && p->aos_ms - now <= HOLD_MS) {
            struct sat_view a;

            if (!sat_view_at(&c->sel_orb, &c->obs, p->aos_ms, &a))
                heard = sat_doppler_hz(e->down_hz, a.rate_km_s);
        }
        if (heard < 0) {
            o->note = SAT_NOTE_WAITING;
            return;
        }
        kit_rx_get(KIT_RX_MAIN, &rx);
        if (!kit_rx_can(KIT_RX_MAIN, (uint32_t)heard, kit_mode_of(e->mode))) {
            o->note = SAT_NOTE_OUT_OF_BAND;
            return;
        }
        o->tuning = 1;
        uplink(c, e, &v, &rx);
        if (kit_uplink_sending())       /* the receiver is not listening: after the over */
            return;
        hz = sat_tune_step(&c->tune, heard, rx.hz, e->mode == SAT_MODE_FM);
        if (hz) {
            kit_rx_tune(KIT_RX_MAIN, hz, c->mode_sent ? KIT_MODE_KEEP : kit_mode_of(e->mode));
            c->mode_sent = 1;
        }
        o->tuned_hz = c->tune.asked[0];
        o->dial_hz = c->tune.offset;
    }
}

static void look(struct ctx *c)
{
    struct sat_status *o = &c->out;
    int32_t lat, lon, h;
    int64_t now;
    int from_grid;

    o->note = SAT_NOTE_NONE;
    o->have_now = 0;
    o->tuning = 0;
    o->track = want.track;
    o->up_want = want.up;
    o->up_state = SAT_UP_OFF;
    o->up_hz = 0;
    if (!c->loaded) {
        int r = file_res;
        char *t, *s;
        uint32_t tn, sn;

        if (!r) {
            o->state = SAT_ST_READING;
            return;
        }
        if (r != SAT_ST_OK) {
            o->state = r;
            return;
        }
        taskENTER_CRITICAL();
        t = tle_buf;
        s = sats_buf;
        tn = tle_n;
        sn = sats_n;
        tle_buf = sats_buf = 0;
        taskEXIT_CRITICAL();
        sat_list_build(&c->set, t ? t : "", t ? (int)tn : 0, s, s ? (int)sn : 0);
        if (t)
            vPortFree(t);
        if (s)
            vPortFree(s);
        c->loaded = 1;
        o->loaded = c->set.n;
        o->tle_bad = c->set.tle_bad;
        o->sats_bad = c->set.sats_bad;
        o->missing = c->set.missing;
        LOGI("%d satellites (%d element sets, %d refused; %d uplinks not understood)", c->set.n, c->set.tle_sets, c->set.tle_bad, c->set.up_bad);
    }
    if (!c->set.n) {
        o->state = SAT_ST_NOSATS;
        return;
    }
    now = utc_now();
    o->now_ms = now;
    if (now < 0) {
        o->state = SAT_ST_NOTIME;
        return;
    }
    if (!place(c, &lat, &lon, &h, &from_grid)) {
        o->state = SAT_ST_NOPLACE;
        return;
    }
    o->from_grid = from_grid;
    if (!c->have_obs || lat - c->obs_lat > MOVED_E6 || c->obs_lat - lat > MOVED_E6 ||
        lon - c->obs_lon > MOVED_E6 || c->obs_lon - lon > MOVED_E6) {
        sat_obs_set(&c->obs, lat, lon, h);
        c->obs_lat = lat;
        c->obs_lon = lon;
        c->have_obs = 1;
        memset(c->pass, 0, sizeof c->pass);
        for (int i = 0; i < SAT_MAX; i++)
            c->retry[i] = now;          /* all searched again */
        c->path_aos = -1;
    }
    o->state = SAT_ST_OK;
    {   /* the passes: as many satellites as the budget allows */
        TickType_t t0 = xTaskGetTickCount();

        for (int i = 0; i < c->set.n; i++) {
            if (!stale_pass(c, i, now))
                continue;
            search(c, i, now);
            if ((xTaskGetTickCount() - t0) * portTICK_PERIOD_MS >= BUDGET_MS)
                break;
        }
    }
    make_rows(c, now);
    chosen(c, now);
}

/* a turn: whatever stopped it short of an uplink, nothing goes out */
static void step(struct ctx *c)
{
    c->up_live = 0;
    look(c);
    if (!c->up_live)
        kit_uplink_hold();
}

/* closed, and still not wanted: the task ends (its handle let go in the
 * critical section that reads the request, so a new open makes a new one) */
static int leave(void)
{
    int bye;

    taskENTER_CRITICAL();
    bye = !want.open;
    if (bye) {
        task = 0;
        st.state = SAT_ST_OFF;
        st.track = st.tuning = 0;
    }
    taskEXIT_CRITICAL();
    return bye;
}

static void sat_task(void *arg)
{
    struct ctx *c;

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* sat_*.c are built for the VFP */
    c = heap_room(sizeof *c) ? pvPortMalloc(sizeof *c) : 0;
    if (c) {
        memset(c, 0, sizeof *c);
        c->sel_for = -1;
        c->track_for = -1;
        c->path_aos = -1;
    }
    for (;;) {
        if (leave())
            break;
        if (c)
            step(c);
        taskENTER_CRITICAL();
        if (c)
            st = c->out;
        else
            st.state = SAT_ST_NOMEM;
        taskEXIT_CRITICAL();
        for (int ms = 0; ms < TICK_MS; ms += SLICE_MS) {
            vTaskDelay(pdMS_TO_TICKS(SLICE_MS));
            if (want.turn || want.centre || !want.open)
                break;
        }
    }
    LOGI("stopped, %lu bytes of stack never used",
         (unsigned long)(uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t)));
    if (c)
        vPortFree(c);
    vTaskDelete(0);                     /* the stack back to the heap (the idle task frees it) */
}

void sat_trk_open(void)
{
    int make;

    kit_uplink_hold();                  /* a downlink on the dial: no key-up without UPLINK */
    taskENTER_CRITICAL();
    want.open = 1;
    want.track = want.up = want.trim = want.arm = 0;
    want.turn = want.centre = 0;
    file_res = 0;
    file_want = 1;
    st.state = SAT_ST_READING;
    st.n_rows = 0;
    st.path_n = 0;
    st.note = SAT_NOTE_NONE;
    make = !task;
    taskEXIT_CRITICAL();
    if (make) {
        int ok = heap_room(HEAP_TASK(STACK) + sizeof(struct ctx)) &&
                 xTaskCreate(sat_task, "sat", STACK, 0, tskIDLE_PRIORITY + 1, &task) == pdPASS;

        if (!ok) {
            task = 0;
            want.open = 0;
            st.state = SAT_ST_NOMEM;
            LOGE("no room for the satellite task (%u bytes free)", (unsigned)xPortGetFreeHeapSize());
        }
    }
}

void sat_trk_close(void)
{
    taskENTER_CRITICAL();
    want.open = 0;
    want.track = want.up = 0;
    taskEXIT_CRITICAL();
}

void sat_trk_select(int sat)
{
    taskENTER_CRITICAL();
    if (sat != want.sel)
        want.track = want.up = want.trim = want.arm = want.turn = want.centre = 0;      /* a new choice: TRACK asked for again */
    want.sel = sat;
    want.picked = 1;
    taskEXIT_CRITICAL();
}

void sat_trk_track(int on)
{
    taskENTER_CRITICAL();
    want.track = on;
    if (!on)
        want.up = want.turn = want.centre = 0;
    taskEXIT_CRITICAL();
}

void sat_trk_dial(int32_t hz)
{
    taskENTER_CRITICAL();
    if (want.track) {                   /* without TRACK the page tunes nothing */
        hz += want.turn;
        want.turn = hz > 2 * SAT_TUNE_MAX ? 2 * SAT_TUNE_MAX : hz < -2 * SAT_TUNE_MAX ? -2 * SAT_TUNE_MAX : hz;
    }
    taskEXIT_CRITICAL();
}

void sat_trk_centre(void)
{
    taskENTER_CRITICAL();
    want.turn = 0;
    want.centre = want.track;
    taskEXIT_CRITICAL();
}

void sat_trk_uplink(int on)
{
    taskENTER_CRITICAL();
    want.up = on;
    if (on)
        want.track = 1;
    taskEXIT_CRITICAL();
}

void sat_trk_trim(int hz)
{
    int t = want.trim + hz;

    want.trim = t > SAT_UP_TRIM_MAX ? SAT_UP_TRIM_MAX : t < -SAT_UP_TRIM_MAX ? -SAT_UP_TRIM_MAX : t;
}

void sat_trk_arm(int on)
{
    want.arm = on;
}

void sat_trk_get(struct sat_status *out)
{
    taskENTER_CRITICAL();
    *out = st;
    taskEXIT_CRITICAL();
}
