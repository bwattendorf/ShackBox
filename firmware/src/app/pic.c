/* PICTURE: see pic.h */
#define LOG_TAG "pic"
#include "FreeRTOS.h"
#include "task.h"
#include "heap_room.h"
#include "errors.h"
#include "fat.h"
#include "gps.h"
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
static uint16_t *pixels;                /* the remote task's: given out while PIC_V_IMAGE */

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

void pic_ask(int job, const char *name)
{
    taskENTER_CRITICAL();
    asked = job;
    if (name)
        format(asked_name, sizeof asked_name, "%s", name);
    if (job == PIC_VIEW || job == PIC_UNVIEW) {
        st.view = job == PIC_VIEW ? PIC_V_BUSY : PIC_V_NONE;    /* the old pixels no longer shown */
        format(st.view_name, sizeof st.view_name, "%s", job == PIC_VIEW ? asked_name : "");
    }
    taskEXIT_CRITICAL();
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

const uint16_t *pic_view_pixels(void)
{
    return pixels;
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

static void publish(void)
{
    taskENTER_CRITICAL();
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

/* ---- an Icom picture in the call's data (dvpic.h) */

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
    if (!same && max_dvp >= PIC_MAX_NO) {
        note(E_DIRFULL, "The picture is not kept: no names left (DVP99999)");
        pict_drop();
        return;
    }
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
        if (pict || pict_open(&t))
            dvp_put(pict, &t);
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
struct jout {
    int w, h, ow, oh;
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

/* a decoded block (LVGL's copy gives blue, green, red) into the pixels shown, every source pixel to
 * its nearest */
static int jpg_out(JDEC *d, void *bitmap, JRECT *rect)
{
    const uint8_t *px = bitmap;

    (void)d;
    if (!(++jo.mcus & 255))
        watchdog_feed();                /* a big picture takes a while */
    for (int y = rect->top; y <= rect->bottom; y++) {
        int dy = y * jo.oh / jo.h;

        for (int x = rect->left; x <= rect->right; x++, px += 3) {
            int dx = x * jo.ow / jo.w;

            if (dx < jo.ow && dy < jo.oh)
                pixels[dy * jo.ow + dx] = pic_565(px[2], px[1], px[0]);
        }
    }
    return 1;
}

static void free_view(void)
{
    if (pixels)
        vPortFree(pixels);
    pixels = 0;
}

static void view_done(int state, int ow, int oh, int w, int h)
{
    taskENTER_CRITICAL();
    if (!asked) {                       /* not asked for another meanwhile */
        st.view = state;
        st.view_w = ow;
        st.view_h = oh;
        st.pic_w = w;
        st.pic_h = h;
    }
    st.view_seq++;
    taskEXIT_CRITICAL();
}

static void view_failed(const char *name, const char *why, int r)
{
    format(b->text, sizeof b->text, "%s: %s", name, why);
    note(r, "%s", b->text);
    view_done(PIC_V_FAILED, 0, 0, 0, 0);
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
    view_done(PIC_V_TEXT, 0, 0, 0, 0);
}

static void view_jpg(const char *name, uint32_t cluster, uint32_t size)
{
    static struct jin j;
    uint8_t *work;
    uint32_t need;
    int n, ow, oh, rc;

    if (size > JPG_MAX || size < 4) {
        view_failed(name, size < 4 ? "empty" : "over 1 MB", 0);
        return;
    }
    if (!heap_room(POOL + LBA_N * 4 + 512) || !(work = pvPortMalloc(POOL + LBA_N * 4 + 512))) {
        view_failed(name, "no memory to decode it", E_BUSY);
        return;
    }
    memset(&j, 0, sizeof j);
    j.size = size;
    j.lba = (uint32_t *)(void *)(work + POOL);
    j.sec = work + POOL + LBA_N * 4;
    j.sec_no = 0xFFFFFFFFu;
    n = fat_map(cluster, size, j.lba, LBA_N, &j.spc);
    need = j.spc ? (size + 512 * j.spc - 1) / (512 * j.spc) : 0;
    if (n < 0 || !j.spc || (uint32_t)n < need) {
        vPortFree(work);
        view_failed(name, "not read", n < 0 ? n : E_CHAIN);
        return;
    }
    j.n_cl = (uint32_t)n;
    rc = jd_prepare(&jd, jpg_in, work, POOL, &j);
    if (rc != JDR_OK) {
        vPortFree(work);
        view_failed(name, rc == JDR_FMT3 ? "not a baseline JPEG (progressive?)" : "not a JPEG it can read", 0);
        return;
    }
    if (jd.width > JPG_SIDE || jd.height > JPG_SIDE || pic_fit(jd.width, jd.height, PIC_VIEW_W, PIC_VIEW_H, &ow, &oh)) {
        vPortFree(work);
        view_failed(name, "over 2048 x 2048", 0);
        return;
    }
    if (!heap_room((size_t)ow * (size_t)oh * 2) || !(pixels = pvPortMalloc((size_t)ow * (size_t)oh * 2))) {
        vPortFree(work);
        view_failed(name, "no memory to show it", E_BUSY);
        return;
    }
    memset(pixels, 0, (size_t)ow * (size_t)oh * 2);
    jo.w = jd.width;
    jo.h = jd.height;
    jo.ow = ow;
    jo.oh = oh;
    jo.mcus = 0;
    rc = jd_decomp(&jd, jpg_out, 0);
    vPortFree(work);
    if (rc != JDR_OK) {
        free_view();
        view_failed(name, rc == JDR_FMT3 ? "not a baseline JPEG (progressive?)" : "broken or cut short", 0);
        return;
    }
    LOGI("%s: %d x %d shown %d x %d, %lu bytes of stack never used", name, jo.w, jo.h, ow, oh,
         (unsigned long)(uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t)));
    view_done(PIC_V_IMAGE, ow, oh, jo.w, jo.h);
}

static void view(const char *name)
{
    uint32_t dir, cluster, size;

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
        view_jpg(name, cluster, size);
    else
        view_failed(name, "not PICTURE's", 0);
}

/* ---- the turn */

void pic_poll(void)
{
    int job;
    char name[13];

    if (!b)
        return;
    in_card = 1;
    taskENTER_CRITICAL();
    job = asked;
    asked = PIC_NONE;
    memcpy(name, asked_name, sizeof name);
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
        in_call = 0;
        pic_ring_skip(&ring);
    }
    if (kept && (!ic705_dir || capture_mode == PIC_CAP_OFF || (!in_call && now_ms() - kept_at >= PICT_KEEP)))
        kept_drop();
    drain(TURN);
    switch (job) {
    case PIC_LOOK:
        look();
        break;
    case PIC_VIEW:
        free_view();
        view(name);
        break;
    case PIC_UNVIEW:
        free_view();
        view_done(PIC_V_NONE, 0, 0, 0, 0);
        break;
    default:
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
