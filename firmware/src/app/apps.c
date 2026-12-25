/* MENU > DIGITAL > APPS: the card's side and the way back; see apps.h */
#include "FreeRTOS.h"
#include "task.h"
#include "apps.h"
#include "cp_tune.h"
#include "board.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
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
    const char *note;                   /* START's refusal, for the gui */
} s;

static struct handover back;
static int back_ok;
static uint8_t part[APPS_PART];         /* the remote task's: the CRC read */

void apps_back_take(void)
{
    back_ok = handover_take(HANDOVER, &back);
    if (back_ok)
        LOGI("back from %s: %lu Hz, mode %d, page %d", back.app, (unsigned long)back.hz, back.mode - 1,
             back.page);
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
    e->knows = info.knows;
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

    if (is_dir || !is_bin(name) || c->n >= APPS_MAX)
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
    if (!why)
        cp_tune_close();                /* no pick or UNLOCK after what is saved and carried */
    if (!why && !cp_tune_saved())       /* the app reads the receive-only locks from the card */
        why = "the code plug's locks could not be saved";
    if (!why) {
        int carry = tx_enable_carry();  /* Transmit and TX on Test FPGA, RAM only (tx_enable.h) */

        if ((carry & TX_CARRY_CP) && !(e.knows & APP_K_CP) && (carry & TX_CARRY_ON)) {
            carry &= ~TX_CARRY_ON;      /* it would key on a receive-only channel */
            LOGW("%s does not know the code plug's receive-only channels: Transmit OFF in it", file);
        }
        handover_set_tx(HANDOVER, carry);
    }
    if (!why) {
        LOGI("starting %s (%s %s)", file, e.name, e.version);
        remote_task_run_app(file);      /* gone, unless BOOT.BIN cannot be loaded */
        {
            struct handover gone;

            handover_take(HANDOVER, &gone);     /* stayed: the hand-over wiped */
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

void apps_card_poll(void)
{
    int want_scan, want_go;

    if (remote_busy())
        return;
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
