/* MAP.BIN's map state and rendering: see map_render.h */
#include "FreeRTOS.h"
#include "task.h"
#include <string.h>
#include "fat.h"
#include "map_draw.h"
#include "map_render.h"
#include "lib.h"
#include "sd_paths.h"
#include "watchdog.h"
#include "shackbox_map.h"
#include "shackbox_mapfile.h"
#include "world_st.h"

#define DEF_MPP 60u                     /* metres a pixel at a recentre (~23 km across) */
#define DOT_R   2
#define RING_R  4
#define CROSS_R 4
#define SCALE_MAX 90                    /* the scale bar's longest, pixels */
#define SCALE_X 8
#define SCALE_Y (MAP_H - 10)

/* one opened map file */
struct mapf {
    char name[13];
    uint32_t cluster, size;
    struct fat_reader reader;
};

static uint16_t fb[MAP_W * MAP_H];
static uint8_t work[MAP_WORK] __attribute__((aligned(4)));
static uint8_t part[4096] __attribute__((aligned(32)));     /* what the card gives in one read */

static struct mapf meta[MAP_FILES];
static struct sbx_mapinfo2 infos[MAP_FILES];
static int n_files;

static const struct wst_list *stations;
static int32_t me_lat, me_lon;
static int me_have;

/* the window, mirrored here (the Rust library holds the one window) */
static int have_view;
static int view_waits;                  /* made with no place known: ours when it comes, unless moved */

/* the GUI's intents, applied by the poll */
static volatile int in_pan_dx, in_pan_dy, in_zoom, in_recentre, in_focus;

/* the station in focus, by call so it survives the list changing */
static char focus_call[WST_CALL];

/* what the GUI reads */
static struct map_read pub;
static uint32_t gen;

/* ---------------------------------------------------- the card as a source */

static uint32_t src_size(void *ctx)
{
    return ((struct mapf *)ctx)->size;
}

/* A map is up to tens of megabytes: only the tiles drawn are read (each is
 * checked as it is), never the whole file in one go: in this task that took
 * longer than the watchdog waits (rtos/watchdog.c). */
static uint32_t src_read(void *ctx, uint32_t off, uint8_t *buf, uint32_t n)
{
    struct mapf *m = ctx;
    uint32_t done = 0;

    while (n) {
        uint32_t sec = off & ~511u, within = off - sec, take, have = sizeof part;

        if (sec >= m->size)
            break;
        if (have > within + n)
            have = within + n;          /* fat_read_at rounds it up to whole sectors */
        if (have > m->size - sec)
            have = m->size - sec;
        if (have <= within || fat_read_at(&m->reader, sec, part, have))
            break;
        watchdog_feed();                /* a wide view reads for seconds; it ends with its tiles */
        take = have - within;
        if (take > n)
            take = n;
        memcpy(buf + done, part + within, take);
        done += take;
        off += take;
        n -= take;
    }
    return done;
}

static void src_of(int i, struct sbx_mapsrc *s)
{
    s->size = src_size;
    s->read = src_read;
    s->ctx = &meta[i];
}

/* ---------------------------------------------------------------- scanning */

struct scan {
    int n;
};

static int ends_o7m(const char *name)
{
    int k = (int)strlen(name);

    return k >= 4 && (name[k - 4] == '.') && (name[k - 3] == 'O' || name[k - 3] == 'o')
           && (name[k - 2] == '7') && (name[k - 1] == 'M' || name[k - 1] == 'm');
}

static void scan_cb(const char *name, uint32_t size, int is_dir, void *ctx)
{
    struct scan *s = ctx;

    (void)size;
    if (is_dir || !ends_o7m(name) || s->n >= MAP_FILES)
        return;
    for (int i = 0; i < s->n; i++)      /* a name in both folders comes twice */
        if (!strncmp(meta[i].name, name, sizeof meta[i].name - 1))
            return;
    format(meta[s->n].name, sizeof meta[s->n].name, "%s", name);
    meta[s->n].name[sizeof meta[s->n].name - 1] = 0;
    s->n++;
}

int map_render_scan_files(void)
{
    struct scan s = { 0 };

    n_files = 0;
    memset(infos, 0, sizeof infos);
    sdp_each(SDP_MAPS, scan_cb, &s);
    for (int i = 0; i < s.n; i++) {
        uint32_t dir, cluster, size;
        struct sbx_mapsrc src;

        if (sdp_find(SDP_MAPS, meta[i].name, &dir, &cluster, &size))
            continue;                   /* gone between the list and here */
        meta[n_files].cluster = cluster;
        meta[n_files].size = size;
        if (n_files != i)
            format(meta[n_files].name, sizeof meta[n_files].name, "%s", meta[i].name);
        fat_reader_open(&meta[n_files].reader, cluster, size);
        src_of(n_files, &src);
        if (sbx_mapfile_open2(&src, &infos[n_files]) == 0)
            n_files++;                  /* a bad file is left out (version 0) */
    }
    return n_files;
}

/* ------------------------------------------------------------- the drawing */

static void seg_cb(void *ctx, uint8_t kind, int16_t x0, int16_t y0, int16_t x1, int16_t y1)
{
    struct map_fb f = { fb, MAP_W, MAP_H };

    (void)ctx;
    map_draw_map_seg(&f, kind, x0, y0, x1, y1);
}

/* the file that covers the window's centre, or -1 */
static int pick(int32_t lat, int32_t lon)
{
    if (n_files <= 0)
        return -1;
    return sbx_mapfile_pick2(infos, (uint32_t)n_files, lat, lon);
}

/* draw the picked file's lines; the stats' return (-5: a tile was damaged) */
static int draw_map(int which)
{
    struct sbx_mapsrc src;
    struct sbx_mapstats st;

    src_of(which, &src);
    fat_reader_open(&meta[which].reader, meta[which].cluster, meta[which].size);
    return sbx_mapfile_draw_in(work, sizeof work, &src, &infos[which], 0, seg_cb, 0, &st);
}

/* the station in focus (by call): its index in the list, or -1 */
static int focus_index(void)
{
    if (!stations || !focus_call[0])
        return -1;
    for (int i = 0; i < stations->n; i++)
        if (!strncmp(stations->s[i].call, focus_call, WST_CALL - 1))
            return i;
    return -1;
}

/* step the focus among the stations on screen, in list order */
static void step_focus(int delta, uint32_t now_s)
{
    int vis[WST_N], nv = 0, cur = -1;

    if (!stations)
        return;
    for (int i = 0; i < stations->n; i++) {
        int16_t x, y;

        if (!wst_fade(&stations->s[i], now_s))
            continue;
        if (sbx_map_to_screen(stations->s[i].lat_e6, stations->s[i].lon_e6, &x, &y) == 0) {
            if (focus_call[0] && !strncmp(stations->s[i].call, focus_call, WST_CALL - 1))
                cur = nv;
            vis[nv++] = i;
        }
    }
    if (nv == 0) {
        focus_call[0] = 0;
        return;
    }
    if (cur < 0)
        cur = delta > 0 ? -1 : 0;       /* none yet: the first step lands on vis[0] */
    cur = ((cur + delta) % nv + nv) % nv;
    format(focus_call, sizeof focus_call, "%s", stations->s[vis[cur]].call);
    focus_call[WST_CALL - 1] = 0;
}

static void draw_stations(uint32_t now_s, int *focus_scr_x, int *focus_scr_y)
{
    struct map_fb f = { fb, MAP_W, MAP_H };
    int fi = focus_index();

    *focus_scr_x = *focus_scr_y = -1000;
    if (!stations)
        return;
    for (int i = 0; i < stations->n; i++) {
        int16_t x, y;

        if (!wst_fade(&stations->s[i], now_s))
            continue;
        if (sbx_map_to_screen(stations->s[i].lat_e6, stations->s[i].lon_e6, &x, &y) != 0)
            continue;
        map_draw_dot(&f, x, y, DOT_R, map_draw_src_colour(stations->s[i].src));
        if (i == fi) {
            *focus_scr_x = x;
            *focus_scr_y = y;
        }
    }
}

/* fill the readout's focus line: the call, distance and bearing from our
 * place to the focus station, or to the map centre when none is in focus */
/* append @s to @r->focus (0-ended, never past the buffer); the new length */
static int focus_add(struct map_read *r, int n, const char *s)
{
    while (*s && n < (int)sizeof r->focus - 1)
        r->focus[n++] = *s++;
    r->focus[n] = 0;
    return n;
}

static void fill_focus(struct map_read *r, int fi, int32_t c_lat, int32_t c_lon)
{
    int32_t tlat, tlon;
    const char *who;
    char d[24], b[16];
    int n = 0;

    r->focus[0] = 0;
    if (!r->have_me)
        return;
    if (fi >= 0 && stations) {
        tlat = stations->s[fi].lat_e6;
        tlon = stations->s[fi].lon_e6;
        who = stations->s[fi].call;
    } else {
        tlat = c_lat;
        tlon = c_lon;
        who = "centre";
    }
    map_fmt_distance(sbx_map_distance_m(me_lat, me_lon, tlat, tlon), d, sizeof d);
    map_fmt_bearing(sbx_map_bearing_deg(me_lat, me_lon, tlat, tlon), b, sizeof b);
    n = focus_add(r, n, who);
    n = focus_add(r, n, "  ");
    n = focus_add(r, n, d);
    n = focus_add(r, n, "  ");
    focus_add(r, n, b);
}

static void set_credit(struct map_read *r, int which)
{
    int src = which >= 0 ? which : 0;
    int k;

    r->credit[0] = 0;
    if (n_files <= 0)
        return;
    k = infos[src].credit_len;
    if (k > (int)sizeof r->credit - 1)
        k = (int)sizeof r->credit - 1;
    memcpy(r->credit, infos[src].credit, (size_t)k);
    r->credit[k] = 0;
}

/* ----------------------------------------------------------------- the API */

void map_render_init(void)
{
    struct map_fb f = { fb, MAP_W, MAP_H };

    memset(&pub, 0, sizeof pub);
    n_files = me_have = have_view = view_waits = 0;
    focus_call[0] = 0;
    stations = 0;
    in_pan_dx = in_pan_dy = in_zoom = in_recentre = in_focus = 0;
    gen = 0;
    map_draw_clear(&f, MAP_C_BG);
}

void map_render_set_me(int have, int32_t lat_e6, int32_t lon_e6)
{
    me_have = have;
    me_lat = lat_e6;
    me_lon = lon_e6;
}

void map_render_set_stations(const struct wst_list *list)
{
    stations = list;
}

void map_render_pan(int dx, int dy)
{
    taskENTER_CRITICAL();
    in_pan_dx += dx;
    in_pan_dy += dy;
    taskEXIT_CRITICAL();
}

void map_render_zoom(int dir)
{
    taskENTER_CRITICAL();
    in_zoom += dir;
    taskEXIT_CRITICAL();
}

void map_render_recentre(void)
{
    taskENTER_CRITICAL();
    in_recentre = 1;
    taskEXIT_CRITICAL();
}

void map_render_focus(int delta)
{
    taskENTER_CRITICAL();
    in_focus += delta;
    taskEXIT_CRITICAL();
}

static void ensure_view(void)
{
    if (have_view && !(view_waits && me_have))
        return;
    view_waits = !me_have;
    if (me_have)
        sbx_map_set_view(me_lat, me_lon, DEF_MPP, MAP_W, MAP_H);
    else
        sbx_map_set_view(0, 0, DEF_MPP, MAP_W, MAP_H);
    have_view = 1;
}

void map_render_poll(uint32_t now_s)
{
    struct map_fb f = { fb, MAP_W, MAP_H };
    struct map_read r;
    int pan_dx, pan_dy, zoom, recentre, focus_d, which, dmg;
    int32_t c_lat = 0, c_lon = 0;
    uint32_t mpp = DEF_MPP;
    int fsx, fsy;

    static int32_t last_lat, last_lon;
    static int last_have, rendered;
    static uint32_t last_seq, last_s, took_s;       /* the last drawing: when it ended, how long */
    TickType_t t0;
    int changed;

    taskENTER_CRITICAL();
    pan_dx = in_pan_dx;
    pan_dy = in_pan_dy;
    zoom = in_zoom;
    recentre = in_recentre;
    focus_d = in_focus;
    in_pan_dx = in_pan_dy = in_zoom = in_recentre = in_focus = 0;
    taskEXIT_CRITICAL();

    /* render only when something moved, our place or the stations changed,
     * or a couple of seconds passed (for the stations' fades; longer after
     * a drawing that took long): not every poll */
    changed = pan_dx || pan_dy || zoom || recentre || focus_d || !rendered
              || me_have != last_have || me_lat != last_lat || me_lon != last_lon
              || (stations && stations->seq != last_seq) || (stations && stations->n && now_s - last_s >= 2 + 4 * took_s);
    if (!changed)
        return;
    rendered = 1;
    last_have = me_have;
    last_lat = me_lat;
    last_lon = me_lon;
    last_seq = stations ? stations->seq : 0;
    last_s = now_s;
    t0 = xTaskGetTickCount();
    if (pan_dx || pan_dy || zoom)
        view_waits = 0;                 /* the operator looks somewhere */

    ensure_view();
    if (recentre && me_have) {
        sbx_map_set_view(me_lat, me_lon, DEF_MPP, MAP_W, MAP_H);
        focus_call[0] = 0;
    }
    for (; zoom > 0; zoom--)
        sbx_map_zoom_in();
    for (; zoom < 0; zoom++)
        sbx_map_zoom_out();
    if (pan_dx || pan_dy)
        sbx_map_pan((int16_t)pan_dx, (int16_t)pan_dy);
    if (focus_d)
        step_focus(focus_d, now_s);

    sbx_map_get_view(&c_lat, &c_lon, &mpp);

    /* draw */
    memset(&r, 0, sizeof r);
    map_draw_clear(&f, MAP_C_BG);
    which = pick(c_lat, c_lon);
    dmg = 0;
    if (which >= 0) {
        int rc = draw_map(which);

        r.has_map = 1;
        if (rc == -5)
            dmg = 1;
    }
    draw_stations(now_s, &fsx, &fsy);
    if (fsx > -1000)
        map_draw_ring(&f, fsx, fsy, RING_R, MAP_C_FOCUS);
    if (me_have) {
        int16_t x, y;

        if (sbx_map_to_screen(me_lat, me_lon, &x, &y) == 0)
            map_draw_cross(&f, x, y, CROSS_R, MAP_C_ME);
    }
    /* the scale bar */
    {
        uint32_t metres = 0;
        uint16_t px = 0;

        if (sbx_map_scale_bar(SCALE_MAX, &metres, &px) == 0 && px) {
            map_draw_scalebar(&f, SCALE_X, SCALE_Y, px, MAP_C_SCALE);
            map_fmt_scale(metres, r.scale, sizeof r.scale);
            r.scale_px = (int16_t)px;
        }
    }

    /* the readout */
    r.have_me = (uint8_t)me_have;
    r.zoom_pct = (int)mpp;
    if (n_files <= 0)
        format(r.status, sizeof r.status, "%s", "No map on the card");
    else if (which < 0)
        format(r.status, sizeof r.status, "%s", "No map for this place");
    else if (dmg)
        format(r.status, sizeof r.status, "%s", "map damaged");
    else {
        format(r.status, sizeof r.status, "%s", meta[which].name);
    }
    r.status[sizeof r.status - 1] = 0;
    set_credit(&r, which);
    fill_focus(&r, focus_index(), c_lat, c_lon);

    took_s = (uint32_t)((xTaskGetTickCount() - t0) * portTICK_PERIOD_MS) / 1000;
    last_s = now_s + took_s;
    gen++;
    r.gen = gen;
    taskENTER_CRITICAL();
    pub = r;
    taskEXIT_CRITICAL();
}

const uint16_t *map_render_fb(void)
{
    return fb;
}

uint32_t map_render_gen(void)
{
    return gen;
}

void map_render_read(struct map_read *out)
{
    taskENTER_CRITICAL();
    *out = pub;
    taskEXIT_CRITICAL();
}

int map_render_file_count(void)
{
    return n_files;
}
