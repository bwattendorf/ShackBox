/* MENU > DIGITAL > APPS: the card's side and the way back; see apps.h */
#include "FreeRTOS.h"
#include "task.h"
#include "app_tiles.h"
#include "apps.h"
#include "board.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "radio.h"
#include "remote.h"
#include "remote_task.h"
#include "sd_paths.h"
#include "tx_enable.h"

#undef LOG_TAG
#define LOG_TAG "apps"

#define HEAD 512

/* shared: under a critical section */
static struct {
    int state;                          /* APPS_* */
    int scan;                           /* asked */
    int n;
    struct apps_entry list[APPS_MAX];
    char go[APP_FILE_MAX + 1];          /* START asked for this file */
    uint32_t hz;
    int mode, page;
    uint32_t utc, utc_ms;               /* START's time (0 not known), and when it was asked, task ms */
    struct launch_in in;                /* what to tell the app */
    const char *note;                   /* START's refusal, for the gui */
} s;

static struct handover back;
static int back_ok;
static struct launch_out back_out;      /* what the app handed back */
static int log_at, log_tries;           /* its log records written so far; the card failed so often */
static uint8_t part[APPS_PART];         /* the remote task's: the CRC read */

void apps_back_take(void)
{
    uint32_t seq;
    int r;

    memset(&back_out, 0, sizeof back_out);
    log_at = log_tries = 0;
    back_ok = handover_take(HANDOVER, &back);
    launch_clear(LAUNCH_IN(LAUNCH_BLOCK));
    seq = back_ok ? handover_seq(&back) : 0;
    r = seq ? launch_out_get(LAUNCH_OUT(LAUNCH_BLOCK), seq, &back_out) : LAUNCH_NONE;
    if (!back_out.n_log)
        launch_clear(LAUNCH_OUT(LAUNCH_BLOCK));     /* else kept until they are on the card */
    if (!back_ok)
        return;
    if (back_out.has_tuned && radio_can_tune(back_out.tuned.hz) &&
        (!back_out.tuned.mode || radio_mode_ok(back_out.tuned.mode - 1, back_out.tuned.hz))) {
        back.hz = back_out.tuned.hz;
        if (back_out.tuned.mode)
            back.mode = back_out.tuned.mode;
    }
    LOGI("back from %s: %lu Hz, mode %d, page %d; its block: %s, %u log records", back.app, (unsigned long)back.hz,
         back.mode - 1, back.page, launch_why(r), back_out.n_log);
}

const char *apps_back_msg(void)
{
    static char msg[LAUNCH_MSG_MAX + 1];

    memcpy(msg, back_out.msg, sizeof msg);
    back_out.msg[0] = 0;
    return msg;
}

int apps_back(struct handover *h)
{
    if (back_ok && h)
        *h = back;
    return back_ok;
}

void apps_scan(void)
{
    taskENTER_CRITICAL();
    s.scan = 1;
    if (s.state != APPS_STARTING)
        s.state = APPS_SCANNING;
    taskEXIT_CRITICAL();
}

int apps_state(void)
{
    return s.state;
}

int apps_icon(const char *file)
{
    static const struct { const char *file; int icon; } known[] = {
        { SDP_APP_XARA, APPS_ICON_XARA }, { SDP_APP_HAMCLOCK, APPS_ICON_HAMCLOCK }, { SDP_APP_FREEDV, APPS_ICON_FREEDV },
        { SDP_APP_JS8, APPS_ICON_JS8 }, { SDP_APP_CWSKIM, APPS_ICON_CWSKIM }, { SDP_APP_WEFAX, APPS_ICON_WEFAX },
        { SDP_APP_JT9, APPS_ICON_JT9 },
    };

    for (unsigned i = 0; file && i < sizeof known / sizeof known[0]; i++)
        if (!strcmp(file, known[i].file))
            return known[i].icon;
    return APPS_ICON_APP;
}

int apps_list(struct apps_entry *out, int max)
{
    int n;

    taskENTER_CRITICAL();
    n = s.n < max ? s.n : max;
    for (int i = 0; i < n; i++)
        out[i] = s.list[i];
    taskEXIT_CRITICAL();
    return n;
}

int apps_start(const char *file, uint32_t hz, int mode, int page, uint32_t utc)
{
    return apps_start_with(file, hz, mode, page, utc, 0);
}

int apps_start_with(const char *file, uint32_t hz, int mode, int page, uint32_t utc, const struct launch_in *in)
{
    int r = -1;

    if (!app_image_name_ok(file))
        return -1;
    taskENTER_CRITICAL();
    if (s.state != APPS_STARTING && !s.go[0]) {
        memcpy(s.go, file, strlen(file) + 1);
        s.hz = hz;
        s.mode = mode;
        s.page = page;
        s.utc = utc;
        s.utc_ms = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
        if (in)
            s.in = *in;
        else
            launch_in_init(&s.in);
        s.state = APPS_STARTING;
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

const char *apps_note(void)
{
    const char *n;

    taskENTER_CRITICAL();
    n = s.note;
    s.note = 0;
    taskEXIT_CRITICAL();
    return n ? n : "";
}

/* ------------------------------------------------------- the remote task */

const char *apps_check(uint32_t dir, const char *file, uint32_t size, struct apps_entry *e)
{
    struct app_info info;
    struct fat_reader rd;
    uint32_t cl, sz, crc = 0, at;
    const char *why;

    memset(e, 0, sizeof *e);
    memcpy(e->file, file, strlen(file) < APP_FILE_MAX ? strlen(file) + 1 : APP_FILE_MAX);
    e->size = size;
    if (!app_image_name_ok(file))
        return e->why = "not an app's file name";
    if (fat_find_in(dir, file, 0, &cl, &sz) || sz != size)
        return e->why = "cannot be read";
    if (size < HEAD)
        return e->why = "too short";
    fat_reader_open(&rd, cl, sz);
    if (fat_read_at(&rd, 0, part, HEAD))
        return e->why = "cannot be read";
    if ((why = app_image_check(part, size, APP_MAX, &info)))
        return e->why = why;
    for (at = HEAD; at < HEAD + info.size; at += APPS_PART) {
        uint32_t n = HEAD + info.size - at < APPS_PART ? HEAD + info.size - at : APPS_PART;

        if (fat_read_at(&rd, at, part, n))
            return e->why = "cannot be read";
        crc = crc32_more(crc, part, n);
    }
    if (crc != info.image_crc)
        return e->why = "damaged: its checksum does not match";
    memcpy(e->name, info.name, sizeof e->name);
    memcpy(e->version, info.version, sizeof e->version);
    e->flags = info.flags;
    return 0;
}

struct scan_ctx {
    int n;
    char names[APPS_MAX][APP_FILE_MAX + 1];
    uint32_t sizes[APPS_MAX];
};

static int is_bin(const char *name)
{
    int n = (int)strlen(name);

    return n > 4 && n <= APP_FILE_MAX && !strcmp(name + n - 4, ".BIN");
}

static void each(const char *name, uint32_t size, int is_dir, void *ctx)
{
    struct scan_ctx *c = ctx;

    if (is_dir || !is_bin(name) || c->n >= APPS_MAX || app_tile_own(name))
        return;
    memcpy(c->names[c->n], name, strlen(name) + 1);
    c->sizes[c->n++] = size;
}

/* \IC-705\APPS: 0 and *@dir, else why not */
static const char *apps_dir(uint32_t *dir)
{
    uint32_t size;

    if (!ic705_dir && card_open())
        return "no card";
    if (fat_find_in(ic705_dir, SDP_APPS_DIR, 1, dir, &size))
        return "no " SDP_OLD_PATH "\\" SDP_APPS_DIR " folder";
    return 0;
}

static void scan(void)
{
    static struct scan_ctx c;
    static struct apps_entry list[APPS_MAX];
    uint32_t dir;
    int n = 0;

    memset(&c, 0, sizeof c);
    if (!apps_dir(&dir))
        fat_dir(dir, each, &c);
    for (int i = 0; i < c.n; i++) {
        apps_check(dir, c.names[i], c.sizes[i], &list[n]);
        n++;
    }
    taskENTER_CRITICAL();
    for (int i = 0; i < n; i++)
        s.list[i] = list[i];
    s.n = n;
    if (s.state == APPS_SCANNING)
        s.state = APPS_LISTED;
    taskEXIT_CRITICAL();
}

/* the launch block for this start (lib/launch.h), tied to the hand-over by
 * a number of its own; the OUT half as none, for the app's kit to begin */
static void launch_put(void)
{
    uint32_t seq = (uint32_t)xTaskGetTickCount() & 0xFFFFFF;

    seq += !seq;
    launch_clear(LAUNCH_OUT(LAUNCH_BLOCK));
    if (handover_set_seq(HANDOVER, seq))
        return;
    if (launch_in_put(LAUNCH_IN(LAUNCH_BLOCK), seq, &s.in))
        LOGW("not all of the app's arguments fitted");
}

static void go(void)
{
    static struct apps_entry e;
    char file[APP_FILE_MAX + 1];
    const char *why;
    uint32_t dir, cl, size;

    taskENTER_CRITICAL();
    memcpy(file, s.go, sizeof file);
    taskEXIT_CRITICAL();
    why = apps_dir(&dir);
    if (!why && fat_find_in(dir, file, 0, &cl, &size))
        why = "not on the card now";
    if (!why)
        why = apps_check(dir, file, size, &e);  /* again: the card may have changed */
    if (!why && fat_find_in(ic705_dir, SDP_BOOT, 0, &cl, &size))
        why = SDP_BOOT " is not on the card";   /* before anything is stopped */
    if (!why && handover_put(HANDOVER, s.hz, s.mode + 1, s.page, file,
                             s.utc ? s.utc + ((uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS) - s.utc_ms) / 1000
                                   : 0))
        why = "not an app's file name";
    if (!why) {
        handover_set_tx(HANDOVER, tx_enable_carry());  /* Transmit and TX on Test FPGA, RAM only (tx_enable.h) */
        launch_put();
    }
    if (!why) {
        LOGI("starting %s (%s %s)", file, e.name, e.version);
        remote_task_run_app(file);      /* gone, unless BOOT.BIN cannot be loaded */
        {
            struct handover gone;

            handover_take(HANDOVER, &gone);     /* stayed: the hand-over wiped, and the block */
            launch_clear(LAUNCH_IN(LAUNCH_BLOCK));
            launch_clear(LAUNCH_OUT(LAUNCH_BLOCK));
        }
        why = "BOOT.BIN could not be loaded";
    }
    LOGW("%s not started: %s", file, why);
    taskENTER_CRITICAL();
    s.note = why;
    s.go[0] = 0;
    s.state = APPS_LISTED;
    taskEXIT_CRITICAL();
}

/* one of the app's log records to the card a turn; the block wiped after
 * the last. A record not ADIF is left out; a card that fails LOG_TRIES
 * times ends it (they are lost: said in the log) */
#define LOG_TRIES 3
#define LOG_DATE  0x5B87                /* 2025-12-07, as the settings': the QSO's own date is in it */

static void log_poll(void)
{
    static const char head[] = "ShackBox: contacts logged by its card apps\n<ADIF_VER:5>3.1.4<EOH>\n";
    char t[LAUNCH_LOG_MAX + 2];
    uint32_t dir, cl, size;
    int n, r;

    if (log_at >= back_out.n_log)
        return;
    n = launch_out_log(LAUNCH_OUT(LAUNCH_BLOCK), handover_seq(&back), log_at, t, sizeof t - 1);
    if (n < 0) {                        /* overwritten meanwhile (the console's load) */
        LOGW("the app's log records are gone: %d of %u written", log_at, back_out.n_log);
        back_out.n_log = 0;
    } else if (!launch_adif_ok(t, (unsigned)n)) {
        LOGW("log record %d from %s is not ADIF: left out", log_at + 1, back.app);
        log_at++;
    } else {
        t[n++] = '\n';
        r = !ic705_dir && card_open() ? card_result : sdp_write_dir(SDP_LOGS, LOG_DATE, 0, &dir);
        if (!r && fat_find_in(dir, APPLOG_FILE, 0, &cl, &size) == E_NOFILE)
            r = fat_done(fat_append(dir, APPLOG_FILE, (const uint8_t *)head, sizeof head - 1, LOG_DATE, 0));
        if (!r)
            r = fat_done(fat_append(dir, APPLOG_FILE, (const uint8_t *)t, (uint32_t)n, LOG_DATE, 0));
        if (!r) {
            log_at++;
            log_tries = 0;
        } else if (++log_tries >= LOG_TRIES) {
            LOGE("%d log records from %s not written: %s", back_out.n_log - log_at, back.app, error_name(r));
            back_out.n_log = 0;
        }
    }
    if (log_at >= back_out.n_log)
        launch_clear(LAUNCH_OUT(LAUNCH_BLOCK));
}

void apps_card_poll(void)
{
    int want_scan, want_go;

    if (remote_busy())
        return;
    log_poll();
    if (log_at < back_out.n_log)
        return;                         /* the last app's contacts first: a START wipes the block */
    taskENTER_CRITICAL();
    want_scan = s.scan;
    s.scan = 0;
    want_go = s.go[0] != 0;
    taskEXIT_CRITICAL();
    if (want_go)
        go();
    else if (want_scan)
        scan();
}
