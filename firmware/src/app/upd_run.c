/* The online update in the running radio: see upd_run.h */
#define LOG_TAG "update"
#include "FreeRTOS.h"
#include "task.h"
#include "batt_low.h"
#include "gps.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "page_mem.h"
#include "radio.h"
#include "remote_task.h"
#include "timeset.h"
#include "track_log.h"
#include "tx_guard.h"
#include "update.h"
#include "update_keys.h"
#include "upd_net.h"
#include "upd_run.h"
#include "watchdog.h"

#define STACK (24 * 1024 / 4)           /* words: tools/stack_depth.py checks it at the build */

static struct upd_run_status st;        /* the copy the page reads (taskENTER_CRITICAL) */
static volatile int asked_op, asked_consent;
static uint8_t *work;
static struct upd_net net;
static uint32_t trial_watch;            /* H1: ms when a core install's trial boot was kept (0 none) */

uint32_t upd_run_seq(void)
{
    return UPD_INSTALLED_SEQ;
}

int upd_run_channel(void)
{
    return UPD_CHANNEL;
}

int upd_run_keys(void)
{
    return UPD_NKEYS;
}

/* ------------------------------------------------------------ the radio */

static uint32_t ms_now(void)
{
    return xTaskGetTickCount() * portTICK_PERIOD_MS;
}

static void nap(void)
{
    vTaskDelay(1);                      /* the Wi-Fi task's turn */
}

/* the GPS's UTC as Unix seconds (the module's clock for TLS), 0 none */
static uint32_t utc_now(void)
{
    uint32_t at;
    int y, mo, d, hh, mm, ss;

    if (!timeset_ok(&gps, ms_now()))
        return 0;
    do {
        at = gps.rmc_ms;
        y = gps.year, mo = gps.month, d = gps.day;
        hh = gps.hh, mm = gps.mm, ss = gps.ss;
    } while (at != gps.rmc_ms);
    return track_unix(y, mo, d, hh, mm, ss);
}

static int battery_ok(void *ctx)
{
    (void)ctx;
    return radio_vd_mv >= BATT_CLEAR_MV;
}

/* keyed, or SET > Function > Transmit ON: the planner's "transmitting" */
static int transmitting(void *ctx)
{
    (void)ctx;
    return radio_tx.on || tx_guard_enabled();
}

static void restart(void *ctx)
{
    (void)ctx;
    LOGI("the card is changed: restarting");
    remote_task_restart();              /* the remote task does it once this job is over */
}

/* the file's bytes, the page's progress kept up as they come */
static int net_read(void *ctx, uint8_t *buf, uint32_t room)
{
    int k = upd_net_read(ctx, buf, room);
    uint32_t done, total;

    upd_progress(&done, &total);
    taskENTER_CRITICAL();
    st.done = done + (k > 0 ? (uint32_t)k : 0);
    st.total = total;
    taskEXIT_CRITICAL();
    return k;
}

static const struct upd_io net_io = {
    .ctx = &net,
    .fetch_manifest = upd_net_manifest,
    .file_open = upd_net_open,
    .file_read = net_read,
    .file_close = upd_net_close,
    .battery_ok = battery_ok,
    .transmitting = transmitting,
    .restart = restart,
};

/* ------------------------------------------------------- the work memory */

static int open_work(void)
{
    uint32_t n = 3 * UPD_MANIFEST_MAX + 64 * 1024u, need = upd_sweep_need();
    int r;

    if (work)
        return 0;
    if (UPD_NKEYS < 1)
        return UPD_E_ARG;               /* no release key built in: nothing would be accepted */
    if (need > n)
        n = need;
    if (n > 320 * 1024u)
        n = 320 * 1024u;                /* a card of very many clusters: no sweep, a disk check */
    n = ((n + 3) & ~3u) + upd_plan_size();
    if (!(work = page_mem_take(n, "update")))
        return UPD_E_NOMEM;
    upd_net_init(&net, UPD_CHANNEL, utc_now(), ms_now, nap);
    if ((r = upd_init(&net_io, upd_keys, UPD_NKEYS, UPD_INSTALLED_SEQ, UPD_CHANNEL, UPD_MODEL, work, n))) {
        upd_end();
        vPortFree(work);
        work = 0;
        return r;
    }
    return 0;
}

/* the memory back, unless an offer or a download is held for the next touch */
static void close_work(int keep)
{
    if (work && !keep) {
        upd_end();                      /* the planner marked unused before its memory goes */
        vPortFree(work);
        work = 0;
    }
}

/* ------------------------------------------------------------ the task */

static struct {
    volatile int busy;
    int op, consent, result;
} job;

static void net_task(void *arg)
{
    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the library is built hard-float (VFP, NEON) */
    net.utc = utc_now();
    switch (job.op) {
    case UPR_CHECK:
        job.result = upd_check(net.utc);
        break;
    case UPR_GET:
        job.result = upd_get(job.consent);
        break;
    case UPR_INSTALL:
        job.result = upd_install(job.consent);
        break;
    case UPR_ROLLBACK:
        job.result = upd_rollback();
        break;
    case UPR_TRIAL:
        job.result = upd_trial_boot(UPD_TRIAL_BOOTS);
        break;
    case UPR_CONFIRM:
        job.result = upd_confirm();
        break;
    default:
        job.result = upd_recover();
        break;
    }
    job.busy = 0;
    vTaskDelete(0);                     /* the stack back to the heap */
}

/* @op in the update's task while this one (the remote task) waits */
static int run_job(int op, int consent)
{
    TaskHandle_t t;

    job.op = op;
    job.consent = consent;
    job.result = UPD_E_ARG;
    job.busy = 1;
    if (!heap_room(HEAP_TASK(STACK)) || xTaskCreate(net_task, "updnet", STACK, 0, tskIDLE_PRIORITY + 1, &t) != pdPASS) {
        job.busy = 0;
        return UPD_E_NOMEM;
    }
    while (job.busy) {
        watchdog_feed();                /* this task is alive: it waits for the card's one user */
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return job.result;
}

/* the status the page reads, from the module (this task's) */
static void publish(void)
{
    struct upd_run_status s = st;
    uint32_t done, total;

    s.state = upd_state();
    s.reason = upd_reason();
    s.card_err = upd_card_error();
    s.net_err = net.err;
    s.http = net.http;
    s.offered = upd_offer(&s.info) == 0;
    s.downloaded = upd_downloaded();
    if (upd_notes(s.notes, sizeof s.notes) < 0)
        s.notes[0] = 0;
    upd_progress(&done, &total);
    if (total) {
        s.done = done;
        s.total = total;
    }
    taskENTER_CRITICAL();
    st = s;
    taskEXIT_CRITICAL();
}

/* ------------------------------------------------------------------ API */

int upd_run_ask(int op, int consent)
{
    int ok;

    if (op < UPR_CHECK || op > UPR_ROLLBACK)
        return -1;
    taskENTER_CRITICAL();
    ok = !st.busy;
    if (ok) {
        st.busy = 1;
        asked_consent = consent;
        asked_op = op;
    }
    taskEXIT_CRITICAL();
    return ok ? 0 : -1;
}

void upd_run_status(struct upd_run_status *out)
{
    taskENTER_CRITICAL();
    *out = st;
    taskEXIT_CRITICAL();
}

void upd_run_poll(void)
{
    int op, consent, r, keep, st_now;

    taskENTER_CRITICAL();
    op = asked_op;
    consent = asked_consent;
    asked_op = UPR_NONE;
    taskEXIT_CRITICAL();
    if (op == UPR_NONE)
        return;
    taskENTER_CRITICAL();
    st.op = op;
    st.result = 0;
    st.done = st.total = 0;
    taskEXIT_CRITICAL();
    if ((r = open_work()) == 0) {
        r = run_job(op, consent);
        publish();
    } else {
        net.err = 0;
    }
    /* kept for the next touch: an offer (to download; refused at the touch,
       Transmit ON ...: still offered), a failed download (RETRY), a
       download to install */
    st_now = work ? upd_state() : 0;
    keep = st_now == 1 || st_now == 3 || (work && upd_downloaded());
    LOGI("%s: %d (net %d http %d, card %d, reason %d)",
         op == UPR_CHECK ? "check" : op == UPR_GET ? "download" : op == UPR_INSTALL ? "install" : "go back", r,
         net.err, net.http, upd_card_error(), upd_reason());
    close_work(keep);
    taskENTER_CRITICAL();
    st.result = r;
    if (!keep)
        st.offered = st.downloaded = 0;
    st.busy = 0;
    taskEXIT_CRITICAL();
}

void upd_run_start(void)
{
    int r = 0, need_rec = upd_recovery_needed(), trial = 0;

    if (!need_rec)
        trial = upd_trial_needed();     /* H1: a committed core install awaiting its first good boot */
    if (!need_rec && !trial)
        return;                         /* nothing to mend, nothing on trial */
    if (need_rec)
        LOGW("an update was cut off: mending the card");
    if ((r = open_work()) == 0) {
        r = run_job(need_rec ? UPR_RECOVER : UPR_TRIAL, 0);
        close_work(0);
    }
    /* trial kept (r == 0, no revert): watch for a good boot to confirm it */
    if (trial && r == 0) {
        trial_watch = ms_now();
        if (!trial_watch)
            trial_watch = 1;
    }
    taskENTER_CRITICAL();
    st.mended = need_rec && r == 1;
    st.start_err = r < 0 ? r : 0;
    taskEXIT_CRITICAL();
    if (r < 0)
        LOGE("%s could not be done (%d): tried again at the next start",
             need_rec ? "the cut update" : "the trial revert", r);
}

void upd_run_confirm_tick(void)
{
    int taken;

    if (!trial_watch)
        return;                         /* nothing on trial this boot */
    if (ms_now() - trial_watch < UPD_CONFIRM_MS)
        return;                         /* not up long enough yet */
    taskENTER_CRITICAL();
    taken = !st.busy;
    if (taken)
        st.busy = 1;                    /* don't clash with a user job */
    taskEXIT_CRITICAL();
    if (!taken)
        return;                         /* try again next turn */
    if (open_work() == 0) {
        run_job(UPR_CONFIRM, 0);
        close_work(0);
    }
    trial_watch = 0;                    /* once only */
    taskENTER_CRITICAL();
    st.busy = 0;
    taskEXIT_CRITICAL();
}
