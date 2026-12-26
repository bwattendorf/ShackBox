/* The console's "update" (app/update.h), for testing the online update on
 * the radio before the Wi-Fi transport and the SET page exist: a release
 * copied to the card under \SHACKBOX\UPDATE\IN (its MANIFEST.TXT, each
 * file under its card path: IN\IC-705\APP.BIN ...) stands in for the
 * server. Not wired into start-up, menus or the Wi-Fi task; the trusted
 * release keys come from update_keys.h (none built in yet: then nothing
 * is accepted). The command runs in the remote task, which owns the card;
 * the work itself runs in a task of its own ("upd", STACK below: the
 * library's signature check alone needs ~18 KB of stack on the ARM,
 * more than the remote task has) while the remote task waits for it, so
 * the card is still used by one task at a time. */
#include "FreeRTOS.h"
#include "task.h"
#include "heap_room.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "page_mem.h"
#include "radio.h"
#include "tx_guard.h"
#include "batt_low.h"
#include "remote.h"
#include "sd_paths.h"
#include "update.h"
#include "update_cmd.h"
#include "update_keys.h"
#include "watchdog.h"

/* ------------------------------------------- the card as the transport */

static struct {
    struct fat_reader rd;
    uint32_t off;
} in;

/* \SHACKBOX\UPDATE\IN\@path (up to 5 folders): its first cluster and size */
static int in_find(const char *path, uint32_t *cluster, uint32_t *size)
{
    char p[96], part[13];
    uint32_t dir = 0, c, s;
    int n = 0, r;

    format(p, sizeof p, "%s/%s/%s/%s", SDP_NEW_HOME, SDP_D_UPDATE, SDP_D_UPD_IN, path);
    for (const char *q = p;; q++) {
        if (*q == '/' || !*q) {
            if (!n || n > 12)
                return E_NOFILE;
            part[n] = 0;
            if (!*q)
                break;
            if ((r = fat_find_in(dir, part, 1, &c, &s)))
                return r;
            dir = c;
            n = 0;
            continue;
        }
        if (n >= 12)
            return E_NOFILE;
        part[n++] = *q;
    }
    return fat_find_in(dir, part, 0, cluster, size);
}

static int in_manifest(void *ctx, uint8_t *buf, uint32_t room, uint32_t *len)
{
    uint32_t c, size;

    (void)ctx;
    if (in_find(SDP_UPD_IN_MF, &c, &size) || !size || size > room || fat_load(c, size, buf, room))
        return -1;
    *len = size;
    return 0;
}

static int in_open(void *ctx, uint32_t index, const char *card_path, uint32_t size)
{
    uint32_t c, s;

    (void)ctx, (void)index, (void)size;
    if (in_find(card_path, &c, &s))
        return -1;
    fat_reader_open(&in.rd, c, s);
    in.off = 0;
    return 0;
}

/* whole sectors (all but the last part), as fat_read_at gives them */
static int in_read(void *ctx, uint8_t *buf, uint32_t room)
{
    uint32_t n = in.rd.size - in.off;

    (void)ctx;
    room &= ~511u;
    if (!n)
        return 0;
    if (!room)
        return -1;
    if (n > room)
        n = room;
    if (fat_read_at(&in.rd, in.off, buf, n))
        return -1;
    in.off += n;
    return (int)n;
}

static int in_battery_ok(void *ctx)
{
    (void)ctx;
    return radio_vd_mv >= BATT_CLEAR_MV;
}

static int in_transmitting(void *ctx)
{
    (void)ctx;
    return radio_tx.on;
}

static void in_restart(void *ctx)
{
    (void)ctx;
    say("update: the card is changed; restart the radio (console \"restart\")\n");
}

static const struct upd_io card_io = {
    .fetch_manifest = in_manifest,
    .file_open = in_open,
    .file_read = in_read,
    .battery_ok = in_battery_ok,
    .transmitting = in_transmitting,
    .restart = in_restart,
};

/* ------------------------------------------------------------ the command */

static uint8_t *work;

/* the work memory (update.h: the library's planner, then the manifests and
 * buffer) from the heap while an update is open; refused, nothing is
 * taken, made or read */
static int open_work(void)
{
    uint32_t n = 3 * UPD_MANIFEST_MAX + 64 * 1024u, need = upd_sweep_need();
    int r;

    if (work)
        return 0;
    if (UPD_NKEYS < 1) {
        fail("no release key is built in (app/update_keys.h): nothing would be accepted\n");
        return -1;
    }
    if (upd_in_use()) {
        fail("SET > Online Update has a release open: install it there, or restart the radio\n");
        return -1;
    }
    if (need > n)
        n = need;
    if (n > 320 * 1024u)
        n = 320 * 1024u;                /* a card of very many clusters: no sweep, a disk check */
    n = ((n + 3) & ~3u) + upd_plan_size();
    if (!(work = page_mem_take(n, "update"))) {
        fail("no room in the heap for the update (%u bytes)\n", (unsigned)n);
        return -1;
    }
    if ((r = upd_init(&card_io, upd_keys, UPD_NKEYS, UPD_INSTALLED_SEQ, UPD_CHANNEL, UPD_MODEL, work, n))) {
        upd_end();
        vPortFree(work);
        work = 0;
        fail("update: %d\n", r);
        return -1;
    }
    return 0;
}

static void close_work(void)
{
    int st = upd_state();

    if (work && st != 1 && st != 2) {   /* nothing on offer, nothing under way */
        upd_end();                      /* the planner marked unused before its memory goes */
        vPortFree(work);
        work = 0;
    }
}

static int consent(int argc, char **argv)
{
    int c = 0;

    for (int i = 1; i < argc; i++) {
        if (same_text(argv[i], "older"))
            c |= 1;
        else if (same_text(argv[i], "channel"))
            c |= 2;
    }
    return c;
}

/* the work, in its own task while the remote task waits */
#define STACK (24 * 1024 / 4)           /* words: tools/stack_depth.py checks it at the build */

static struct {
    volatile int busy;
    int op, consent, result;
} job;

enum { OP_CHECK, OP_GET, OP_INSTALL, OP_ROLLBACK, OP_RECOVER };

static void upd_task(void *arg)
{
    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the library is built hard-float (VFP, NEON) */
    switch (job.op) {
    case OP_CHECK:
        job.result = upd_check(0);
        break;
    case OP_GET:
        job.result = upd_get(job.consent);
        break;
    case OP_INSTALL:
        job.result = upd_install(job.consent);
        break;
    case OP_ROLLBACK:
        job.result = upd_rollback();
        break;
    default:
        job.result = upd_recover();
        break;
    }
    job.busy = 0;
    vTaskDelete(0);                     /* the stack back to the heap */
}

static int run_job(int op, int consent)
{
    TaskHandle_t t;

    job.op = op;
    job.consent = consent;
    job.result = UPD_E_ARG;
    job.busy = 1;
    upd_set_working(1);
    if (op != OP_CHECK) {               /* it changes the card: no RF meanwhile (as app/upd_run.c) */
        tx_guard_card_work(1);
        vTaskDelay(pdMS_TO_TICKS(20));
        if (radio_tx.on || tx_guard_keyed_now()) {
            tx_guard_card_work(0);
            job.busy = 0;
            upd_set_working(0);
            return -7;                  /* transmitting (docs/UPDATE_MANIFEST.md) */
        }
    }
    if (!heap_room(HEAP_TASK(STACK)) || xTaskCreate(upd_task, "upd", STACK, 0, tskIDLE_PRIORITY + 1, &t) != pdPASS) {
        job.busy = 0;
        upd_set_working(0);
        tx_guard_card_work(0);
        fail("no room in the heap for the update's task\n");
        return UPD_E_NOMEM;
    }
    while (job.busy) {
        watchdog_feed();                /* the remote task is alive: it waits for the card's one user */
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    upd_set_working(0);
    tx_guard_card_work(0);
    return job.result;
}

int cmd_update(int argc, char **argv)
{
    char line[200];
    int r = 0;

    if (argc && !same_text(argv[0], "status") && open_work())
        return CMD_OK;
    if (!argc || same_text(argv[0], "status")) {
        if (work)
            upd_status(line, sizeof line);
        else
            format(line, sizeof line, "update: idle");
        say("%s\n", line);
        /* this runs in the remote task, which also does the start's card work */
        say("the remote task's stack: %lu bytes never used\n",
            (unsigned long)(uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t)));
        return CMD_OK;
    }
    if (same_text(argv[0], "check"))
        r = run_job(OP_CHECK, 0);
    else if (same_text(argv[0], "get"))
        r = run_job(OP_GET, consent(argc, argv));
    else if (same_text(argv[0], "install"))
        r = run_job(OP_INSTALL, consent(argc, argv));
    else if (same_text(argv[0], "rollback"))
        r = run_job(OP_ROLLBACK, 0);
    else if (same_text(argv[0], "recover"))
        r = run_job(OP_RECOVER, 0);
    else {
        close_work();
        return CMD_USAGE;
    }
    upd_status(line, sizeof line);
    say("update %s: %d (card error %d)\n%s\n", argv[0], r, upd_card_error(), line);
    close_work();
    return CMD_OK;
}
