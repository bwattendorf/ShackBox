/* Street map behind the APRS radar: the card and buffer glue. See
 * aprs_map_card.h. The remote task owns the card and the lent block; the
 * APRS page (GUI task) opens, closes, feeds the view and reads the buffer.
 */
#include "FreeRTOS.h"
#include "task.h"
#include <string.h>
#include "aprs_map_card.h"
#include "board.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "page_mem.h"
#include "sd_paths.h"
#include "settings.h"
#include "shackbox_map.h"
#include "shackbox_mapfile.h"
#include "watchdog.h"

#undef LOG_TAG
#define LOG_TAG "aprsmap"

#define APRS_MAP_FILES 4                /* \SHACKBOX\MAPS\*.O7M opened at once */
#define APRS_MAP_ALIVE 30               /* s: one look through the maps, or one drawing, reads the card no longer */
#define APRS_MAP_WORK  4096             /* the reader's lent read-ahead (>= 1280) */

/* one opened map file */
struct mapf {
    char name[13];
    uint32_t cluster, size;
    struct fat_reader reader;
    uint32_t held;                      /* the sector in @sector: its number + 1, 0 none */
    uint8_t sector[512] __attribute__((aligned(4)));
};

/* the lent block: everything but the pointers and the index below, so the
 * map holds no RAM when it is closed. The pixels follow the struct. */
struct mstate {
    struct mapf meta[APRS_MAP_FILES];
    struct sbx_mapinfo2 info[APRS_MAP_FILES];
    struct sbx_mapsrc src[APRS_MAP_FILES];
    int n_files;
    int scanned;
    uint16_t w, h;
    uint16_t *px;                       /* the page's picture, just past this struct */
    uint8_t *ix;                        /* the drawing, after it */
    struct aprs_map_pic pic;            /* what the drawing is of */
    uint8_t work[APRS_MAP_WORK] __attribute__((aligned(4)));
};

/* GUI <-> remote, under a critical section */
static volatile int want;               /* the GUI wants the street map */
static volatile uint16_t want_w, want_h;
static volatile int v_have;
static volatile int32_t v_lat, v_lon;
static volatile uint32_t v_mpp;
static volatile uint32_t view_seq;      /* bumps when the GUI moves the view */

static struct mstate *st;               /* the lent block, 0 when off */
static uint32_t work_from;              /* ticks() as the look or the drawing began */
static uint32_t drawn_seq;              /* the view_seq last drawn */
static volatile int whole;              /* a drawing waits for the GUI task to take it: not drawn into meanwhile */
static volatile int no_room;

/* ------------------------------------------------------------ the setting */

int aprs_map_first(void)
{
    uint8_t v = 0;

    SETTINGS_FIELD(aprs_map, &v);
    return v == 1;                      /* only 1 is the map; 0, any other, a damaged file: the list */
}

static int set_fn(struct settings *s, void *arg)
{
    uint8_t v = *(const int *)arg ? 1 : 0;

    if (s->aprs_map == v)
        return 0;
    s->aprs_map = v;
    return 1;
}

void aprs_map_first_set(int on)
{
    settings_update(set_fn, &on);
}

/* ---------------------------------------------------------- the GUI side */

void aprs_map_card_open(uint16_t w, uint16_t h)
{
    taskENTER_CRITICAL();
    if (!want)                          /* opened again: drawn again, the last picture is not the page's */
        view_seq++;
    want = 1;
    no_room = 0;
    want_w = w;
    want_h = h;
    taskEXIT_CRITICAL();
}

void aprs_map_card_close(void)
{
    taskENTER_CRITICAL();
    want = 0;                           /* the remote task frees on its next pass */
    taskEXIT_CRITICAL();
}

void aprs_map_card_view(int32_t lat_e6, int32_t lon_e6, uint32_t m_per_px)
{
    taskENTER_CRITICAL();
    if (aprs_map_moved(v_have, v_lat, v_lon, v_mpp, 1, lat_e6, lon_e6, m_per_px)) {
        v_have = 1;
        v_lat = lat_e6;
        v_lon = lon_e6;
        v_mpp = m_per_px;
        view_seq++;
    }
    taskEXIT_CRITICAL();
}

uint16_t *aprs_map_card_buffer(uint16_t *w, uint16_t *h)
{
    uint16_t *p;

    taskENTER_CRITICAL();
    p = st ? st->px : 0;
    if (w)
        *w = st ? st->w : 0;
    if (h)
        *h = st ? st->h : 0;
    taskEXIT_CRITICAL();
    return p;
}

int aprs_map_card_take(struct aprs_map_pic *out)
{
    struct mstate *m = st;              /* freed only once this task has closed it */

    if (!want || !m || !whole)
        return 0;
    __asm__ volatile("" ::: "memory");  /* the drawing after its flag */
    for (int i = 0, n = m->w * m->h; i < n; i++)
        m->px[i] = aprs_map_pal[m->ix[i] < APRS_MAP_COLOURS ? m->ix[i] : 0];
    *out = m->pic;
    __asm__ volatile("" ::: "memory");  /* all of it read before the next may be drawn */
    whole = 0;
    return 1;
}

int aprs_map_card_no_room(void)
{
    return no_room;
}

/* -------------------------------------------------------- the card source */

static uint32_t src_size(void *ctx)
{
    return ((struct mapf *)ctx)->size;
}

static uint32_t src_read(void *ctx, uint32_t off, uint8_t *buf, uint32_t n)
{
    struct mapf *m = ctx;
    uint32_t done = 0;

    while (n) {
        uint32_t sec = off & ~511u, within = off - sec, take, have;

        if (off >= m->size)
            break;
        have = m->size - sec < 512 ? m->size - sec : 512;   /* the last one: fat_read_at reads nothing past the end */
        if (m->held != sec / 512 + 1) { /* the reader asks for a few bytes at a time */
            m->held = 0;
            /* this is the remote task, which the watchdog waits for: a big
             * map on a slow card takes longer than its 5 s, so it is fed
             * here; past APRS_MAP_ALIVE the card is read no more and the
             * drawing ends with what it has (#252) */
            if (ticks() - work_from >= APRS_MAP_ALIVE * TICKS_PER_SEC)
                break;
            watchdog_feed();
            if (fat_read_at(&m->reader, sec, m->sector, have))
                break;
            m->held = sec / 512 + 1;
        }
        take = have - within;
        if (take > n)
            take = n;
        memcpy(buf + done, m->sector + within, take);
        done += take;
        off += take;
        n -= take;
    }
    return done;
}

/* --------------------------------------------------------------- scanning */

struct scan {
    int n;
};

static int ends_o7m(const char *name)
{
    int k = (int)strlen(name);

    return k >= 4 && name[k - 4] == '.' && (name[k - 3] == 'O' || name[k - 3] == 'o')
           && name[k - 2] == '7' && (name[k - 1] == 'M' || name[k - 1] == 'm');
}

static void scan_cb(const char *name, uint32_t size, int is_dir, void *ctx)
{
    struct scan *s = ctx;

    (void)size;
    if (is_dir || !ends_o7m(name) || s->n >= APRS_MAP_FILES)
        return;
    for (int i = 0; i < s->n; i++)      /* a name in both folders comes twice */
        if (!strncmp(st->meta[i].name, name, sizeof st->meta[i].name - 1))
            return;
    format(st->meta[s->n].name, sizeof st->meta[s->n].name, "%s", name);
    st->meta[s->n].name[sizeof st->meta[s->n].name - 1] = 0;
    s->n++;
}

static void scan_files(void)
{
    struct scan s = { 0 };

    work_from = ticks();
    st->n_files = 0;
    memset(st->info, 0, sizeof st->info);
    sdp_each(SDP_MAPS, scan_cb, &s);
    for (int i = 0; i < s.n; i++) {
        uint32_t dir, cluster, size;

        if (sdp_find(SDP_MAPS, st->meta[i].name, &dir, &cluster, &size))
            continue;                   /* gone between the list and here */
        st->meta[st->n_files].cluster = cluster;
        st->meta[st->n_files].size = size;
        if (st->n_files != i)
            format(st->meta[st->n_files].name, sizeof st->meta[st->n_files].name, "%s", st->meta[i].name);
        fat_reader_open(&st->meta[st->n_files].reader, cluster, size);
        st->meta[st->n_files].held = 0;
        st->src[st->n_files].size = src_size;
        st->src[st->n_files].read = src_read;
        st->src[st->n_files].ctx = &st->meta[st->n_files];
        if (sbx_mapfile_open2(&st->src[st->n_files], &st->info[st->n_files]) == 0)
            st->n_files++;              /* a bad file is left out (version 0) */
    }
    st->scanned = 1;
}

void aprs_map_card_rescan(void)
{
    if (!st)
        return;                         /* read as it opens */
    st->scanned = 0;
    taskENTER_CRITICAL();
    view_seq++;
    taskEXIT_CRITICAL();
}

/* ----------------------------------------------------------------- render */

static void render(void)
{
    struct aprs_map_fb fb = { st->ix, (int16_t)st->w, (int16_t)st->h };
    int have;
    uint32_t seq;

    taskENTER_CRITICAL();
    have = v_have;
    st->pic.lat = v_lat;
    st->pic.lon = v_lon;
    st->pic.mpp = v_mpp;
    seq = view_seq;
    taskEXIT_CRITICAL();

    work_from = ticks();
    /* the readers were opened at scan; re-arm each before a draw (the draw
     * reads from byte 0 of the picked file) */
    for (int i = 0; i < st->n_files; i++) {
        fat_reader_open(&st->meta[i].reader, st->meta[i].cluster, st->meta[i].size);
        st->meta[i].held = 0;
    }
    aprs_map_draw(st->work, sizeof st->work, st->src, st->info, st->n_files,
                  have, st->pic.lat, st->pic.lon, st->pic.mpp, &fb, &st->pic.r);
    drawn_seq = seq;
    __asm__ volatile("" ::: "memory");  /* the drawing before its flag */
    whole = 1;
}

/* ------------------------------------------------------- the remote task */

void aprs_map_card_poll(void)
{
    int w, h;

    if (!want) {
        if (st) {                       /* the GUI stopped: give the block back */
            void *p = 0;

            taskENTER_CRITICAL();
            if (!want) {                /* not opened again meanwhile: the GUI may hold it then */
                p = st;
                st = 0;
                whole = 0;
            }
            taskEXIT_CRITICAL();
            if (p) {
                vPortFree(p);
                LOGI("the street map's buffers given back");
            }
        }
        return;
    }
    if (!st) {                          /* wanted, none yet: take it */
        struct mstate *s;
        size_t bytes;

        taskENTER_CRITICAL();
        w = want_w;
        h = want_h;
        taskEXIT_CRITICAL();
        if (w <= 0 || h <= 0)
            return;
        bytes = sizeof(struct mstate) + (size_t)w * (size_t)h * 3u;
        s = page_mem_take(bytes, "APRS street map");
        if (!s) {                       /* no room: the stations without streets */
            no_room = 1;
            want = 0;                   /* do not ask again until re-opened */
            LOGW("no room for the street map (%u bytes free)", (unsigned)xPortGetFreeHeapSize());
            return;
        }
        memset(s, 0, sizeof *s);
        s->w = (uint16_t)w;
        s->h = (uint16_t)h;
        s->px = (uint16_t *)((uint8_t *)s + sizeof *s);
        s->ix = (uint8_t *)(s->px + (size_t)w * (size_t)h);
        for (int i = 0; i < w * h; i++)
            s->px[i] = aprs_map_pal[APRS_MAP_BG];
        taskENTER_CRITICAL();
        whole = 0;
        st = s;
        drawn_seq = view_seq - 1;        /* force the first draw */
        taskEXIT_CRITICAL();
        return;                          /* draw next pass, with the view the GUI has set by then */
    }
    if (!st->scanned)
        scan_files();                    /* once per opening */
    if (!whole && v_have && view_seq != drawn_seq)
        render();
}
