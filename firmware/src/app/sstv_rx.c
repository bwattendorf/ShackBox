/* SSTV receive: see sstv_rx.h */
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "errors.h"
#include "fat.h"
#include "gps.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "shackbox_sstv.h"
#include "kit_radio.h"
#include "recfile.h"
#include "remote.h"
#include "sd.h"
#include "sstv_pd.h"
#include "sstv_rx.h"
#include "sd_paths.h"

#undef LOG_TAG
#define LOG_TAG "sstv"

#define RING_N  16384u                  /* 1 s of the 16 kHz feed */
#define KEEP_N  (RING_N / 2)            /* fallen behind: this much kept */
#define BLK     240                     /* 20 ms at 12 kHz to the decoder at a time */
#define LEVEL_N 1200                    /* the level over 0.1 s */
#define POLL_MS 20
/* words: 8 kB. The deepest call, from the disassembly: sstv_task 128 bytes,
 * sbx_sstv_rx_push 160 (d8-d15 saved), then Decoder::demod 80, sinf 40
 * and libm's rem_pio2_large 648 (768), or a callback's LOGI (on_end 32,
 * log_write 504, vformat 96): about 1.1 kB, 1.4 kB with the VFP's context.
 * The library's state is in the heap area lent to it (no big frame seen:
 * its largest is 648 bytes); each picture's end logs what was never used. */
#define STACK   2048
#define DATE    0x5B87                  /* 2025-12-07: without the GPS's date (as rec.c) */
#define LBA_N   512                     /* VIEW: a file of this many clusters at most */
#define LOCK_BYTES 256                  /* a mutex from the heap, and more */

static int16_t ring[RING_N];
static volatile uint32_t ring_w;
static int16_t blk[BLK];
static struct sstv_rs rs;
static TaskHandle_t task;
static SemaphoreHandle_t lock;          /* pic[]'s pixels: the task's lines, the card's jobs */
static uint8_t *pic;                    /* the task's (made, given back); the card's under the lock */
static int clear_pending;               /* the task's: the picture to blank when the lock is free */
/* pic[] holds the picture before the one coming in, and the card is still to
 * save it: not blanked, no line kept, until it has (sstv_rx_poll) */
static volatile uint8_t old_wait;
/* the picture lent to SSTV send (sstv_tx.c): not written (lines, CLEAR,
   VIEW) nor freed while lent, nor for LEND_GRACE_MS after it is given
   back (the voc task may be finishing a line from it then) */
static volatile uint8_t lent, grace;   /* lent; given back LEND_GRACE_MS ago at most */
static volatile TickType_t unlent_at;
#define LEND_GRACE_MS 100
static volatile int auto_save = 1;
static int seconds[3];                  /* a picture of each mode (1, 2) takes: asked outside the callbacks */
/* our modes' receiver (sstv_pd.h: PD, Scottie, Robot), the task's, from the heap with the
 * picture; it and shackbox-modes' Martin decoder hear the audio in turn:
 * while one has a picture coming the other is not fed */
static struct sstv_pd *pd;
/* shackbox-modes' Martin receiver (M1 and M2, bits 0 and 1), in memory lent
 * to it from the heap with the picture: none of it held while the page is
 * closed */
#define MARTIN_MODES 3u
#define MRX_BYTES ((size_t)sbx_sstv_rxw_size(MARTIN_MODES))
static void *mrx;
static int martin_rx;                   /* the Martin decoder has a picture coming */

static struct {
    int on;
    uint32_t gen, clear;
} want;

/* shared: under a critical section */
static struct sstv_status st;
static const uint8_t *shown;            /* pic for the gui, while on */
static struct sstv_file list[SSTV_LIST];
static int asked;
static char asked_name[13];

/* the remote task's own */
static int max_no;
static uint32_t lba[LBA_N];
static uint8_t sector[512] __attribute__((aligned(4)));
static struct sstv_rd rd;

void sstv_rx_sample(int16_t s)
{
    ring[ring_w % RING_N] = s;
    __asm__ volatile("" ::: "memory");  /* the sample in place before the count */
    ring_w++;
}

/* ------------------------------------------------------------ the decoder's side */

/* the picture lent now, or given back too lately to touch */
static int kept_lent(void)
{
    int k;

    taskENTER_CRITICAL();
    k = lent || (grace && xTaskGetTickCount() - unlent_at < pdMS_TO_TICKS(LEND_GRACE_MS));
    if (!k)
        grace = 0;
    taskEXIT_CRITICAL();
    return k;
}

/* the picture blanked, if the card does not have it now (nor SSTV send) */
static void try_clear(void)
{
    if (!clear_pending || old_wait || kept_lent() || xSemaphoreTake(lock, 0) != pdTRUE)
        return;
    if (pic)
        sstv_bmp_blank(pic);
    clear_pending = 0;
    xSemaphoreGive(lock);
    taskENTER_CRITICAL();
    st.seq++;
    taskEXIT_CRITICAL();
}

static uint32_t stack_free(void)
{
    return (uint32_t)uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t);
}

/* the mode's name: "Martin M1", "PD120"; "" none */
const char *sstv_rx_mode_name(int mode)
{
    const struct sstv_pd_mode *m = sstv_pd_mode(mode);

    return mode == 1 ? "Martin M1" : mode == 2 ? "Martin M2" : m ? m->name : "";
}

/* the decoders' events (from sbx_sstv_rxw_push and sstv_pd_push, in the task) */
static void on_end(int lost);

static void on_start(int mode)
{
    int pd_mode = sstv_pd_mode(mode) != 0;

    if (st.state == SSTV_S_RX)          /* the other decoder's picture, cut short by this one */
        on_end(1);
    taskENTER_CRITICAL();
    if (st.busy & SSTV_J_SAVE && st.has && !st.saved)
        old_wait = 1;
    st.state = SSTV_S_RX;
    st.mode = mode;
    st.seconds = mode == 1 || mode == 2 ? seconds[mode] : (sstv_pd_tenths(mode) + 5) / 10;
    st.rows = pd_mode ? sstv_pd_rows(mode) : SSTV_H;
    st.line = st.lines = st.missed = st.heard = st.signal = 0;
    st.has = st.saved = 0;
    st.name[0] = 0;
    st.pictures++;
    taskEXIT_CRITICAL();
    clear_pending = 1;
    try_clear();
    LOGI("%s: a picture begins", sstv_rx_mode_name(mode));
}

static void on_martin_start(int mode)
{
    martin_rx = 1;
    if (pd)
        sstv_pd_reset(pd);
    on_start(mode);
}

static void on_pd_start(int vis)
{
    martin_rx = 0;
    sbx_sstv_rxw_reset(mrx);
    on_start(vis);
}

static void on_line(int y, const uint8_t *rgb)
{
    int kept = 0;

    if (y < 0 || y >= SSTV_H)
        return;
    if (!old_wait && !kept_lent() && xSemaphoreTake(lock, 0) == pdTRUE) {      /* lent: the line is not kept */
        if (pic) {
            if (clear_pending) {
                sstv_bmp_blank(pic);
                clear_pending = 0;
            }
            sstv_line_565(rgb, sstv_row(pic, y), SSTV_W);
            kept = 1;
        }
        xSemaphoreGive(lock);
    }
    taskENTER_CRITICAL();
    st.line = y + 1;
    st.lines++;
    st.missed += !kept;
    st.heard += !(st.signal & SSTV_PD_GONE);
    st.has |= kept;
    st.saved = 0;                       /* saved part way: a later save has more */
    st.seq++;
    taskEXIT_CRITICAL();
}

static void ask_save_if(int lines)
{
    if (auto_save && lines >= SSTV_SAVE_MIN)
        sstv_rx_ask(SSTV_J_SAVE, 0);
}

static void on_end(int lost)
{
    int lines, missed, heard;

    taskENTER_CRITICAL();
    st.state = lost ? SSTV_S_LOST : SSTV_S_DONE;
    lines = st.lines;
    missed = st.missed;
    heard = st.heard;
    st.stack_free = stack_free();
    taskEXIT_CRITICAL();
    LOGI("%s: %s, %d lines (%d not kept, %d in a fade); %lu bytes of stack never used", sstv_rx_mode_name(st.mode),
         lost ? "sync lost" : "done", lines, missed, lines - heard, (unsigned long)st.stack_free);
    ask_save_if(heard);
}

/* a picture's end: the other decoder starts afresh (it was not fed) */
static void on_martin_end(int lost)
{
    martin_rx = 0;
    if (pd)
        sstv_pd_reset(pd);
    on_end(lost);
}

static void on_pd_end(int lost)
{
    sbx_sstv_rxw_reset(mrx);
    on_end(lost);
}

static const struct sstv_pd_cb pd_cb = { on_pd_start, on_line, on_pd_end };

/* both decoders looking for a VIS anew */
static void decoders_reset(void)
{
    sbx_sstv_rxw_reset(mrx);
    martin_rx = 0;
    if (pd)
        sstv_pd_reset(pd);
}

/* the picture's buffer, the PD receiver and the Martin receiver's area from
 * the heap, once each time the page opens (all three, or none: a NULL from
 * any gives the others back, and the page says there is no room) */
static void take_memory(void)
{
    if (!pic && heap_room(SSTV_BMP_BYTES + sizeof *pd + MRX_BYTES) && (pic = pvPortMalloc(SSTV_BMP_BYTES)) != 0) {
        pd = pvPortMalloc(sizeof *pd);
        mrx = pd ? pvPortMalloc(MRX_BYTES) : 0;
        if (!mrx || sbx_sstv_rxw_init(mrx, (uint32_t)MRX_BYTES, MARTIN_MODES)) {
            vPortFree(mrx);
            vPortFree(pd);
            vPortFree(pic);
            mrx = 0;
            pd = 0;
            pic = 0;
        } else {
            sbx_sstv_rxw_set(mrx, on_martin_start, on_line, on_martin_end);
            sstv_pd_init(pd, &pd_cb);
            sstv_bmp_blank(pic);
            LOGI("%u bytes of heap for the picture, %u for the PD receiver and %u for Martin's, %u left",
                 (unsigned)SSTV_BMP_BYTES, (unsigned)sizeof *pd, (unsigned)MRX_BYTES,
                 (unsigned)xPortGetFreeHeapSize());
        }
    }
    taskENTER_CRITICAL();
    shown = pic;
    st.no_mem = !pic;
    st.has = st.saved = 0;
    st.name[0] = 0;
    taskEXIT_CRITICAL();
    if (!pic)
        LOGW("no heap for the picture and the receivers (%u bytes; %u free)",
             (unsigned)(SSTV_BMP_BYTES + sizeof *pd + MRX_BYTES), (unsigned)xPortGetFreeHeapSize());
}

/* the page closed: the buffer back once no save waits for it */
static void give_memory(void)
{
    int keep;

    if (!pic)
        return;
    taskENTER_CRITICAL();
    keep = want.on || (asked & SSTV_J_SAVE) || (st.busy & SSTV_J_SAVE) || kept_lent();
    if (!keep)
        shown = 0;
    taskEXIT_CRITICAL();
    if (keep)
        return;
    xSemaphoreTake(lock, portMAX_DELAY);    /* any card job on it done */
    vPortFree(pic);
    pic = 0;
    xSemaphoreGive(lock);
    vPortFree(pd);                      /* the task's own: not decoding now */
    pd = 0;
    sbx_sstv_rxw_done(mrx);             /* the task's own too */
    vPortFree(mrx);
    mrx = 0;
    LOGI("the picture's and the receivers' heap given back");
}

static void start_decoding(void)
{
    take_memory();
    kit_rx_audio(KIT_RX_MAIN, sstv_rx_sample);
    sstv_rs_reset(&rs);
    decoders_reset();
    taskENTER_CRITICAL();
    st.on = 1;
    st.state = SSTV_S_WAIT;
    st.mode = st.line = st.lines = st.missed = st.signal = 0;
    taskEXIT_CRITICAL();
    clear_pending = 1;
    try_clear();
}

static void stop_decoding(void)
{
    int rx, lines;

    kit_rx_audio(KIT_RX_MAIN, 0);
    taskENTER_CRITICAL();
    rx = st.state == SSTV_S_RX;
    lines = st.heard;
    st.on = 0;
    if (rx)
        st.state = SSTV_S_LOST;
    st.stack_free = stack_free();
    taskEXIT_CRITICAL();
    decoders_reset();
    if (rx)
        ask_save_if(lines);             /* cut short by the page closing */
    LOGI("stopped, %lu bytes of stack never used", (unsigned long)st.stack_free);
}

/* off, the picture given back, and still not wanted: the task ends. Its
 * handle let go first (in the critical section that reads the request),
 * so that sstv_rx_on makes a new one from then on. The lock stays: the
 * card's jobs (the remote task) take it at any time. */
static int leave(void)
{
    int bye;

    taskENTER_CRITICAL();
    bye = !want.on;
    if (bye)
        task = 0;
    taskEXIT_CRITICAL();
    return bye;
}

/* 12 kHz audio to the decoders: both while neither has a picture coming,
 * or the syncs of the one coming are missing (a new picture, the other's,
 * may begin in the fade), else the one that has (no picture, no pd, no mrx:
 * the page has no memory). Then how that picture's signal is. */
static void push(const int16_t *x, int n)
{
    int signal;

    if (!pd || !mrx)
        return;
    if (!sstv_pd_busy(pd) || sstv_pd_flags(pd) & SSTV_PD_MISSING)
        sbx_sstv_rxw_push(mrx, x, (uint32_t)n);
    if (!martin_rx || sbx_sstv_rxw_signal(mrx) & SSTV_PD_MISSING)
        sstv_pd_push(pd, x, (uint32_t)n);
    if (!martin_rx && !sstv_pd_busy(pd))
        return;                         /* none coming: the last one's stays */
    signal = martin_rx ? (int)sbx_sstv_rxw_signal(mrx) : sstv_pd_flags(pd);
    taskENTER_CRITICAL();
    st.signal = signal & (SSTV_PD_GONE | SSTV_PD_RESUMED | SSTV_PD_JOINED);
    taskEXIT_CRITICAL();
}

static void sstv_task(void *arg)
{
    uint32_t gen = 0, cleared = 0, r = 0;
    uint64_t sum = 0;
    int on = 0, ln = 0;

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the decoder is built hard-float */
    seconds[1] = (int)sbx_sstv_seconds(1);
    seconds[2] = (int)sbx_sstv_seconds(2);
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        if (want.gen != gen) {
            int w, c;

            taskENTER_CRITICAL();
            gen = want.gen;
            w = want.on;
            c = want.clear != cleared;
            cleared = want.clear;
            taskEXIT_CRITICAL();
            if (w && !on) {
                start_decoding();
                r = ring_w;             /* from now: nothing heard before */
                sum = 0;
                ln = 0;
            } else if (!w && on) {
                stop_decoding();
            }
            on = w;
            if (c && on) {
                decoders_reset();
                taskENTER_CRITICAL();
                st.state = SSTV_S_WAIT;
                st.mode = st.line = st.lines = st.missed = st.signal = 0;
                st.has = st.saved = 0;
                st.name[0] = 0;
                taskEXIT_CRITICAL();
                clear_pending = 1;
            }
        }
        if (!on) {
            give_memory();              /* once no save waits for it */
            if (!pic && leave())
                break;
            continue;
        }
        try_clear();
        {
            uint32_t w = ring_w, lost = 0;
            int n = 0;
            int16_t y;

            if (w - r > RING_N - BLK * 2) {     /* fallen behind: the oldest gone */
                lost = w - r - KEEP_N;
                r = w - KEEP_N;
            }
            while (r != w) {
                if (!sstv_rs_put(&rs, ring[r++ % RING_N], &y))
                    continue;
                sum += (uint64_t)((int32_t)y * y);
                if (++ln == LEVEL_N) {
                    int db = sstv_db10((uint32_t)(sum / LEVEL_N));

                    taskENTER_CRITICAL();
                    st.level10 = db;
                    taskEXIT_CRITICAL();
                    sum = 0;
                    ln = 0;
                }
                blk[n++] = y;
                if (n == BLK) {
                    push(blk, n);
                    n = 0;
                }
            }
            if (n)
                push(blk, n);
            if (lost) {
                taskENTER_CRITICAL();
                st.lost += lost;
                taskEXIT_CRITICAL();
            }
        }
    }
    vTaskDelete(0);                     /* the stack back to the heap (the idle task frees it) */
}

/* ------------------------------------------------------------ the gui's side */

/* on: the task, made if it has ended (or is ending: leave()); off: it
 * stops, gives the picture back and ends */
void sstv_rx_on(int on)
{
    int make;

    if (on && !lock && (!heap_room(LOCK_BYTES) || !(lock = xSemaphoreCreateMutex()))) {    /* once: kept */
        LOGE("no room for the lock");
        taskENTER_CRITICAL();
        st.no_mem = 1;
        taskEXIT_CRITICAL();
        return;
    }
    taskENTER_CRITICAL();
    want.on = on;
    want.gen++;
    make = on && !task;
    taskEXIT_CRITICAL();
    if (make && (!heap_room(HEAP_TASK(STACK) + SSTV_BMP_BYTES + sizeof(struct sstv_pd) + MRX_BYTES) ||
                 xTaskCreate(sstv_task, "sstv", STACK, 0, tskIDLE_PRIORITY + 1, &task) != pdPASS)) {
        task = 0;                       /* as dig and aprs: time-sliced with ft8 */
        LOGE("no room for the decoder and its picture (%u bytes free)", (unsigned)xPortGetFreeHeapSize());
        taskENTER_CRITICAL();
        want.on = 0;
        st.no_mem = 1;
        taskEXIT_CRITICAL();
    }
}

void sstv_rx_clear(void)
{
    taskENTER_CRITICAL();
    want.clear++;
    want.gen++;
    taskEXIT_CRITICAL();
}

void sstv_rx_auto(int on)
{
    auto_save = on;
}

int sstv_rx_auto_on(void)
{
    return auto_save;
}

const uint8_t *sstv_rx_lend(void)
{
    const uint8_t *p = 0;

    taskENTER_CRITICAL();
    if (want.on && shown && st.has && st.state != SSTV_S_RX && !lent && !((asked | st.busy) & SSTV_J_VIEW)) {
        lent = 1;
        grace = 0;
        p = shown;
    }
    taskEXIT_CRITICAL();
    return p;
}

void sstv_rx_unlend(void)
{
    taskENTER_CRITICAL();
    if (lent) {
        lent = 0;
        grace = 1;
        unlent_at = xTaskGetTickCount();
    }
    taskEXIT_CRITICAL();
}

const uint8_t *sstv_rx_pixels(void)
{
    const uint8_t *p;

    taskENTER_CRITICAL();
    p = want.on ? shown : 0;
    taskEXIT_CRITICAL();
    return p;
}

void sstv_rx_status(struct sstv_status *out)
{
    taskENTER_CRITICAL();
    *out = st;
    taskEXIT_CRITICAL();
}

int sstv_rx_list(int i, struct sstv_file *out)
{
    int r = -1;

    taskENTER_CRITICAL();
    if (i >= 0 && i < st.n) {
        *out = list[i];
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

void sstv_rx_ask(int job, const char *name)
{
    taskENTER_CRITICAL();
    asked |= job;
    if (name)
        format(asked_name, sizeof asked_name, "%s", name);
    st.busy |= job;
    taskEXIT_CRITICAL();
}

/* ------------------------------------------------------------ the card's side */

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

/* the GPS's date and time if it has them */
static void stamp(uint16_t *date, uint16_t *time)
{
    if (gps.time_ok && gps.year >= 2020 && gps.year < 2100) {
        *date = rec_fat_date(gps.year, gps.month, gps.day);
        *time = rec_fat_time(gps.hh, gps.mm, gps.ss);
    } else {
        *date = DATE;
        *time = 0;
    }
}

struct names {
    int n;
    struct sstv_file f[SSTV_LIST];
};

/* SSTV's files, the newest (highest number) SSTV_LIST kept */
static void each(const char *name, uint32_t size, int is_dir, void *ctx)
{
    struct names *x = ctx;
    int no = sstv_number(name), at;

    if (is_dir || no < 0)
        return;
    if (no > max_no)
        max_no = no;
    for (at = 0; at < x->n && sstv_number(x->f[at].name) > no; at++)
        ;
    if (at >= SSTV_LIST)
        return;
    if (x->n < SSTV_LIST)
        x->n++;
    memmove(&x->f[at + 1], &x->f[at], (size_t)(x->n - 1 - at) * sizeof x->f[0]);
    format(x->f[at].name, sizeof x->f[at].name, "%s", name);
    x->f[at].bytes = size;
}

static void look(void)
{
    static struct names x;

    x.n = 0;
    max_no = 0;
    sdp_each(SDP_SSTV, each, &x);       /* \SHACKBOX\SSTV, \IC-705\SSTV: none yet is made at the first save */
    taskENTER_CRITICAL();
    memcpy(list, x.f, sizeof list);
    st.n = x.n;
    st.list_seq++;
    st.looked = 1;
    taskEXIT_CRITICAL();
}

static void save(void)
{
    uint16_t date, time;
    uint32_t pictures, dir;
    char name[13];
    int r, has, saved;

    taskENTER_CRITICAL();
    has = st.has || old_wait;
    saved = st.saved && !old_wait;
    memcpy(name, st.name, sizeof name);
    taskEXIT_CRITICAL();
    if (!has) {
        note(0, "Nothing to save");
        return;
    }
    if (saved) {
        note(0, "Saved already, as %s", name);
        return;
    }
    stamp(&date, &time);
    look();                             /* the highest number in either folder, as it is now */
    if ((r = sdp_write_dir(SDP_SSTV, date, time, &dir))) {
        char where[24];

        sdp_path(SDP_SSTV, SDP_AT_WRITE, where, sizeof where);
        note(r, "%s not made", where);
        return;
    }
    if (max_no >= SSTV_MAX_NO) {
        note(E_DIRFULL, "No names left: delete SSTV9999.BMP");
        return;
    }
    sstv_name(name, max_no + 1);
    xSemaphoreTake(lock, portMAX_DELAY);
    if (!pic) {
        xSemaphoreGive(lock);
        note(0, "Nothing to save");
        return;
    }
    taskENTER_CRITICAL();
    pictures = st.pictures;
    taskEXIT_CRITICAL();
    r = fat_done(fat_write(dir, name, pic, SSTV_BMP_BYTES, date, time));
    xSemaphoreGive(lock);
    if (r) {
        note(r, r == E_DIRFULL ? "The SSTV folder is full" : "%s not written", name);
        return;
    }
    taskENTER_CRITICAL();
    if (st.pictures == pictures && !old_wait) {     /* the same picture still (a new one is not saved) */
        st.saved = 1;
        memcpy(st.name, name, sizeof name);
    }
    taskEXIT_CRITICAL();
    note(0, "Saved %s", name);
}

static void view(const char *name)
{
    uint32_t dir, cluster, size, spc, pictures;
    int k, r = 0, got = SSTV_RD_MORE;

    taskENTER_CRITICAL();
    k = st.state == SSTV_S_RX;
    pictures = st.pictures;
    taskEXIT_CRITICAL();
    if (k) {
        note(0, "A picture is coming in: VIEW after it");
        return;
    }
    if (kept_lent()) {
        note(0, "Sending the picture: VIEW after it");
        return;
    }
    if (sstv_number(name) < 0 || sdp_find(SDP_SSTV, name, &dir, &cluster, &size)) {
        note(E_NOFILE, "%s not found", name);
        return;
    }
    k = fat_map(cluster, size, lba, LBA_N, &spc);
    if (k < 0) {
        note(k, "%s not read", name);
        return;
    }
    if ((uint64_t)k * spc * 512 < size) {
        note(E_TOOBIG, "%s is too big to show", name);
        return;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    if (!pic) {
        xSemaphoreGive(lock);
        return;                         /* the page closed */
    }
    sstv_bmp_blank(pic);
    sstv_rd_init(&rd);
    for (uint32_t o = 0; o < size && got == SSTV_RD_MORE; o += 512) {
        uint32_t s = o / 512;

        if ((r = sd_read(lba[s / spc] + s % spc, 1, sector)))
            break;
        got = sstv_rd_feed(&rd, sector, size - o < 512 ? size - o : 512, pic);
    }
    xSemaphoreGive(lock);
    taskENTER_CRITICAL();
    if (st.pictures == pictures) {      /* not since replaced by a picture coming in */
        st.state = SSTV_S_FILE;
        st.mode = st.line = st.lines = st.missed = st.signal = 0;
        st.has = st.saved = 1;
        format(st.name, sizeof st.name, "%s", name);
    }
    st.seq++;
    taskEXIT_CRITICAL();
    if (r)
        note(r, "%s: the card failed", name);
    else if (got == SSTV_RD_BAD)
        note(0, "%s: not a BMP this can show", name);
    else if (got == SSTV_RD_MORE)
        note(0, "%s: cut short", name);
    else
        note(0, "%s, %d x %d", name, rd.w, rd.h);
}

void sstv_rx_poll(void)
{
    int job;
    char name[13];

    taskENTER_CRITICAL();
    job = asked;
    asked = 0;
    memcpy(name, asked_name, sizeof name);
    st.open = ic705_dir != 0;
    taskEXIT_CRITICAL();
    if (!job)
        return;
    if (!ic705_dir) {
        note(E_NOCARD, "No card");
    } else {
        if (job & SSTV_J_SAVE)
            save();
        if (job & SSTV_J_VIEW)
            view(name);
        if (job & (SSTV_J_LOOK | SSTV_J_SAVE))
            look();
    }
    taskENTER_CRITICAL();
    if (job & SSTV_J_SAVE)
        old_wait = 0;                   /* saved, or it could not be: the new one's turn */
    st.busy = asked;                    /* anything asked meanwhile */
    taskEXIT_CRITICAL();
}
