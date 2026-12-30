/* PICTURE: see pic.h */
#define LOG_TAG "pic"
#include "FreeRTOS.h"
#include "task.h"
#include "heap_room.h"
#include "errors.h"
#include "fat.h"
#include "gps.h"
#include "dv_send.h"
#include "settings.h"
#include "tx_guard.h"
#include "lib.h"
#include "log.h"
#include "pic.h"
#include "dvpic.h"
#include "recfile.h"
#include "remote.h"
#include "sd.h"
#include "watchdog.h"
#include "../modes/dstar.h"
#include "src/libs/tjpgd/tjpgd.h"
#include "sd_paths.h"

#define DATE       0x5B87               /* 2025-12-07: without the GPS's date (as rec.c) */
#define RING_N     2048u                /* 2.7 s of frames (15 bytes each, 50 a second) */
#define PRE_FRAMES 64                   /* 1.3 s (3 superframes) kept before a call's data is heard */
#define FRAME_REC  (2 + 13)
#define HEAD_MAX   64                   /* the call's 'B' and 'H' records */
#define TURN       256                  /* records taken a turn at most */
#define BLOCK      65536u               /* a part written: whole clusters on any card */
#define MAX_FILE   (4u << 20)           /* a capture ends there (some 80 minutes) */
#define JPG_MAX    (1u << 20)           /* a JPEG shown, at most (stock's are 200 KB) */
#define JPG_SIDE   2048                 /* ... and its sides */
#define POOL       4096                 /* TJpgDec's work area (LVGL's size) */
#define LBA_N      512                  /* clusters of a JPEG mapped */
#define ACC_ROWS   18                   /* shown rows a row of 16 pixels can touch, made smaller */
#define NO_TILE    0x10A4               /* the live picture's ground: not heard yet */
#define GREY       0x8410               /* not heard, the call over; as the file has it */
#define SEND_ROOM  96000u               /* a picture to send, at most: two transmissions of DV_SEND_PIC_MAX_S */
#define PICT_KEEP  300000u              /* ms an incomplete picture waits for its missing parts */
#define PICT_ROOM  (256u * 1024)        /* ... if the heap has this much left for the pages */

#if PIC_REC_MAX < FRAME_REC
#error "a frame's record is the longest"
#endif

/* The buffers, from the FreeRTOS heap once at the start (pic_init): the
 * program's image has no room left for them */
struct names {
    int n;
    struct pic_file f[PIC_LIST];
};
static struct bufs {
    uint8_t ring[RING_N];
    uint8_t pre[PRE_FRAMES][FRAME_REC];         /* the remote task's */
    struct pic_file list[PIC_LIST];             /* shared */
    struct names x;                             /* the remote task's */
    char text[PIC_TEXT + 4] __attribute__((aligned(4)));    /* shared */
    struct dvp_rx rx;                           /* the remote task's */
} *b;
static struct pic_ring ring = { 0, RING_N, 0, 0, 0 };
static volatile int capture_mode = PIC_CAP_FAST;

/* shared with the page: under a critical section */
static struct pic_status st;
static int asked;
static char asked_name[13];
static char asked_del[13];              /* pic_delete()'s; "" none */
static int asked_del_raw;
static int asked_zoom, asked_x, asked_y, asked_top;
static struct pic_thumb thumbs[PIC_THUMB_N];
static uint16_t *pixels;                /* the page's buffer, from the heap; the remote task's */

_Static_assert(PIC_LIVE_W * PIC_LIVE_H <= PIC_W * PIC_H, "the live picture fits in the buffer");
_Static_assert(PIC_THUMB_N * PIC_THUMB_W * PIC_THUMB_H <= PIC_W * PIC_H, "the small ones fit in the buffer");

static uint16_t small[PIC_SMALL_W * PIC_SMALL_H];
static unsigned small_seq, live_id;

/* the remote task's own */
static uint8_t rec[PIC_REC_MAX];
static struct pic_data data;
static struct pic_side side;
static uint8_t head[HEAD_MAX];
static int head_n, head_h;              /* bytes; where the 'H' record is, 0 none */
static uint32_t pre_n;                  /* frames put in pre[] */
static int in_call, tried;              /* tried: this call's capture begun or refused */
static uint8_t *block;                  /* from the heap while capturing */
static uint32_t fill, total;
static struct fat_stream stream;
static uint32_t pic_dir;
static int max_no, max_dvp;
static struct dvp_pic *pict;            /* the picture coming in, its parts after it; from the heap */
static struct dvp_pic *kept;            /* the last one saved with parts missing, as pict; from the heap */
static char kept_name[13];              /* its file */
static uint32_t kept_at;                /* when, ms */
static int pict_refused;                /* said once a call */
static uint32_t lost_seen;
static volatile int in_card;

/* ------------------------------------------------------------ any task */

void pic_tap(int what, const uint8_t *p, int n)
{
    uint8_t t[4];

    if (capture_mode == PIC_CAP_OFF || !b)
        return;
    if (what == DSTAR_TAP_BEGIN) {
        uint32_t ms = (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;

        for (int i = 0; i < 4; i++)
            t[i] = (uint8_t)(ms >> (8 * i));
        p = t;
        n = 4;
    }
    pic_ring_put(&ring, what, p, n);
}

void pic_init(void)
{
    pic_data_reset(&data);
    if (!(b = pvPortMalloc(sizeof *b))) {
        capture_mode = PIC_CAP_OFF;
        format(st.note, sizeof st.note, "No memory for PICTURE: off");
        LOGW("%s", st.note);
        return;
    }
    memset(b, 0, sizeof *b);
    ring.buf = b->ring;
    st.capture = capture_mode;
    dstar_tap = pic_tap;
}

void pic_set_capture(int mode)
{
    if (mode < PIC_CAP_OFF || mode > PIC_CAP_ANY || !b)
        return;
    capture_mode = mode;
    taskENTER_CRITICAL();
    st.capture = mode;
    taskEXIT_CRITICAL();
}

static void ask(int job, const char *name, int zoom, int x, int y, int top)
{
    taskENTER_CRITICAL();
    asked = job;
    asked_zoom = zoom;
    asked_x = x;
    asked_y = y;
    asked_top = top;
    if (name)
        format(asked_name, sizeof asked_name, "%s", name);
    if (job == PIC_VIEW) {
        st.view = PIC_V_BUSY;
        format(st.view_name, sizeof st.view_name, "%s", asked_name);
    } else if (job != PIC_LOOK) {
        st.view = PIC_V_NONE;
        st.view_name[0] = 0;
    }
    if (job != PIC_LOOK)
        st.send = job == PIC_SEND ? PIC_S_BUSY : PIC_S_NONE;
    taskEXIT_CRITICAL();
}

void pic_ask(int job, const char *name)
{
    ask(job, name, 0, 0, 0, 0);
}

void pic_ask_view(const char *name, int zoom, int cx, int cy)
{
    ask(PIC_VIEW, name, zoom, cx, cy, 0);
}

void pic_ask_thumbs(int top)
{
    ask(PIC_THUMBS, 0, 0, 0, 0, top);
}

void pic_ask_send(const char *name, int format)
{
    ask(PIC_SEND, name, format, 0, 0, 0);
}

void pic_delete(const char *name)
{
    taskENTER_CRITICAL();
    format(asked_del, sizeof asked_del, "%s", name);
    taskEXIT_CRITICAL();
}

void pic_delete_raw(void)
{
    asked_del_raw = 1;
}

int pic_thumb(int i, struct pic_thumb *out)
{
    if (i < 0 || i >= PIC_THUMB_N)
        return -1;
    taskENTER_CRITICAL();
    *out = thumbs[i];
    taskEXIT_CRITICAL();
    return out->name[0] ? 0 : -1;
}

void pic_status(struct pic_status *out)
{
    taskENTER_CRITICAL();
    *out = st;
    taskEXIT_CRITICAL();
}

int pic_list(int i, struct pic_file *out)
{
    int r = -1;

    taskENTER_CRITICAL();
    if (b && i >= 0 && i < st.n) {
        *out = b->list[i];
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

const uint16_t *pic_pixels(void)
{
    return pixels;
}

const uint16_t *pic_small(void)
{
    return small;
}

const uint16_t *pic_thumb_pixels(int i)
{
    return pixels && i >= 0 && i < PIC_THUMB_N ? pixels + i * PIC_THUMB_W * PIC_THUMB_H : 0;
}

const char *pic_view_text(void)
{
    return b ? b->text : "";
}

/* ------------------------------------------------------------ the remote task */

static void note(int error, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void note(int error, const char *fmt, ...)
{
    char t[sizeof st.note];
    va_list ap;

    va_start(ap, fmt);
    vformat(t, sizeof t, fmt, ap);
    va_end(ap);
    if (error)
        LOGW("%s (%s)", t, error_name(error));
    else
        LOGI("%s", t);
    taskENTER_CRITICAL();
    memcpy(st.note, t, sizeof t);
    st.error = error;
    taskEXIT_CRITICAL();
}

/* the GPS's date and time if it has them; @when "" if not */
static void stamp(uint16_t *date, uint16_t *time, char *when, int size)
{
    int ok = gps.time_ok && gps.year >= 2020 && gps.year < 2100;

    *date = ok ? rec_fat_date(gps.year, gps.month, gps.day) : DATE;
    *time = ok ? rec_fat_time(gps.hh, gps.mm, gps.ss) : 0;
    if (when)
        format(when, size, ok ? "%04d-%02d-%02d %02d:%02d:%02d UTC" : "", gps.year, gps.month, gps.day,
               gps.hh, gps.mm, gps.ss);
}

static struct {                         /* the live picture, for pic_status */
    struct pic_about about;
    int on, w, h, quality, x, y;
    char name[13];
} live;

static void publish(void)
{
    taskENTER_CRITICAL();
    st.live = live.about;
    st.live_on = live.on;
    st.live_id = live_id;
    st.small_seq = small_seq;
    st.live_w = live.w;
    st.live_h = live.h;
    st.live_quality = live.quality;
    st.live_x = live.x;
    st.live_y = live.y;
    memcpy(st.live_name, live.name, sizeof st.live_name);
    st.open = ic705_dir != 0;
    st.in_call = in_call;
    st.frames = data.frames;
    st.fast_bytes = data.fast_bytes;
    st.simple_bytes = data.simple_bytes;
    st.bad_blocks = data.bad_blocks;
    st.lost = side.lost;
    st.file_bytes = total;
    st.parts = pict ? pict->got : 0;
    st.parts_all = pict ? pict->cols * pict->rows : 0;
    if (side.my[0])
        format(st.from, sizeof st.from, "%s%s%s", side.my, side.sfx[0] ? " /" : "", side.sfx);
    else
        st.from[0] = 0;
    taskEXIT_CRITICAL();
}

/* ---- the list */

static int key_of(const struct pic_file *f)
{
    int no = pic_dvp_number(f->name);

    return no > 0 ? PIC_MAX_NO + no : f->jpg ? 0 : pic_raw_number(f->name);
}

/* the pictures received, then the RAW files, both newest first, then the
 * other JPEGs as the folder has them */
static void each(const char *name, uint32_t size, int is_dir, void *ctx)
{
    struct names *x = ctx;
    struct pic_file f;
    int no = pic_raw_number(name), at;

    if (is_dir)
        return;
    if (no > max_no)
        max_no = no;
    if (pic_dvp_number(name) > max_dvp)
        max_dvp = pic_dvp_number(name);
    f.jpg = pic_is_jpg(name);
    if (no < 0 && !f.jpg)
        return;
    format(f.name, sizeof f.name, "%s", name);
    f.bytes = size;
    for (at = 0; at < x->n && key_of(&x->f[at]) >= key_of(&f); at++)
        ;
    if (at >= PIC_LIST)
        return;
    if (x->n < PIC_LIST)
        x->n++;
    memmove(&x->f[at + 1], &x->f[at], (size_t)(x->n - 1 - at) * sizeof x->f[0]);
    x->f[at] = f;
}

static void look(void)
{
    struct names *x = &b->x;

    x->n = 0;
    max_no = max_dvp = 0;
    sdp_each(SDP_PICTURE, each, x);     /* \SHACKBOX\PICTURE, \IC-705\PICTURE: none yet is made at the first capture */
    taskENTER_CRITICAL();
    memcpy(b->list, x->f, sizeof b->list);
    st.n = x->n;
    st.list_seq++;
    st.looked = 1;
    taskEXIT_CRITICAL();
}

/* ---- capturing */

static void set_capturing(int on, const char *name)
{
    taskENTER_CRITICAL();
    st.capturing = on;
    if (name)
        format(st.name, sizeof st.name, "%s", name);
    taskEXIT_CRITICAL();
}

static void drop_block(void)
{
    if (block)
        vPortFree(block);
    block = 0;
}

/* the capture given up after a failure: its clusters and its name back */
static void abandon(const char *why, int r)
{
    fat_stream_cancel(&stream);
    drop_block();
    set_capturing(0, 0);
    if (pic_dir)
        fat_done(fat_delete(pic_dir, st.name));    /* ours: the empty file start_capture() made */
    note(r, "%s: %s", st.name, why);
    look();
}

/* @n bytes into the file: 0, or -1 and the capture abandoned */
static int append(const uint8_t *p, uint32_t n)
{
    int r;

    while (n) {
        uint32_t k = BLOCK - fill;

        if (k > n)
            k = n;
        memcpy(block + fill, p, k);
        fill += k;
        total += k;
        p += k;
        n -= k;
        if (fill == BLOCK) {
            if ((r = fat_stream_add(&stream, block, BLOCK))) {
                abandon(r == E_FULL ? "the card is full, not kept" : "not written, not kept", r);
                return -1;
            }
            fill = 0;
        }
    }
    return 0;
}

static void finish(const char *why)
{
    uint16_t date, time;
    char name[13], side_name[13];
    int r, n;

    if (!st.capturing)
        return;
    memcpy(name, st.name, sizeof name);
    if (fill && (r = fat_stream_add(&stream, block, fill))) {
        abandon(r == E_FULL ? "the card is full, not kept" : "not written, not kept", r);
        return;
    }
    fill = 0;
    stamp(&date, &time, 0, 0);
    if ((r = fat_done(fat_stream_end(&stream, pic_dir, name, date, time)))) {
        abandon("not named, not kept", r);      /* E_NOTFREED is named: kept */
        return;
    }
    format(side.file, sizeof side.file, "%s", name);
    side.frames = data.frames;
    side.fast_blocks = data.fast_blocks;
    side.fast_bytes = data.fast_bytes;
    side.simple_bytes = data.simple_bytes;
    side.bad_blocks = data.bad_blocks;
    n = pic_side_text((char *)block, (int)BLOCK, &side);       /* the block is free now */
    pic_side_name(side_name, pic_raw_number(name));
    if ((r = fat_done(fat_write(pic_dir, side_name, block, (uint32_t)n, date, time))))
        note(r, "%s: its sidecar not written", name);
    drop_block();
    set_capturing(0, 0);
    if (!r)
        note(0, "%s kept: %lu bytes of data%s%s", name, (unsigned long)(data.fast_bytes + data.simple_bytes),
             why ? ", " : "", why ? why : "");
    look();
}

static void start_capture(void)
{
    uint16_t date, time;
    char name[13];
    int r;

    tried = 1;                          /* once a call */
    if (!ic705_dir) {
        note(E_NOCARD, "Data heard, not kept: no card");
        return;
    }
    stamp(&date, &time, side.when, sizeof side.when);
    if ((r = sdp_write_dir(SDP_PICTURE, date, time, &pic_dir))) {
        char where[24];

        pic_dir = 0;
        sdp_path(SDP_PICTURE, SDP_AT_WRITE, where, sizeof where);
        note(r, "%s not made", where);
        return;
    }
    look();                             /* the highest number in either folder, as it is now */
    if (!pic_dir || max_no >= PIC_MAX_NO) {
        note(E_DIRFULL, "Data heard, not kept: no names left (RAW99999)");
        return;
    }
    if (!heap_room(BLOCK) || !(block = pvPortMalloc(BLOCK))) {
        note(E_BUSY, "Data heard, not kept: no memory for it");
        return;
    }
    pic_raw_name(name, max_no + 1);
    if ((r = fat_done(fat_write(pic_dir, name, block, 0, date, time)))) {      /* the name kept, empty */
        drop_block();
        note(r, r == E_DIRFULL ? "The PICTURE folder is full" : "%s not made", name);
        return;
    }
    stream.first = stream.last = stream.size = 0;
    fill = total = 0;
    set_capturing(1, name);
    note(0, "Keeping %s", name);
    if (append((const uint8_t *)PIC_RAW_MAGIC, PIC_MAGIC_LEN) || append(head, (uint32_t)head_n))
        return;
    for (uint32_t k = pre_n > PRE_FRAMES ? pre_n - PRE_FRAMES : 0; k < pre_n; k++)
        if (append(b->pre[k % PRE_FRAMES], FRAME_REC))
            return;
    look();
}

/* ---- the page's buffer */

/* it holds @mode's from here on (what is drawn comes after) */
static void set_mode(int mode)
{
    taskENTER_CRITICAL();
    st.mode = mode;
    st.draw_seq++;
    taskEXIT_CRITICAL();
}

static void drawn(void)
{
    taskENTER_CRITICAL();
    st.draw_seq++;
    taskEXIT_CRITICAL();
}

/* the buffer for a job of the page's: 1 */
static int buffer(void)
{
    size_t n = PIC_W * PIC_H * sizeof *pixels;

    if (!pixels && heap_room(n))
        pixels = pvPortMalloc(n);
    taskENTER_CRITICAL();
    st.no_buffer = !pixels;
    taskEXIT_CRITICAL();
    return pixels != 0;
}

static void fill_with(uint16_t c, int n)
{
    for (int i = 0; i < n; i++)
        pixels[i] = c;
}

/* tile @i of @p, its pixels @rgb (0: not here, all of it @none), into @to,
 * @w pixels wide and @h high: bigger, as it is, or each pixel the mean of
 * its own */
static void put_tile(uint16_t *to, int w, int h, const struct dvp_pic *p, int i, const uint8_t *rgb, uint16_t none)
{
    int side = 16 * w / p->w, x0 = i % p->cols * side, y0 = i / p->cols * side, n = side < 16 ? 16 / side : 1;

    for (int y = 0; y < side && y0 + y < h; y++)
        for (int x = 0; x < side; x++) {
            int c[3] = { n * n / 2, n * n / 2, n * n / 2 };

            for (int k = 0; rgb && k < n * n; k++)
                for (int j = 0; j < 3; j++)
                    c[j] += rgb[((y * 16 / side + k / n) * 16 + x * 16 / side + k % n) * 3 + j];
            to[(y0 + y) * w + x0 + x] = rgb ? pic_565((uint8_t)(c[0] / (n * n)), (uint8_t)(c[1] / (n * n)),
                                                      (uint8_t)(c[2] / (n * n))) : none;
        }
}

/* tile @i of @p into the small picture, and the live one if it is shown;
 * not here: @none, a colour, or -1 left as it is */
static void live_tile(const struct dvp_pic *p, int i, int none)
{
    static uint8_t rgb[16 * 16 * 3];
    const uint8_t *px = dvp_pixels(p, i, rgb) ? rgb : 0;

    if (!px && none < 0)
        return;
    put_tile(small, PIC_SMALL_W, PIC_SMALL_H, p, i, px, (uint16_t)none);
    if (pixels && st.mode == PIC_LIVE)
        put_tile(pixels, PIC_LIVE_W, PIC_LIVE_H, p, i, px, (uint16_t)none);
}

/* ---- an Icom picture in the call's data (dvpic.h) */

/* the picture kept from before, if it is the one coming in again */
static const struct dvp_pic *before(void)
{
    return pict && kept && kept->format == pict->format && !strcmp(kept->my, pict->my) &&
           !strcmp(kept->to, pict->to) && !strcmp(kept->nn, pict->nn) ? kept : 0;
}

/* what is here of the picture coming in, with what was kept of it */
static void live_facts(void)
{
    const struct dvp_pic *k = before();
    int n = pict->got;

    for (int i = 0; k && i < pict->cols * pict->rows; i++)
        n += k->at[i] && !pict->at[i];
    memcpy(live.about.my, pict->my, sizeof live.about.my);
    memcpy(live.about.to, pict->to, sizeof live.about.to);
    live.about.got = n;
    live.about.all = pict->cols * pict->rows;
    live.w = pict->w;
    live.h = pict->h;
    live.quality = pict->quality;
}

/* the whole live picture anew; @none for the tiles not here */
static void live_all(int none)
{
    const struct dvp_pic *k = before();

    if (!pict)
        return;
    for (int i = 0; i < pict->cols * pict->rows; i++)
        live_tile(k && !pict->at[i] ? k : pict, i, none);
    watchdog_feed();
    small_seq++;
    drawn();
}

static void pict_drop(void)
{
    if (pict)
        vPortFree(pict);
    pict = 0;
}

static void kept_drop(void)
{
    if (kept)
        vPortFree(kept);
    kept = 0;
}

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* room for @t's picture: an eighth of its pixels in bytes is well over
 * what the recorded ones took; with less memory a half or a quarter of it */
static int pict_open(const struct dvp_tile *t)
{
    int w, h, q;
    uint32_t n;

    if (pict_refused || dvp_format(t->format, &w, &h, &q))
        return 0;
    n = (uint32_t)(w * h) / 8 * (uint32_t)(q / 25 + 1);
    for (int i = 0; i < 3; i++, n /= 2) {
        if (heap_room(sizeof *pict + n) && (pict = pvPortMalloc(sizeof *pict + n))) {
            dvp_begin(pict, t, (uint8_t *)(pict + 1), n);
            live.name[0] = 0;
            live.about.when[0] = 0;
            live.on = 1;
            live_id++;
            live_facts();
            live_all(NO_TILE);
            return 1;
        }
    }
    if (kept) {                         /* the new one before the old one's rest */
        kept_drop();
        return pict_open(t);
    }
    pict_refused = 1;
    note(E_BUSY, "A picture heard, not kept: no memory for it");
    return 0;
}

/* the picture into the folder as it is, its lost parts grey; into the
 * last one's file if it is the same and has more of it now */
static void pict_save(void)
{
    struct fat_stream s = { 0 };
    uint16_t date, time;
    uint32_t dir, left, part;
    uint8_t *buf;
    char name[13];
    int r = 0, same;

    if (!pict)
        return;
    live.on = 0;
    live_all(GREY);
    if (!ic705_dir) {
        note(E_NOCARD, "A picture heard, not kept: no card");
        pict_drop();
        return;
    }
    stamp(&date, &time, 0, 0);
    if ((r = sdp_write_dir(SDP_PICTURE, date, time, &dir))) {
        note(r, "The picture is not kept: no folder");
        pict_drop();
        return;
    }
    look();                             /* the highest number, as it is now */
    same = kept && dvp_merge(pict, kept) >= 0 && pict->got >= kept->got;
    kept_drop();
    live_facts();                       /* as the file has it */
    live_all(GREY);
    if (!same && max_dvp >= PIC_MAX_NO) {
        note(E_DIRFULL, "The picture is not kept: no names left (DVP99999)");
        pict_drop();
        return;
    }
    stamp(&date, &time, live.about.when, sizeof live.about.when);
    if (live.about.when[0])             /* the minute will do */
        memcpy(live.about.when + 16, " UTC", 5);
    dvp_note(pict, live.about.when);
    dvp_file(pict);
    left = dvp_size(pict);
    part = left < BLOCK ? left : BLOCK;
    if (!heap_room(part) || !(buf = pvPortMalloc(part))) {
        note(E_BUSY, "The picture is not kept: no memory");
        pict_drop();
        return;
    }
    while (left && !r) {                /* whole blocks but the last */
        uint32_t n = left < part ? left : part;

        dvp_read(pict, buf, (int)n);
        r = fat_stream_add(&s, buf, n);
        left -= n;
    }
    vPortFree(buf);
    if (same)
        memcpy(name, kept_name, sizeof name);
    else
        pic_dvp_name(name, max_dvp + 1);
    if (!r)
        r = fat_done(fat_stream_end(&s, dir, name, date, time));
    if (r) {
        fat_stream_cancel(&s);
        note(r, r == E_FULL ? "The card is full: the picture is not kept" : "The picture is not written");
    } else {
        memcpy(live.name, name, sizeof live.name);
        note(0, "%s: %d x %d, %d of %d parts", name, pict->w, pict->h, pict->got, pict->cols * pict->rows);
        if (pict->got < pict->cols * pict->rows && xPortGetFreeHeapSize() >= PICT_ROOM) {
            kept = pict;
            pict = 0;
            memcpy(kept_name, name, sizeof name);
            kept_at = now_ms();
        }
    }
    pict_drop();
    look();
}

/* the call's data bytes, in order */
static void pict_data(const uint8_t *p, int n)
{
    struct dvp_tile t;

    if (capture_mode == PIC_CAP_OFF)
        return;
    while (n-- > 0) {
        if (!dvp_rx_byte(&b->rx, *p++, &t))
            continue;
        if (pict && !dvp_same(pict, &t))
            pict_save();                /* another picture begun */
        if ((pict || pict_open(&t)) && dvp_put(pict, &t) > 0) {
            live.x = t.x;
            live.y = t.y;
            live_facts();
            live_tile(pict, t.y * pict->cols + t.x, -1);
            small_seq++;
            drawn();
        }
    }
}

static void call_start(const uint8_t *r, int len)
{
    dvp_rx_reset(&b->rx);
    pict_refused = 0;
    in_call = 1;
    tried = 0;
    pic_data_reset(&data);
    memset(&side, 0, sizeof side);
    if (r[1] == 4)
        side.uptime_ms = (uint32_t)r[2] | (uint32_t)r[3] << 8 | (uint32_t)r[4] << 16 | (uint32_t)r[5] << 24;
    memcpy(head, r, (size_t)len);       /* len <= PIC_REC_MAX < HEAD_MAX */
    head_n = len;
    head_h = 0;
    pre_n = 0;
}

/* the call's header, kept once (again if it changes) */
static void header(const uint8_t *r, int len)
{
    if (head_h && !memcmp(head + head_h, r, (size_t)len))
        return;                         /* resent, the same */
    if (r[2])
        pic_side_header(&side, r + 3);
    if (!head_h)
        head_h = head_n;
    if (head_h + len <= HEAD_MAX) {
        memcpy(head + head_h, r, (size_t)len);
        head_n = head_h + len;
    }
    if (st.capturing)
        append(r, (uint32_t)len);
}

static void take(const uint8_t *r, int len)
{
    int n = r[1], k;

    switch (r[0]) {
    case DSTAR_TAP_BEGIN:
        finish("a new call");
        pict_save();
        call_start(r, len);
        break;
    case DSTAR_TAP_HEADER:
        if (in_call && n == 1 + PIC_HEADER_BYTES)
            header(r, len);
        break;
    case DSTAR_TAP_FRAME:
        if (!in_call || n != 13 || r[2] > 20)
            break;
        if (st.capturing) {
            if (append(r, (uint32_t)len))
                break;
        } else {
            memcpy(b->pre[pre_n % PRE_FRAMES], r, FRAME_REC);
            pre_n++;
        }
        k = pic_data_frame(&data, r[2], r + 3);
        if (k == PIC_D_FAST || k == PIC_D_SIMPLE)
            pict_data(data.out, data.out_n);
        if (!st.capturing && !tried && (k == PIC_D_FAST || (k == PIC_D_SIMPLE && capture_mode == PIC_CAP_ANY)))
            start_capture();
        else if (st.capturing && total >= MAX_FILE)
            finish("4 MB, the longest");
        break;
    case DSTAR_TAP_END:
        if (st.capturing && !append(r, (uint32_t)len))
            finish(0);
        pict_save();
        in_call = 0;
        break;
    default:
        break;
    }
}

/* the records waiting, at most @max */
static void drain(int max)
{
    int len;

    while (max-- > 0 && (len = pic_ring_take(&ring, rec, sizeof rec)) > 0)
        take(rec, len);
    if (ring.lost != lost_seen) {       /* the card too slow: said where in the file */
        uint32_t d = ring.lost - lost_seen;
        uint8_t l[6] = { PIC_R_LOST, 4, (uint8_t)d, (uint8_t)(d >> 8), (uint8_t)(d >> 16), (uint8_t)(d >> 24) };

        lost_seen += d;
        side.lost += d;
        if (st.capturing)
            append(l, sizeof l);
    }
}

/* ---- the viewer */

static JDEC jd;
struct jin {
    uint32_t size, pos, spc, n_cl, sec_no;
    uint32_t *lba;
    uint8_t *sec;
};
/* where a picture of w x h goes: made ow x oh, of that the part from
 * left, top on into bw x bh at @to, rows of @stride */
struct acc {
    uint16_t r, g, b, n;
};
struct jout {
    int w, h, ow, oh, left, top, bw, bh, stride;
    uint16_t *to;
    struct acc *acc;                    /* made smaller: ACC_ROWS rows of sums, or 0 no memory: the nearest pixel */
    int row;                            /* the first row not given out yet */
    uint32_t mcus;
};
static struct jout jo;

static size_t jpg_in(JDEC *d, uint8_t *buf, size_t n)
{
    struct jin *j = d->device;
    size_t done = 0;

    while (done < n && j->pos < j->size) {
        uint32_t s = j->pos / 512, off = j->pos % 512, k = 512 - off, c = s / j->spc;

        if (k > n - done)
            k = (uint32_t)(n - done);
        if (k > j->size - j->pos)
            k = j->size - j->pos;
        if (buf) {
            if (s != j->sec_no) {
                if (c >= j->n_cl || sd_read(j->lba[c] + s % j->spc, 1, j->sec))
                    break;
                j->sec_no = s;
            }
            memcpy(buf + done, j->sec + off, k);
        }
        j->pos += k;
        done += k;
    }
    return done;
}

/* the summed rows before @end given out as their means */
static void acc_out(int end)
{
    for (; jo.row < end; jo.row++) {
        struct acc *a = jo.acc + jo.row % ACC_ROWS * jo.bw;
        int y = jo.row - jo.top;

        if (y >= 0 && y < jo.bh)
            for (int x = 0; x < jo.bw; x++)
                if (a[x].n)
                    jo.to[y * jo.stride + x] = pic_565((uint8_t)(a[x].r / a[x].n), (uint8_t)(a[x].g / a[x].n),
                                                       (uint8_t)(a[x].b / a[x].n));
        memset(a, 0, (size_t)jo.bw * sizeof *a);
    }
}

/* a decoded block (LVGL's copy gives blue, green, red) into the pixels
 * shown: made smaller each one the mean of its own, else as many as its
 * size says */
static int jpg_out(JDEC *d, void *bitmap, JRECT *rect)
{
    const uint8_t *px = bitmap;
    int wide = rect->right - rect->left + 1;

    (void)d;
    if (!(++jo.mcus & 255))
        watchdog_feed();                /* a big picture takes a while */
    if (jo.acc && !rect->left)
        acc_out(rect->top * jo.oh / jo.h);
    if ((rect->right + 1) * jo.ow / jo.w < jo.left || rect->left * jo.ow / jo.w >= jo.left + jo.bw)
        return 1;
    for (int y = rect->top; y <= rect->bottom; y++, px += 3 * wide) {
        int y0 = y * jo.oh / jo.h, y1 = (y + 1) * jo.oh / jo.h;

        if (y1 <= y0)
            y1 = y0 + 1;
        if (y1 <= jo.top || y0 >= jo.top + jo.bh)
            continue;
        for (int x = rect->left; x <= rect->right; x++) {
            const uint8_t *p = px + 3 * (x - rect->left);
            int x0 = x * jo.ow / jo.w - jo.left, x1 = (x + 1) * jo.ow / jo.w - jo.left;

            if (x1 <= x0)
                x1 = x0 + 1;
            if (x1 <= 0 || x0 >= jo.bw)
                continue;
            if (jo.acc) {
                struct acc *a = jo.acc + y0 % ACC_ROWS * jo.bw + (x0 < 0 ? 0 : x0);

                if (a->n < 250) {       /* 250 x 255 still fits */
                    a->r = (uint16_t)(a->r + p[2]);
                    a->g = (uint16_t)(a->g + p[1]);
                    a->b = (uint16_t)(a->b + p[0]);
                    a->n++;
                }
                continue;
            }
            for (int v = y0 < jo.top ? jo.top : y0; v < y1 && v < jo.top + jo.bh; v++)
                for (int u = x0 < 0 ? 0 : x0; u < x1 && u < jo.bw; u++)
                    jo.to[(v - jo.top) * jo.stride + u] = pic_565(p[2], p[1], p[0]);
        }
    }
    return 1;
}

static void free_buffer(void)
{
    set_mode(PIC_NONE);
    if (pixels)
        vPortFree(pixels);
    pixels = 0;
}

static void view_done(int state)
{
    taskENTER_CRITICAL();
    if (!asked)                         /* not asked for another meanwhile */
        st.view = state;
    st.view_seq++;
    st.draw_seq++;
    taskEXIT_CRITICAL();
}

static void view_failed(const char *name, const char *why, int r)
{
    format(b->text, sizeof b->text, "%s: %s", name, why);
    note(r, "%s", b->text);
    view_done(PIC_V_FAILED);
}

/* a RAW capture's sidecar as text */
static void view_side(uint32_t dir, const char *name, uint32_t bin_bytes)
{
    char side_name[13];
    uint32_t cluster, size;
    int r;

    pic_side_name(side_name, pic_raw_number(name));
    if (fat_find_in(dir, side_name, 0, &cluster, &size) || !size) {      /* beside it, where it is */
        format(b->text, sizeof b->text, "%s, %lu bytes: no %s beside it", name, (unsigned long)bin_bytes, side_name);
    } else {
        if (size > PIC_TEXT)
            size = PIC_TEXT;
        if ((r = fat_load(cluster, size, (uint8_t *)b->text, PIC_TEXT)) < 0) {
            view_failed(side_name, "not read", r);
            return;
        }
        b->text[size] = 0;
        for (uint32_t i = 0, o = 0; i <= size; i++) {       /* printable, lines by \n */
            char c = b->text[i];

            if (c == '\r')
                continue;
            b->text[o++] = c && c != '\n' && (c < 0x20 || c > 0x7E) ? '?' : c;
        }
    }
    view_done(PIC_V_TEXT);
}

/* A JPEG file from the card opened: 0 and jd ready, with jo.w, jo.h, its
 * comment in @about (if not 0); else why not, *r an error's code. *work
 * is to be given back when it is 0 */
static const char *jpg_open(uint32_t cluster, uint32_t size, uint8_t **work, struct pic_about *about, int *r)
{
    static struct jin j;
    struct dvp_said said;
    uint32_t need;
    int n, rc;

    *r = 0;
    if (size > JPG_MAX || size < 4)
        return size < 4 ? "empty" : "over 1 MB";
    *r = E_BUSY;
    if (!heap_room(POOL + LBA_N * 4 + 512) || !(*work = pvPortMalloc(POOL + LBA_N * 4 + 512)))
        return "no memory to decode it";
    memset(&j, 0, sizeof j);
    j.size = size;
    j.lba = (uint32_t *)(void *)(*work + POOL);
    j.sec = *work + POOL + LBA_N * 4;
    j.sec_no = 0xFFFFFFFFu;
    n = fat_map(cluster, size, j.lba, LBA_N, &j.spc);
    need = j.spc ? (size + 512 * j.spc - 1) / (512 * j.spc) : 0;
    if (n < 0 || !j.spc || (uint32_t)n < need) {
        vPortFree(*work);
        *r = n < 0 ? n : E_CHAIN;
        return "not read";
    }
    j.n_cl = (uint32_t)n;
    if (about) {
        memset(about, 0, sizeof *about);
        if (!sd_read(j.lba[0], 1, j.sec)) {     /* jd_prepare reads it anyway: kept */
            j.sec_no = 0;
            if (dvp_read_note(j.sec, size < 512 ? (int)size : 512, &said)) {
                memcpy(about->my, said.my, sizeof about->my);
                memcpy(about->to, said.to, sizeof about->to);
                memcpy(about->when, said.when, sizeof about->when);
                about->got = said.got;
                about->all = said.all;
            }
        }
    }
    *r = 0;
    rc = jd_prepare(&jd, jpg_in, *work, POOL, &j);
    if (rc == JDR_OK && jd.width && jd.height && jd.width <= JPG_SIDE && jd.height <= JPG_SIDE) {
        jo.w = jd.width;
        jo.h = jd.height;
        return 0;
    }
    vPortFree(*work);
    return rc == JDR_OK ? "over 2048 x 2048" : rc == JDR_FMT3 ? "not a baseline JPEG (progressive?)" : "not a JPEG it can read";
}

/* jo's picture decoded into the pixels, its ow, oh and the rest set; 0 or why not */
static const char *jpg_draw(uint8_t *work)
{
    size_t n = (size_t)(ACC_ROWS * jo.bw) * sizeof *jo.acc;
    int rc;

    jo.mcus = 0;
    jo.row = 0;
    jo.acc = 0;
    if (jo.ow < jo.w && heap_room(n) && (jo.acc = pvPortMalloc(n)))
        memset(jo.acc, 0, n);
    rc = jd_decomp(&jd, jpg_out, 0);
    if (jo.acc) {
        if (rc == JDR_OK)
            acc_out(jo.oh);
        vPortFree(jo.acc);
        jo.acc = 0;
    }
    vPortFree(work);
    return rc == JDR_OK ? 0 : rc == JDR_FMT3 ? "not a baseline JPEG (progressive?)" : "broken or cut short";
}

/* the window's edge along a side made @o long, @c of @n in the middle of @box */
static int window(int o, int box, int c, int n)
{
    int at = (int)((int64_t)c * o / n) - box / 2;

    return o <= box || at < 0 ? 0 : at > o - box ? o - box : at;
}

static void view_jpg(const char *name, uint32_t cluster, uint32_t size, int zoom, int cx, int cy)
{
    struct pic_about about;
    uint8_t *work = 0;
    const char *why;
    int r;

    if ((why = jpg_open(cluster, size, &work, &about, &r))) {
        view_failed(name, why, r);
        return;
    }
    if (zoom != 1 && zoom != 2 && zoom != 4) {
        zoom = 0;
        pic_fit(jo.w, jo.h, PIC_W, PIC_H, &jo.ow, &jo.oh);
    } else {
        jo.ow = jo.w * zoom;
        jo.oh = jo.h * zoom;
    }
    jo.bw = jo.ow < PIC_W ? jo.ow : PIC_W;
    jo.bh = jo.oh < PIC_H ? jo.oh : PIC_H;
    jo.left = window(jo.ow, PIC_W, cx, jo.w);
    jo.top = window(jo.oh, PIC_H, cy, jo.h);
    jo.stride = PIC_W;
    jo.to = pixels + (PIC_H - jo.bh) / 2 * PIC_W + (PIC_W - jo.bw) / 2;
    fill_with(0, PIC_W * PIC_H);
    if ((why = jpg_draw(work))) {
        view_failed(name, why, 0);
        return;
    }
    LOGI("%s: %d x %d shown %d x %d, %lu bytes of stack never used", name, jo.w, jo.h, jo.ow, jo.oh,
         (unsigned long)(uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t)));
    taskENTER_CRITICAL();
    st.view_w = jo.bw;
    st.view_h = jo.bh;
    st.pic_w = jo.w;
    st.pic_h = jo.h;
    st.view_zoom = zoom;
    st.view_x = jo.left * jo.w / jo.ow;
    st.view_y = jo.top * jo.h / jo.oh;
    st.view_sw = jo.bw * jo.w / jo.ow;
    st.view_sh = jo.bh * jo.h / jo.oh;
    st.view_about = about;
    taskEXIT_CRITICAL();
    view_done(PIC_V_IMAGE);
}

static void view(const char *name, int zoom, int cx, int cy)
{
    uint32_t dir, cluster, size;

    if (!buffer()) {
        view_failed(name, "no memory to show it", E_BUSY);
        return;
    }
    set_mode(PIC_VIEW);
    if (!ic705_dir) {
        view_failed(name, "no card", E_NOCARD);
        return;
    }
    if (sdp_find(SDP_PICTURE, name, &dir, &cluster, &size)) {
        view_failed(name, "not found", E_NOFILE);
        return;
    }
    if (pic_raw_number(name) > 0)
        view_side(dir, name, size);
    else if (pic_is_jpg(name))
        view_jpg(name, cluster, size, zoom, cx, cy);
    else
        view_failed(name, "not PICTURE's", 0);
}

/* the live picture's page opened: the one coming in as far as it is, or
 * the last one from its file */
static void show_live(void)
{
    uint32_t dir, cluster, size;
    uint8_t *work = 0;
    int r;

    if (!buffer())
        return;
    fill_with(NO_TILE, PIC_LIVE_W * PIC_LIVE_H);
    set_mode(PIC_LIVE);
    if (pict) {
        live_all(NO_TILE);
        return;
    }
    if (!live.name[0] || !ic705_dir || sdp_find(SDP_PICTURE, live.name, &dir, &cluster, &size) ||
        jpg_open(cluster, size, &work, 0, &r)) {
        memset(&live, 0, sizeof live);  /* gone: nothing to show */
        return;
    }
    jo.ow = jo.bw = jo.stride = PIC_LIVE_W;
    jo.oh = jo.bh = PIC_LIVE_H;
    jo.left = jo.top = 0;
    jo.to = pixels;
    if (jpg_draw(work)) {
        fill_with(NO_TILE, PIC_LIVE_W * PIC_LIVE_H);
        memset(&live, 0, sizeof live);
    }
    drawn();
}

/* ---- a picture made ready to send */

static struct {
    int on;
    char name[13];
    int w, h, quality, row;             /* row: of tiles, the next */
    struct dvp_tile t;                  /* what all have in common */
    int made;                           /* out holds all of it */
    uint8_t *out;                       /* from the heap: the packets, dv_send's too while it sends */
    uint32_t n;
} mk;

uint32_t pic_send_rest(uint32_t at)
{
    if (st.send != PIC_S_READY || at > mk.n)
        return 0;
    while (at && mk.out[at - 1] != '\r')        /* in a packet only at its end */
        at--;
    return at;
}

int pic_send_start(uint32_t from)
{
    uint32_t n;

    if (st.send != PIC_S_READY || from >= mk.n)
        return TXG_NO_MODE;
    n = mk.n - from;
    if (dv_send_pic_s(n) > DV_SEND_PIC_MAX_S) {
        for (n = 0; dv_send_pic_s(n + 1000) <= DV_SEND_PIC_MAX_S; n += 1000)
            ;
        n = pic_send_rest(from + n) - from;
    }
    return dv_send_pic_start(mk.out + from, n);
}

/* it came to @state, unless another was asked for meanwhile */
static void send_is(int state)
{
    mk.on = 0;
    taskENTER_CRITICAL();
    if (st.send == PIC_S_BUSY && !asked) {
        st.send = state;
        st.send_s = dv_send_pic_s(mk.n);
        st.send_bytes = mk.n;
        memcpy(st.send_my, mk.t.my, sizeof st.send_my);
    }
    st.draw_seq++;
    taskEXIT_CRITICAL();
}

static void send_free(void)
{
    if (mk.out && dv_send_busy() != DVS_PIC) {
        vPortFree(mk.out);
        mk.out = 0;
        mk.made = 0;
    }
}

static void send_begin(const char *name, int form)
{
    static char last[13];
    static int last_form = -1, number;
    struct settings s;
    int i = 0;

    mk.on = mk.made = 0;
    mk.n = 0;
    memset(&mk.t, 0, sizeof mk.t);
    if (!buffer() || dvp_format(form, &mk.w, &mk.h, &mk.quality) || !pic_is_jpg(name)) {
        send_is(PIC_S_FAILED);
        return;
    }
    set_mode(PIC_SEND);
    fill_with(NO_TILE, PIC_LIVE_W * PIC_LIVE_H);
    settings_get(&s);
    for (; i < DVP_CALL && s.my_call[i] > ' ' && s.my_call[i] != ','; i++)
        mk.t.my[i] = s.my_call[i];
    if (!i) {
        send_is(PIC_S_CALL);
        return;
    }
    if (!mk.out && !(heap_room(SEND_ROOM) && (mk.out = pvPortMalloc(SEND_ROOM)))) {
        note(E_BUSY, "No memory to send a picture");
        send_is(PIC_S_FAILED);
        return;
    }
    if (last_form < 0)
        number = (int)now_ms();         /* not where the last start began */
    if (form != last_form || strcmp(name, last))
        number++;                       /* the same again: what was lost is filled in there */
    last_form = form;
    memcpy(last, name, sizeof last);
    memcpy(mk.name, name, sizeof mk.name);
    format(mk.t.nn, sizeof mk.t.nn, "%02X", number & 0xFF);
    memcpy(mk.t.to, "CQCQCQ", 7);       /* all, as the ID-52 has it */
    mk.t.format = (uint8_t)form;
    mk.row = 0;
    mk.on = 1;
}

/* the packets read back as the other end does, into the page's buffer: how many */
static int send_look(void)
{
    struct look {
        struct dvp_rx rx;
        struct dvp_pic p;
        uint8_t rgb[16 * 16 * 3], one[DVP_PACKET];
    } *l;
    struct dvp_tile t;
    int n = 0;

    if (!heap_room(sizeof *l) || !(l = pvPortMalloc(sizeof *l)))
        return 0;
    dvp_rx_reset(&l->rx);
    for (uint32_t i = 0; i < mk.n; i++) {
        int k;

        if (!dvp_rx_byte(&l->rx, mk.out[i], &t))
            continue;
        if (!n++)
            dvp_begin(&l->p, &t, l->one, sizeof l->one);
        l->p.used = 0;                  /* one tile at a time */
        k = t.y * l->p.cols + t.x;
        if (dvp_put(&l->p, &t) > 0 && dvp_pixels(&l->p, k, l->rgb))
            put_tile(pixels, PIC_LIVE_W, PIC_LIVE_H, &l->p, k, l->rgb, 0);
    }
    vPortFree(l);
    watchdog_feed();
    return n;
}

/* as many rows of tiles as the buffer holds: the file decoded into them,
 * fitted into the picture's sides amid black, and coded */
static void send_turn(void)
{
    static uint8_t mcu[DVP_PACKET];
    uint32_t dir, cluster, size;
    uint8_t rgb[16 * 16 * 3], *work = 0;
    const char *why = "not found";
    int r = E_NOFILE, y0 = 16 * mk.row, rows = PIC_W * PIC_H / mk.w / 16, end, px, py;

    if (y0 + 16 * rows > mk.h)
        rows = (mk.h - y0 + 15) / 16;
    end = y0 + 16 * rows < mk.h ? y0 + 16 * rows : mk.h;
    if (!ic705_dir || sdp_find(SDP_PICTURE, mk.name, &dir, &cluster, &size) ||
        (why = jpg_open(cluster, size, &work, 0, &r))) {
        note(r, "%s: %s", mk.name, why);
        send_is(PIC_S_FAILED);
        return;
    }
    jo.ow = mk.w;                       /* also made bigger */
    jo.oh = jo.h * mk.w / jo.w;
    if (jo.oh > mk.h) {
        jo.oh = mk.h;
        jo.ow = jo.w * mk.h / jo.h;
    }
    jo.ow += !jo.ow;
    jo.oh += !jo.oh;
    px = (mk.w - jo.ow) / 2;
    py = (mk.h - jo.oh) / 2;
    jo.left = 0;
    jo.bw = jo.ow;
    jo.top = y0 > py ? y0 - py : 0;
    jo.bh = end - py - jo.top < jo.oh - jo.top ? end - py - jo.top : jo.oh - jo.top;
    if (jo.bh < 0)
        jo.bh = 0;
    jo.stride = mk.w;
    jo.to = pixels + (py + jo.top - y0) * mk.w + px;
    fill_with(0, mk.w * (end - y0));
    if ((why = jpg_draw(work))) {       /* nothing of it in these rows: read all the same */
        note(E_NOFILE, "%s: %s", mk.name, why);
        send_is(PIC_S_FAILED);
        return;
    }
    for (int i = 0; i < rows * mk.w / 16; i++) {
        int n;

        mk.t.x = (uint8_t)(i % (mk.w / 16));
        mk.t.y = (uint8_t)(mk.row + i / (mk.w / 16));
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++) {      /* under the last row: that one again */
                int at = 16 * mk.t.y + y < end ? 16 * mk.t.y + y : end - 1;
                uint16_t c = pixels[(at - y0) * mk.w + 16 * mk.t.x + x];
                uint8_t *p = rgb + 3 * (16 * y + x);

                p[0] = (uint8_t)((c >> 8 & 0xF8) | c >> 13);
                p[1] = (uint8_t)((c >> 3 & 0xFC) | (c >> 9 & 3));
                p[2] = (uint8_t)((c << 3 & 0xF8) | (c >> 2 & 7));
            }
        mk.t.data = mcu;
        mk.t.len = dvp_encode(rgb, mk.quality, mcu, sizeof mcu);
        n = mk.t.len ? dvp_packet(&mk.t, mk.out + mk.n, (int)(SEND_ROOM - mk.n)) : 0;
        mk.n += (uint32_t)n;
        if (!n) {
            fill_with(NO_TILE, PIC_LIVE_W * PIC_LIVE_H);
            send_is(PIC_S_LONG);
            return;
        }
    }
    watchdog_feed();
    mk.row += rows;
    if (end < mk.h)
        return;                         /* the next rows at the next turn: the calls go on meanwhile */
    fill_with(NO_TILE, PIC_LIVE_W * PIC_LIVE_H);
    if (send_look() != mk.w / 16 * mk.row) {
        note(E_BUSY, "%s: not made ready", mk.name);
        send_is(PIC_S_FAILED);
        return;
    }
    LOGI("%s: %d x %d at %d %%, %lu bytes, %d s to send", mk.name, mk.w, mk.h, mk.quality, (unsigned long)mk.n,
         dv_send_pic_s(mk.n));
    mk.made = 1;
    send_is(PIC_S_READY);
}

/* the one going out, on its page again: its packets are only read */
static void send_again(void)
{
    if (buffer()) {
        set_mode(PIC_SEND);
        fill_with(NO_TILE, PIC_LIVE_W * PIC_LIVE_H);
        send_look();
    }
    send_is(PIC_S_READY);
}

/* ---- the small ones */

/* the list's files from @top on, those already drawn at their place left */
static void show_thumbs(int top)
{
    if (!buffer())
        return;
    if (st.mode != PIC_THUMBS) {
        memset(thumbs, 0, sizeof thumbs);
        set_mode(PIC_THUMBS);
    }
    for (int i = 0; i < PIC_THUMB_N; i++) {
        struct pic_thumb t = { 0 };
        struct pic_file f;

        if (!pic_list(top + i, &f)) {
            memcpy(t.name, f.name, sizeof t.name);
            t.bytes = f.bytes;
            t.done = !f.jpg;
        }
        if (thumbs[i].done && thumbs[i].bytes == t.bytes && !strcmp(thumbs[i].name, t.name))
            continue;
        taskENTER_CRITICAL();
        thumbs[i] = t;
        taskEXIT_CRITICAL();
    }
    drawn();
}

/* one more of them read, a turn; a picture that is not taken has no pixels */
static void next_thumb(void)
{
    struct pic_thumb t;
    uint32_t dir, cluster, size;
    uint8_t *work = 0;
    int i, r;

    for (i = 0; i < PIC_THUMB_N && (!thumbs[i].name[0] || thumbs[i].done); i++)
        ;
    if (i == PIC_THUMB_N || !pixels)
        return;
    t = thumbs[i];
    if (ic705_dir && !sdp_find(SDP_PICTURE, t.name, &dir, &cluster, &size) &&
        !jpg_open(cluster, size, &work, &t.about, &r)) {
        pic_fit(jo.w, jo.h, PIC_THUMB_W, PIC_THUMB_H, &jo.ow, &jo.oh);
        jo.bw = jo.ow;
        jo.bh = jo.oh;
        jo.left = jo.top = 0;
        jo.stride = PIC_THUMB_W;
        jo.to = pixels + i * PIC_THUMB_W * PIC_THUMB_H;
        if (!jpg_draw(work)) {
            t.w = jo.ow;
            t.h = jo.oh;
        }
    }
    t.done = 1;
    taskENTER_CRITICAL();
    thumbs[i] = t;
    st.draw_seq++;
    taskEXIT_CRITICAL();
}

/* ---- the turn */

/* @name off the card, a RAW file's sidecar with it: 0, or the error */
static int delete_one(const char *name)
{
    uint32_t dir, cluster, size;
    char t[13];
    int r, no = pic_raw_number(name);

    if (st.capturing && !strcmp(name, st.name))
        return E_BUSY;
    if (sdp_find(SDP_PICTURE, name, &dir, &cluster, &size))
        return E_NOFILE;
    if ((r = fat_done(fat_delete(dir, name))))
        return r;
    if (kept && !strcmp(name, kept_name))
        kept_drop();                    /* its rest, if it comes, is a new picture */
    if (!strcmp(name, live.name))
        live.name[0] = 0;
    if (no > 0) {
        pic_side_name(t, no);
        if (!fat_find_in(dir, t, 0, &cluster, &size))
            r = fat_done(fat_delete(dir, t));
    }
    return r;
}

#define DEL_TURN 4                      /* files a turn: the calls go on meanwhile */

struct raws {
    char name[DEL_TURN][13];
    int n;
};

static void each_raw(const char *name, uint32_t size, int is_dir, void *ctx)
{
    struct raws *x = ctx;

    (void)size;
    if (is_dir || x->n == DEL_TURN || pic_raw_number(name) <= 0 || (st.capturing && !strcmp(name, st.name)))
        return;
    format(x->name[x->n++], sizeof x->name[0], "%s", name);
}

static void delete_some(void)
{
    static struct raws x;
    static int all, count;
    char name[13];
    int r = 0;

    taskENTER_CRITICAL();
    memcpy(name, asked_del, sizeof name);
    asked_del[0] = 0;
    all |= asked_del_raw;
    asked_del_raw = 0;
    taskEXIT_CRITICAL();
    if (!name[0] && !all)
        return;
    if (!ic705_dir) {
        r = E_NOCARD;
    } else if (name[0]) {
        r = delete_one(name);
        count++;
    } else {
        x.n = 0;
        sdp_each(SDP_PICTURE, each_raw, &x);
        for (int i = 0; i < x.n && !r; i++, count++)
            r = delete_one(x.name[i]);
        watchdog_feed();
        if (x.n && !r)
            return;                     /* the next ones at the next turn */
    }
    if (r)
        note(r, "Not deleted: %s", error_name(r));
    else
        note(0, "Deleted: %d", count);
    all = count = 0;
    look();
    taskENTER_CRITICAL();
    st.deleted++;
    taskEXIT_CRITICAL();
}

void pic_poll(void)
{
    static int page, listed;            /* the page is open; the folder read since */
    int job, zoom, x, y, top;
    char name[13];

    if (!b)
        return;
    in_card = 1;
    taskENTER_CRITICAL();
    job = asked;
    asked = PIC_NONE;
    memcpy(name, asked_name, sizeof name);
    zoom = asked_zoom;
    x = asked_x;
    y = asked_y;
    top = asked_top;
    taskEXIT_CRITICAL();
    if (!ic705_dir && st.capturing) {
        stream.first = stream.last = stream.size = 0;  /* the card gone: nothing to give back */
        drop_block();
        set_capturing(0, 0);
        note(E_NOCARD, "The card is gone: the capture is lost");
    }
    if (capture_mode == PIC_CAP_OFF && in_call) {
        finish("capture switched off");
        pict_drop();
        live.on = 0;
        in_call = 0;
        pic_ring_skip(&ring);
    }
    if (kept && (!ic705_dir || capture_mode == PIC_CAP_OFF || (!in_call && now_ms() - kept_at >= PICT_KEEP)))
        kept_drop();
    drain(TURN);
    delete_some();
    if (job == PIC_SEND && dv_send_busy() == DVS_PIC && mk.made && zoom == mk.t.format && !strcmp(name, mk.name)) {
        page = 1;
        send_again();
        job = PIC_NONE;
    } else if (job == PIC_SEND && dv_send_busy() == DVS_PIC) { /* the last one's packets still going out */
        taskENTER_CRITICAL();
        if (!asked)
            asked = PIC_SEND;
        taskEXIT_CRITICAL();
        job = PIC_NONE;
    }
    if (job == PIC_CLOSE)
        page = 0;
    else if (job != PIC_NONE && job != PIC_LOOK && !page) {
        page = 1;
        listed = 0;
    }
    if (!ic705_dir)
        listed = 0;
    else if (page && !listed) {         /* the page opened, or the card back: the folder as it is now */
        look();
        listed = 1;
    }
    if (job != PIC_NONE && job != PIC_LOOK)
        mk.on = 0;                      /* the buffer is another's */
    if (!mk.on && st.send == PIC_S_NONE)
        send_free();
    switch (job) {
    case PIC_LOOK:
        look();
        break;
    case PIC_LIVE:
        show_live();
        break;
    case PIC_THUMBS:
        show_thumbs(top);
        break;
    case PIC_VIEW:
        view(name, zoom, x, y);
        break;
    case PIC_SEND:
        send_begin(name, zoom);
        break;
    case PIC_CLOSE:
        free_buffer();
        view_done(PIC_V_NONE);
        break;
    default:
        if (mk.on)
            send_turn();
        else if (st.mode == PIC_THUMBS)
            next_thumb();
        break;
    }
    publish();
    in_card = 0;
}

void pic_flush(void)
{
    if (!b || (!st.capturing && !pict) || in_card)
        return;
    drain(RING_N);
    finish("switched off");
    pict_save();
}
