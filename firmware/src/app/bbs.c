/* The packet BBS: see bbs.h */
#undef LOG_TAG
#define LOG_TAG "bbs"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "aprs_rx.h"
#include "bbs.h"
#include "bbs_card.h"
#include "bbs_game.h"
#include "errors.h"
#include "gps.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "pkt_link.h"
#include "shackbox_bbs.h"
#include "radio.h"
#include "remote.h"
#include "settings.h"
#include "sd_paths.h"


#define BAND_MS 500                     /* the band lock asked again */

struct live {
    uint32_t seq;
    struct bbs_mon mon;
    struct bbs_box box;
    char call[BBS_CALL];
    int8_t call_state;
    uint32_t hz;
    uint8_t allowed;
    uint8_t card;                       /* BBS_CARD_* */
    int16_t card_err;
    uint16_t bad_files;
    /* the remote task's own: a file, a message, when to try again */
    uint32_t file[BBS_FILE_MAX / 4];
    sbx_bbs_msg msg;
    TickType_t retry_at;
};

static struct live *volatile L;         /* 0 until the page is first opened */
static SemaphoreHandle_t lock;
static volatile int listening;

static void take(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
}

static void give(int changed)
{
    if (changed)
        L->seq++;
    xSemaphoreGive(lock);
}

static uint32_t now_s(void)
{
    return (uint32_t)(xTaskGetTickCount() / configTICK_RATE_HZ);
}

/* ------------------------------------------------------------ the library's store */

/* The mailbox in RAM (the card behind it) as a store: the BBS's commands
 * over the packet link (bbs_cmd.h, pkt_link.c) use it, in the aprs task.
 * (The library's own BBS, sbx_bbs_set_store, is still not linked: it
 * does not fit in RAM, bbs_mon.h.) Indexes are oldest first. */
static int st_count(void *ctx)
{
    int n;

    take();
    n = L->box.n;
    give(0);
    return n;
}

static int st_load(void *ctx, int i, sbx_bbs_msg *out)
{
    int r = -1;

    take();
    if (i >= 0 && i < L->box.n) {
        *out = L->box.msg[i];
        r = 0;
    }
    give(0);
    return r;
}

static int st_add(void *ctx, sbx_bbs_msg *m)
{
    int r;

    take();
    r = bbs_box_add(&L->box, m) < 0 ? -1 : 0;
    give(!r);
    return r;
}

static int st_remove(void *ctx, int i)
{
    int r;

    take();
    r = bbs_box_remove(&L->box, i);
    give(!r);
    return r;
}

static int st_set_read(void *ctx, int i)
{
    int r;

    take();
    r = bbs_box_set_read(&L->box, i);
    give(!r);
    return r;
}

static const sbx_bbs_store_ops store = { 0, st_count, st_load, st_add, st_remove, st_set_read };

const sbx_bbs_store_ops *bbs_store(void)
{
    return L ? &store : 0;
}

/* ------------------------------------------------------------ the callers' card jobs */

/* one at a time: the aprs task fills it and sets st 1; the card's owner
 * does it and sets st 2; the aprs task takes the answer: 0 again */
static struct {
    volatile uint8_t st;
    uint8_t op;
    char name[13];
    void *buf;
    uint32_t n;
    int r;
} job;

int bbs_job_ask(int op, const char *name, void *buf, uint32_t n)
{
    if (!L || job.st)
        return -1;
    job.op = (uint8_t)op;
    format(job.name, sizeof job.name, "%s", name);
    job.buf = buf;
    job.n = n;
    __asm__ volatile("" ::: "memory");
    job.st = 1;
    return 0;
}

int bbs_job_done(void)
{
    if (job.st != 2)
        return BBS_IO_BUSY;
    __asm__ volatile("" ::: "memory");
    job.st = 0;
    return job.r;
}

static void job_do(void)
{
    switch (job.op) {
    case BBS_IO_LIST: job.r = bbs_card_files(ic705_dir, job.name, job.buf, (int)job.n); break;
    case BBS_IO_READ: job.r = bbs_card_get(ic705_dir, job.name, job.buf, job.n); break;
    case BBS_IO_WRITE: job.r = bbs_card_put(ic705_dir, job.name, job.buf, job.n); break;
    default: job.r = bbs_card_drop(ic705_dir, job.name); break;
    }
    __asm__ volatile("" ::: "memory");
    job.st = 2;
}

void *bbs_mem(uint32_t n)
{
    return heap_room(n) ? pvPortMalloc(n) : 0;
}

void bbs_mem_free(void *p)
{
    vPortFree(p);
}

int bbs_heard_line(int i, char *out, int size)
{
    int r = -1;

    take();
    for (int k = 0; k < L->mon.n_heard && k < BBS_HEARD; k++) {
        struct bbs_tnc2 a, b;
        int again = 0;

        if (bbs_tnc2_split(L->mon.heard[k].line, (int)strlen(L->mon.heard[k].line), &a))
            continue;
        for (int j = 0; j < k && !again; j++)
            again = !bbs_tnc2_split(L->mon.heard[j].line, (int)strlen(L->mon.heard[j].line), &b) &&
                    !strcmp(a.src, b.src);
        if (again || i--)
            continue;
        if (L->mon.heard[k].utc_min >= 0) {
            char t[8];

            bbs_utc_text(t, L->mon.heard[k].utc_min);
            format(out, size, "%s %s UTC", a.src, t);
        } else {
            format(out, size, "%s %lu min ago", a.src, (unsigned long)((now_s() - L->mon.heard[k].at_s) / 60));
        }
        r = 0;
        break;
    }
    give(0);
    return r;
}

/* ------------------------------------------------------------ the aprs task's */

/* each frame heard (inside the library's callback, on its big frame: a
 * few bytes of stack here, no library call) */
static void on_frame(const char *tnc2, int len)
{
    if (!L || !listening)
        return;
    pkt_link_frame(tnc2, len);          /* the link's channel and peer (no library call) */
    take();
    bbs_mon_frame(&L->mon, tnc2, len, L->call, L->allowed, now_s(), gps_utc_minutes());
    give(1);
}

/* every 100 ms: who we are, the band lock (the library's BBS, when it is
 * linked, is told and asked here: sbx_bbs_set_frequency, sbx_bbs_allowed) */
static void on_poll(void)
{
    static int ticks;
    struct settings s;
    char call[BBS_CALL];
    int state, allowed;
    uint32_t hz;

    if (!L)
        return;
    pkt_link_poll();                    /* the packet link and the BBS's answers (pkt_link.h) */
    if (ticks++ % (BAND_MS / 100))
        return;
    settings_get(&s);
    s.ft8_call[sizeof s.ft8_call - 1] = 0;
    state = bbs_call_make(s.ft8_call, bbs_ssid(&s), call);
    hz = radio.hz;
    allowed = bbs_band_allowed(hz);
    take();
    if (memcmp(call, L->call, sizeof call) || state != L->call_state || hz != L->hz ||
        allowed != L->allowed) {
        memcpy(L->call, call, sizeof call);
        L->call_state = (int8_t)state;
        L->hz = hz;
        L->allowed = (uint8_t)allowed;
        give(1);
    } else {
        give(0);
    }
}

static void on_fast(void)
{
    if (L)
        pkt_link_fast();                /* the link's next frame to the modulator, while keyed */
}

static const struct aprs_rx_hook hook = { on_frame, on_poll, on_fast };

/* ------------------------------------------------------------ the rest */

int bbs_ssid(const struct settings *s)
{
    return s->bbs_ssid >= 1 && s->bbs_ssid <= 16 ? s->bbs_ssid - 1 : BBS_SSID_DEFAULT;
}

uint8_t bbs_ssid_value(int ssid)
{
    return (uint8_t)(ssid >= 0 && ssid <= 15 ? ssid + 1 : 0);
}

void bbs_start(void)
{
    struct live *l;

    if (L)
        return;
    if (!lock && (!heap_room(256) || !(lock = xSemaphoreCreateMutex()))) {
        LOGW("no memory");
        return;
    }
    if (!heap_room(sizeof *l) || !(l = pvPortMalloc(sizeof *l))) {
        LOGW("no memory (%u bytes)", (unsigned)sizeof *l);
        return;
    }
    memset(l, 0, sizeof *l);
    bbs_mon_init(&l->mon);
    bbs_box_init(&l->box);
    l->call_state = -1;
    l->card = BBS_CARD_WAIT;
    l->seq = 1;
    __asm__ volatile("" ::: "memory");  /* all in place before the others see it */
    L = l;
    listening = 1;
    aprs_rx_hook(&hook);
    aprs_rx_use(APRS_RX_BBS, 1);
    LOGI("started: %u bytes; heap free %u", (unsigned)sizeof *l, (unsigned)xPortGetFreeHeapSize());
}

int bbs_started(void)
{
    return L != 0;
}

void bbs_listen(int on)
{
    if (!L)
        return;
    listening = !!on;
    aprs_rx_use(APRS_RX_BBS, on);
    take();
    give(1);
}

int bbs_listening(void)
{
    return L && listening;
}

uint32_t bbs_seq(void)
{
    return L ? L->seq : 0;
}

void bbs_snap(struct bbs_snap *out)
{
    memset(out, 0, sizeof *out);
    if (!L)
        return;
    take();
    out->seq = L->seq;
    out->now_s = now_s();
    out->utc_min = (int16_t)gps_utc_minutes();
    out->listening = (uint8_t)listening;
    out->call_state = L->call_state;
    memcpy(out->call, L->call, sizeof out->call);
    out->hz = L->hz;
    out->allowed = L->allowed;
    out->band = (uint8_t)bbs_band_reason(L->hz, L->allowed);
    out->mon = L->mon;
    out->card = L->card;
    out->card_err = L->card_err;
    out->bad_files = L->bad_files;
    out->dropped = L->box.dropped;
    out->n_msgs = L->box.n;
    for (int i = 0; i < L->box.n && i < BBS_MSGS; i++) {
        const sbx_bbs_msg *m = &L->box.msg[i];
        struct bbs_head *h = &out->head[i];

        h->number = m->number;
        h->read = m->read;
        memcpy(h->from, m->from, sizeof h->from);
        memcpy(h->to, m->to, sizeof h->to);
        memcpy(h->subject, m->subject, sizeof h->subject);
        h->from[sizeof h->from - 1] = h->to[sizeof h->to - 1] = h->subject[sizeof h->subject - 1] = 0;
    }
    give(0);
}

int bbs_get(uint16_t number, sbx_bbs_msg *out)
{
    int i;

    if (!L)
        return -1;
    take();
    i = bbs_box_find(&L->box, number);
    if (i >= 0)
        *out = L->box.msg[i];
    give(0);
    return i >= 0 ? 0 : -1;
}

int bbs_delete(uint16_t number)
{
    int r;

    if (!L)
        return -1;
    take();
    r = bbs_box_remove(&L->box, bbs_box_find(&L->box, number));
    give(!r);
    return r;
}

int bbs_mark_read(uint16_t number)
{
    int r;

    if (!L)
        return -1;
    take();
    r = bbs_box_set_read(&L->box, bbs_box_find(&L->box, number));
    give(!r);
    return r;
}

/* ------------------------------------------------------------ the card */

/* The remote task's, as the card's owner (main.c card_poll, every tick):
 * once, the files read into the mailbox; then what changed in it written
 * (a file a message) or deleted, one a turn. The lock is held only to
 * move a message in or out of the mailbox, never across the card's work.
 * A write that fails is tried again RETRY_MS later; a deletion that fails
 * is said in the log and left (the file comes back at the next start). */
#define RETRY_MS 5000

static void put_loaded(const sbx_bbs_msg *m, void *ctx)
{
    (void)ctx;
    take();
    bbs_box_put(&L->box, m);
    give(1);
}

static void card_load(void)
{
    int bad = 0, r = ic705_dir ? bbs_card_load(ic705_dir, (uint8_t *)L->file, &L->msg, put_loaded, 0, &bad)
                               : E_NOCARD;

    take();
    L->card = r == E_NOCARD ? BBS_CARD_NONE : r < 0 ? BBS_CARD_ERR : BBS_CARD_OK;
    L->card_err = (int16_t)(r < 0 && r != E_NOCARD ? r : 0);
    L->bad_files = (uint16_t)bad;
    L->box.ready = 1;                   /* adding allowed: to RAM only without a card */
    give(1);
    {                                   /* AUTO's limits (pkt_cfg.h): the file, else the defaults */
        struct pkt_cfg c;
        int n = ic705_dir ? bbs_card_cfg_read(ic705_dir, (uint8_t *)L->file, sizeof L->file) : E_NOCARD;

        if (n > 0 && pkt_cfg_decode((const uint8_t *)L->file, n, &c))
            LOGW("%s: not this version or damaged: AUTO's default limits", PKT_CFG_FILE);
        else if (n <= 0)
            pkt_cfg_defaults(&c);
        pkt_link_cfg_loaded(&c);
    }
    {
        char where[24];

        sdp_path(SDP_BBS, SDP_AT_WRITE, where, sizeof where);
        if (r < 0)
            LOGW("%s: %s: the mail is kept in RAM only", where, error_name(r));
        else
            LOGI("%s: %d messages read, %d files skipped, %u not kept", where, r, bad,
                 (unsigned)L->box.dropped);
    }
}

void bbs_card_poll(void)
{
    uint16_t number;
    int r, got;

    if (!L)
        return;                         /* the page never opened: the card is not touched */
    if (L->card == BBS_CARD_WAIT) {
        card_load();
        return;
    }
    if (job.st == 1) {                  /* a caller's: a game, a file (no card: said so) */
        job_do();
        return;
    }
    if (L->card != BBS_CARD_OK || !ic705_dir || (L->retry_at && (int32_t)(xTaskGetTickCount() - L->retry_at) < 0))
        return;
    L->retry_at = 0;
    {                                   /* AUTO's limits changed: kept */
        struct pkt_cfg c;
        uint8_t b[PKT_CFG_BYTES];

        if (pkt_link_cfg_dirty(&c)) {
            pkt_cfg_encode(&c, b);
            if ((r = bbs_card_cfg_write(ic705_dir, b, PKT_CFG_BYTES, (uint8_t *)L->file)))
                LOGW("%s: not written: %s (in force until a restart)", PKT_CFG_FILE, error_name(r));
            return;
        }
    }
    take();
    got = bbs_box_take_write(&L->box, &L->msg);
    give(0);
    if (got) {
        if ((r = bbs_card_write(ic705_dir, &L->msg, (uint8_t *)L->file))) {
            LOGW("message %u: %s; again in %d s", (unsigned)L->msg.number, error_name(r), RETRY_MS / 1000);
            take();
            bbs_box_retry(&L->box, L->msg.number);
            L->card_err = (int16_t)r;
            give(1);
            L->retry_at = (xTaskGetTickCount() + pdMS_TO_TICKS(RETRY_MS)) | 1;
        }
        return;
    }
    take();
    got = bbs_box_take_delete(&L->box, &number);
    give(0);
    if (got && (r = bbs_card_delete(ic705_dir, number))) {
        LOGW("message %u: not deleted: %s", (unsigned)number, error_name(r));
        take();
        L->card_err = (int16_t)r;
        give(1);
    }
}
