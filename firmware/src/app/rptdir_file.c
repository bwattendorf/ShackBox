/* REPEATER.CSV for the repeater directory: see rptdir_file.h */
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "csv_edit.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "page_mem.h"
#include "remote.h"
#include "rptdir_file.h"
#include "sd.h"

#undef LOG_TAG
#define LOG_TAG "rptdir"

struct job {
    uint32_t lba[RPTDIR_LBA_N];         /* each cluster's first sector */
    uint8_t sector[512] __attribute__((aligned(4)));
    struct rptdir_lines lines;
    struct rptdir_ask ask;
    struct rptdir_answer answer;
    uint32_t size, at, spc;             /* the file's size, the next byte to read, sectors a cluster */
    int clusters;
    int opened;                         /* the file found and the library begun */
};

/* under a critical section: the GUI task asks, takes and cancels; the
 * remote task works while RD_BUSY and only then */
static volatile int state;
static volatile int cancel;
static struct job *job;                 /* taken by the GUI task when asking */

int rptdir_file_ask(const struct rptdir_ask *a)
{
    struct job *j, *old = 0;

    taskENTER_CRITICAL();
    if (state == RD_BUSY) {
        taskEXIT_CRITICAL();
        return -1;
    }
    if (state == RD_DONE) {             /* an answer not taken: replaced */
        old = job;
        job = 0;
    }
    state = RD_IDLE;
    taskEXIT_CRITICAL();
    if (old)
        vPortFree(old);
    if (!(j = page_mem_take(sizeof *j, "repeater search"))) {
        state = RD_NOMEM;
        return 0;
    }
    memset(j, 0, sizeof *j);
    j->ask = *a;
    taskENTER_CRITICAL();
    job = j;
    cancel = 0;
    state = RD_BUSY;
    taskEXIT_CRITICAL();
    return 0;
}

int rptdir_file_state(void)
{
    return state;
}

int rptdir_file_take(struct rptdir_answer *out)
{
    struct job *j = 0;

    taskENTER_CRITICAL();
    if (state == RD_DONE && job) {
        j = job;
        job = 0;
        state = RD_IDLE;
    }
    taskEXIT_CRITICAL();
    if (!j)
        return -1;
    *out = j->answer;
    vPortFree(j);
    return 0;
}

void rptdir_file_cancel(void)
{
    struct job *j = 0;

    taskENTER_CRITICAL();
    if (state == RD_BUSY) {
        cancel = 1;                     /* the remote task gives it back at its next turn */
    } else {
        j = job;
        job = 0;
        state = RD_IDLE;
    }
    taskEXIT_CRITICAL();
    if (j)
        vPortFree(j);
}

/* ------------------------------------------------------------ the remote task */

static void one_line(const char *s, int n)
{
    sbx_rptdir_line(s, n);
}

/* the job ends with @to; its memory given back unless an answer waits in it */
static void finish(int to)
{
    struct job *j = 0;

    taskENTER_CRITICAL();
    if (cancel) {
        to = RD_IDLE;
        cancel = 0;
    }
    if (to != RD_DONE) {
        j = job;
        job = 0;
    }
    state = to;
    taskEXIT_CRITICAL();
    if (j)
        vPortFree(j);
}

/* the file found, mapped, the library begun: RD_BUSY to go on, or why not */
static int open_file(struct job *j)
{
    uint32_t dir, cluster;
    int r;

    if (!ic705_dir)
        return RD_NOCARD;
    if ((r = sdp_file_dir(SDF_REPEATER, &dir)))
        return r == E_NOCARD ? RD_NOCARD : RD_ERROR;
    csv_edit_recover(dir, REPEATER_FILE, REPEATER_TMP);     /* a power cut while rptlist.c wrote it */
    if (fat_find_in(dir, REPEATER_FILE, 0, &cluster, &j->size))
        return RD_NOFILE;
    if (!j->size)
        return RD_EMPTY;
    if (j->size > RPTDIR_FILE_MAX)
        return RD_BIG;
    if ((j->clusters = fat_map(cluster, j->size, j->lba, RPTDIR_LBA_N, &j->spc)) < 0) {
        LOGW("%s: %s", REPEATER_FILE, error_name(j->clusters));
        return j->clusters == E_TOOBIG ? RD_BIG : RD_ERROR;    /* E_TOOBIG: more clusters than looked at */
    }
    if (sbx_rptdir_begin(j->ask.lat_e7, j->ask.lon_e7, j->ask.max_km, j->ask.band_mask, 0, j->ask.course_deg,
                         j->ask.cone_deg))
        return RD_NOPOS;
    rptdir_lines_init(&j->lines);
    j->opened = 1;
    return RD_BUSY;
}

void rptdir_file_poll(void)
{
    struct job *j;
    int r;

    if (state != RD_BUSY)
        return;
    j = job;
    if (cancel || !j) {
        finish(RD_IDLE);
        return;
    }
    if (!j->opened) {
        if ((r = open_file(j)) != RD_BUSY)
            finish(r);
        return;                         /* the reading from the next turn */
    }
    for (int k = 0; k < RPTDIR_SECTORS && j->at < j->size; k++) {
        uint32_t n = j->size - j->at < 512 ? j->size - j->at : 512;

        if ((r = sd_read(j->lba[j->at / (512 * j->spc)] + j->at / 512 % j->spc, 1, j->sector))) {
            LOGW("%s: %s", REPEATER_FILE, error_name(r));
            finish(RD_ERROR);
            return;
        }
        rptdir_lines_feed(&j->lines, (const char *)j->sector, (int)n, one_line);
        j->at += n;
    }
    if (j->at < j->size)
        return;
    rptdir_lines_end(&j->lines, one_line);
    j->answer.n = sbx_rptdir_count();
    if (j->answer.n > RPTDIR_N)
        j->answer.n = RPTDIR_N;
    for (int i = 0; i < j->answer.n; i++)
        if (sbx_rptdir_get(i, &j->answer.r[i]))
            j->answer.n = i;
    sbx_rptdir_stats(&j->answer.lines, &j->answer.errors);
    j->answer.bytes = j->size;
    LOGI("%s: %d lines, %d not read, %d kept", REPEATER_FILE, j->answer.lines, j->answer.errors, j->answer.n);
    finish(RD_DONE);
}
