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
#include "remote.h"
#include "remote_task.h"
#include "settings.h"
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
static int plain;                       /* no packed files any more until the next start */
static uint32_t trial_watch;            /* H1: ms when a core install's trial boot was kept (0 none) */
static uint32_t proof_at;               /* ... when the tasks' turns were noted (0 not yet) */
static uint32_t proof[UPD_ALIVE_N];
static volatile uint32_t turns[UPD_ALIVE_N];
static int trial_counted;               /* this start is on the card as one that has not ended well */
static int restarting;                  /* asked for by the job just run */
#define UPD_E_KEYED (-7)                /* transmitting: the planner's own number (docs/UPDATE_MANIFEST.md) */

uint32_t upd_run_seq(void)
{
    return UPD_INSTALLED_SEQ;
}

int upd_run_channel(void)
{
    return UPD_CHANNEL;
}

int upd_run_beta(void)
{
    uint8_t on = 0;

    SETTINGS_FIELD(upd_beta, &on);
    return on == 1;
}

static int folder_now(void)
{
    return upd_run_beta() ? UPD_NET_TEST : UPD_CHANNEL;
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

static struct {
    volatile int busy;
    int op, consent, result;
} job;
static volatile int switching_off;

/* DOWNLOAD runs in the background: the update's task has the card only
 * while the remote task waits in upd_run_poll. It lends the card back
 * while it waits for the network (net_open, net_read) and between the
 * parts of a file taken from the card (took), and takes it again before it
 * goes on, so the card still has one user at a time, and the other card
 * jobs, USB and the web go on meanwhile. The other jobs keep it all along. */
enum { CARD_OURS, CARD_LENT, CARD_WANTED };
static volatile int card_turn;
static int in_back;                     /* the remote task's: a DOWNLOAD under way */
static uint32_t lent_opens;             /* card_opens when lent */

static void lend(void)
{
    if (job.op != UPR_GET)
        return;
    lent_opens = card_opens;
    card_turn = CARD_LENT;
}

/* 0, or -1 the card was opened again meanwhile: maybe another card, so
 * nothing more of this download may touch it (upd_card_gone) */
static int take(void)
{
    if (job.op != UPR_GET)
        return 0;
    card_turn = CARD_WANTED;
    while (card_turn != CARD_OURS)
        vTaskDelay(1);
    if (card_opens == lent_opens)
        return 0;
    upd_card_gone();
    return -1;
}

static int battery_ok(void *ctx)
{
    (void)ctx;
    /* the start's own rollback comes before the first reading (-1): it is
       as safe against a power cut as the recovery, which asks no battery */
    if (job.op == UPR_TRIAL && radio_vd_mv < 0)
        return 1;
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
    restarting = 1;
    if (switching_off)                  /* POWER is held: off, not on again */
        return;
    LOGI("the card is changed: restarting");
    remote_task_restart();              /* the remote task does it once this job is over */
}

static void progress(uint32_t more)
{
    uint32_t done, total;

    upd_progress(&done, &total);
    taskENTER_CRITICAL();
    st.done = done + more;
    st.total = total;
    taskEXIT_CRITICAL();
}

static int net_open(void *ctx, uint32_t index, const char *path, uint32_t size)
{
    int r;

    lend();
    r = upd_net_open(ctx, index, path, size);
    return take() ? -1 : r;
}

/* the file's bytes, the page's progress kept up as they come: as many as
 * fit, so that the card is asked back once a part, not once a packet. A
 * failure with bytes before it is told at the next call (upd_net_read says
 * it again); Transmit ON, a low battery or POWER held end the wait. */
static int net_read(void *ctx, uint8_t *buf, uint32_t room)
{
    uint32_t n = 0;
    int k = 0;

    lend();
    while (n < room && (k = upd_net_read(ctx, buf + n, room - n)) > 0) {
        n += (uint32_t)k;
        progress(n);
        if (job.op != UPR_GET || switching_off || transmitting(0) || !battery_ok(0))
            break;
    }
    if (take() || (switching_off && job.op == UPR_GET))
        return -1;
    return n ? (int)n : k;
}

/* an unchanged file's, from the card */
static void took(void *ctx, uint32_t n)
{
    (void)ctx;
    progress(n);
    lend();
    take();                             /* -1: update.c asks upd_card_gone's flag */
}

static const struct upd_io net_io = {
    .copied = took,
    .ctx = &net,
    .fetch_manifest = upd_net_manifest,
    .file_open = net_open,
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
    if (upd_in_use())
        return UPD_E_STATE;             /* the console's "update" has a release open */
    if (need > n)
        n = need;
    if (n > 320 * 1024u)
        n = 320 * 1024u;                /* a card of very many clusters: no sweep, a disk check */
    n = ((n + 3) & ~3u) + upd_plan_size();
    if (!(work = page_mem_take(n, "update")))
        return UPD_E_NOMEM;
    upd_net_init(&net, folder_now(), utc_now(), ms_now, nap);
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

static void net_task(void *arg)
{
    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the library is built hard-float (VFP, NEON) */
    net.utc = utc_now();
    switch (job.op) {
    case UPR_CHECK:
        net.channel = folder_now();     /* an offer held keeps the folder it came from */
        job.result = upd_check(net.utc);
        break;
    case UPR_GET:
        net.no_packed = plain;
        job.result = upd_get(job.consent);
        /* packed files that do not unpack, or to other bytes than the signed
         * manifest's: the next DOWNLOAD asks for the plain ones */
        if (job.result < 0 && net.packed_seen && (net.err == UPN_BAD_ANSWER || upd_reason() == 1))
            plain = 1;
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
    default:
        job.result = upd_recover();
        break;
    }
    job.busy = 0;
    vTaskDelete(0);                     /* the stack back to the heap */
}

/* @op started in the update's task, which has the card: 0, or why not */
static int begin_job(int op, int consent)
{
    TaskHandle_t t;

    job.op = op;
    job.consent = consent;
    job.result = UPD_E_ARG;
    job.busy = 1;
    card_turn = CARD_OURS;
    restarting = 0;                     /* an earlier job's, if the restart could not be done */
    upd_set_working(1);
    if (op != UPR_CHECK) {              /* it changes the card, and may restart: no RF meanwhile */
        tx_guard_card_work(1);
        vTaskDelay(pdMS_TO_TICKS(20));  /* a key-up granted just before it is seen now */
        if (radio_tx.on || tx_guard_keyed_now()) {
            tx_guard_card_work(0);
            job.busy = 0;
            upd_set_working(0);
            return UPD_E_KEYED;
        }
    }
    if (!heap_room(HEAP_TASK(STACK)) || xTaskCreate(net_task, "updnet", STACK, 0, tskIDLE_PRIORITY + 1, &t) != pdPASS) {
        job.busy = 0;
        upd_set_working(0);
        tx_guard_card_work(0);
        return UPD_E_NOMEM;
    }
    return 0;
}

/* the update's task has the card: wait until it lends it or is done */
static void its_turn(void)
{
    while (job.busy && card_turn == CARD_OURS) {
        watchdog_feed();                /* this task is alive: it waits for the card's one user */
        vTaskDelay(1);
    }
}

static int end_job(void)
{
    upd_set_working(0);
    if (!restarting)                    /* else no RF until the restart */
        tx_guard_card_work(0);
    return job.result;
}

/* @op in the update's task while this one (the remote task) waits: the
 * start's jobs, CHECK, INSTALL and GO BACK, which never lend the card */
static int run_job(int op, int consent)
{
    int r = begin_job(op, consent);

    if (r)
        return r;
    while (job.busy)
        its_turn();
    return end_job();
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
    s.net_code = net.code;
    s.net_addr = net.addr;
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

/* a job over: what the page reads, and the memory back or kept */
static void finish(int op, int r)
{
    int st_now, keep;

    /* kept for the next touch: an offer (to download; refused at the touch,
       Transmit ON ...: still offered), a failed download (RETRY), a
       download to install */
    st_now = work ? upd_state() : 0;
    keep = st_now == 1 || st_now == 3 || (work && upd_downloaded());
    LOGI("%s: %d (net %d http %d code %d, card %d, reason %d)",
         op == UPR_CHECK ? "check" : op == UPR_GET ? "download" : op == UPR_INSTALL ? "install" : "go back", r,
         net.err, net.http, net.code, upd_card_error(), upd_reason());
    close_work(keep);
    taskENTER_CRITICAL();
    st.result = r;
    if (!keep)
        st.offered = st.downloaded = 0;
    st.busy = 0;
    st.ended++;
    taskEXIT_CRITICAL();
}

void upd_run_poll(void)
{
    int op, consent, r;

    if (in_back) {                      /* a DOWNLOAD under way: the card, if it wants it */
        if (card_turn == CARD_WANTED)
            card_turn = CARD_OURS;
        its_turn();
        if (job.busy)
            return;
        in_back = 0;
        r = end_job();
        publish();
        finish(UPR_GET, r);
        return;
    }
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
    if ((r = open_work())) {
        net.err = 0;
    } else if (op == UPR_GET) {
        if (!(r = begin_job(op, consent))) {
            in_back = 1;
            its_turn();                 /* it has the card from its start: not back before it lends it */
            return;                     /* its end, if already: at the next poll */
        }
        publish();
    } else {
        r = run_job(op, consent);
        publish();
    }
    finish(op, r);
}

/* one of the start's jobs, with the work memory only for it */
static int start_job(int op, int *by_hand)
{
    int r = open_work();

    if (r)
        return r;
    r = run_job(op, 0);
    *by_hand = upd_reason() == 9;       /* the owner's own files are there: left */
    close_work(0);
    return r;
}

int upd_run_start(void)
{
    int r = 0, by_hand = 0, mended = 0, start_err = 0, trial_err = 0, unread = 0, mixed;

    restarting = trial_counted = 0;
    trial_watch = proof_at = 0;
    if ((r = upd_recovery_needed()) < 0) {      /* the card did not say if there is one */
        start_err = r;
        unread = 1;
        LOGE("the card could not be read (%d): not known if an update was cut off", r);
    } else if (r) {
        LOGW("an update was cut off: mending the card");
        r = start_job(UPR_RECOVER, &by_hand);
        mended = r == 1 && !by_hand;
        if (r < 0) {
            start_err = r;
            LOGE("the cut update could not be done (%d): tried again at the next start", r);
        }
    }
    /* H1: a committed core install that has not proved itself yet */
    if (!start_err && !restarting && (r = upd_trial_needed()) < 0) {
        start_err = r;
        unread = 1;
        LOGE("the card did not say if a new version is on trial (%d)", r);
    } else if (!start_err && !restarting && r) {
        r = start_job(UPR_TRIAL, &by_hand);
        if (r < 0) {
            trial_err = r;
            LOGE("the trial of the new version: %d; tried again at the next start", r);
        }
        if (!restarting && upd_trial_needed()) {
            trial_counted = 1;          /* a normal end takes the count back, also after a failure */
            trial_watch = ms_now();     /* and running well confirms it */
            if (!trial_watch)
                trial_watch = 1;
        }
    }
    if (restarting)                     /* the figure is gone with the restart (docs/cloud/update-radio.md) */
        LOGI("the remote task's stack: %lu bytes never used",
             (unsigned long)(uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t)));
    mixed = upd_mixed();
    taskENTER_CRITICAL();
    st.mended = mended;
    st.start_err = start_err;
    st.trial_err = trial_err;
    st.unread = unread;
    st.mixed = mixed;
    taskEXIT_CRITICAL();
    return restarting;
}

void upd_run_alive(int who)
{
    turns[who]++;
}

int upd_run_off_wait(unsigned ms)
{
    switching_off = 1;
    while (upd_working() && ms) {
        unsigned n = ms < 10 ? ms : 10;

        vTaskDelay(pdMS_TO_TICKS(n));
        ms -= n;
    }
    return !upd_working();
}

void upd_run_leaving(void)
{
    if (!trial_counted)
        return;
    trial_counted = 0;
    upd_trial_clean_end();
}

void upd_run_confirm_tick(void)
{
    uint32_t now;

    if (!trial_watch || in_back)
        return;                         /* nothing on trial this boot; or a download under way: after it */
    if (upd_card_changed()) {           /* another version is on the card, waiting for the restart: */
        trial_watch = 0;                /* the trial there is its own, and not proved by this one */
        return;
    }
    now = ms_now();
    if (now - trial_watch < UPD_CONFIRM_MS)
        return;                         /* not up long enough yet */
    if (!proof_at) {
        for (int i = 0; i < UPD_ALIVE_N; i++)
            proof[i] = turns[i];
        proof_at = now ? now : 1;
        return;
    }
    if (now - proof_at < UPD_PROOF_MS)
        return;
    proof_at = 0;                       /* from here on the next turn looks afresh */
    for (int i = 0; i < UPD_ALIVE_N; i++)
        if (turns[i] == proof[i])
            return;                     /* the screen or the radio stands still: not proved, still on trial */
    /* two small files: no work memory, and an offer or a download the page
       holds stays as it is */
    if (upd_confirm()) {
        LOGW("the new version runs well, but the card did not take it: again soon");
        trial_watch = now - UPD_CONFIRM_MS + UPD_RETRY_MS;
        if (!trial_watch)
            trial_watch = 1;
        return;
    }
    trial_watch = 0;
    trial_counted = 0;                  /* the count went too */
}
