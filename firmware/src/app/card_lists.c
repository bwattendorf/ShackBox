/* What lists are on the card: see card_lists.h */
#include "FreeRTOS.h"
#include "task.h"
#include "card_lists.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "page_mem.h"
#include "sd_paths.h"

#define SECTORS 16                      /* read at a turn */

static const struct { uint8_t file, text; } lists[CL_N] = {
    [CL_REPEATER] = { SDF_REPEATER, 1 },
    [CL_DSTAR]    = { SDF_RPT, 1 },
    [CL_REFLECT]  = { SDF_REFL, 1 },
    [CL_DVDIR]    = { SDF_DVDIR, 0 },
    [CL_SCANNER]  = { SDF_SCANNER, 1 },
    [CL_STATIONS] = { SDF_STATIONS, 1 },
};

struct job {
    uint8_t sector[512] __attribute__((aligned(4)));
    struct card_lists a;
    struct fat_reader rd;
    struct cl_count count;
    uint32_t at;
    int i, reading;                     /* the list it is at, and if its file is open */
};

/* under a critical section: the GUI task asks, takes and cancels; the
 * remote task works while CLS_BUSY and only then */
static volatile int state, cancel;
static struct job *job;

void cl_count_end(struct cl_count *c)
{
    if (c->any && !c->skip) {
        if (c->digit || c->first_done)  /* the first line without a digit is the heading */
            c->entries++;
        c->first_done = 1;
    }
    c->any = c->skip = c->digit = 0;
}

void cl_count_feed(struct cl_count *c, const uint8_t *t, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        if (t[i] == '\n') {
            cl_count_end(c);
        } else if (t[i] > ' ') {
            if (!c->any && t[i] == '#')
                c->skip = 1;
            c->any = 1;
            if (t[i] >= '0' && t[i] <= '9')
                c->digit = 1;
        }
    }
}

int card_lists_state(void)
{
    return state;
}

void card_lists_ask(void)
{
    struct job *j;

    if (state == CLS_BUSY)
        return;
    card_lists_cancel();                /* an answer not taken */
    if (!(j = page_mem_take(sizeof *j, "card lists"))) {
        state = CLS_NOMEM;
        return;
    }
    memset(j, 0, sizeof *j);
    taskENTER_CRITICAL();
    job = j;
    cancel = 0;
    state = CLS_BUSY;
    taskEXIT_CRITICAL();
}

int card_lists_take(struct card_lists *out)
{
    struct job *j = 0;

    taskENTER_CRITICAL();
    if (state == CLS_DONE) {
        j = job;
        job = 0;
        state = CLS_IDLE;
    }
    taskEXIT_CRITICAL();
    if (!j)
        return -1;
    *out = j->a;
    vPortFree(j);
    return 0;
}

void card_lists_cancel(void)
{
    struct job *j = 0;

    taskENTER_CRITICAL();
    if (state == CLS_BUSY) {
        cancel = 1;                     /* the remote task gives it back at its next turn */
    } else {
        j = job;
        job = 0;
        state = CLS_IDLE;
    }
    taskEXIT_CRITICAL();
    if (j)
        vPortFree(j);
}

/* ------------------------------------------------------------ the remote task */

static void finish(int to)
{
    struct job *j = 0;

    taskENTER_CRITICAL();
    if (cancel) {
        to = CLS_IDLE;
        cancel = 0;
    }
    if (to != CLS_DONE) {
        j = job;
        job = 0;
    }
    state = to;
    taskEXIT_CRITICAL();
    if (j)
        vPortFree(j);
}

static void scan_file(const char *name, uint32_t size, int is_dir, void *ctx)
{
    unsigned n = strlen(name);

    (void)size;
    if (!is_dir && n > 4 && !strcmp(name + n - 4, ".CSV"))
        ++*(int *)ctx;
}

/* list j->i looked for: 1 to read it, 0 done with it, E_NOCARD */
static int open_list(struct job *j)
{
    struct card_list *l = &j->a.l[j->i];
    int f = lists[j->i].file, r;
    uint32_t dir, cluster;

    if ((r = sdp_file_dir(f, &dir))) {
        l->state = CLF_ERROR;
        return r == E_NOCARD ? r : 0;
    }
    if ((r = fat_find_stamp(dir, sdp_file_name(f), 0, &cluster, &l->size, &l->stamp))) {
        l->state = r == E_NOFILE ? CLF_NONE : CLF_ERROR;
        return r == E_NOCARD ? r : 0;
    }
    l->state = CLF_OK;
    if (!lists[j->i].text)
        return 0;
    memset(&j->count, 0, sizeof j->count);
    j->at = 0;
    fat_reader_open(&j->rd, cluster, l->size);
    return 1;
}

void card_lists_poll(void)
{
    struct job *j;
    struct card_list *l;
    int r;

    if (state != CLS_BUSY)
        return;
    j = job;
    if (cancel || !j) {
        finish(CLS_IDLE);
        return;
    }
    if (j->i == CL_N) {
        sdp_each(SDP_SCAN, scan_file, &j->a.scan_more);     /* no folder: none */
        finish(CLS_DONE);
        return;
    }
    l = &j->a.l[j->i];
    if (!j->reading) {
        if ((r = open_list(j)) < 0)
            finish(CLS_NOCARD);
        else if (r)
            j->reading = 1;
        else
            j->i++;
        return;
    }
    for (int k = 0; k < SECTORS && j->at < l->size; k++) {
        uint32_t n = l->size - j->at < 512 ? l->size - j->at : 512;

        if ((r = fat_read_at(&j->rd, j->at, j->sector, n))) {
            if (r == E_NOCARD) {
                finish(CLS_NOCARD);
                return;
            }
            l->state = CLF_ERROR;
            j->reading = 0;
            j->i++;
            return;
        }
        cl_count_feed(&j->count, j->sector, n);
        j->at += n;
    }
    if (j->at < l->size)
        return;
    cl_count_end(&j->count);
    l->entries = j->count.entries;
    l->counted = 1;
    j->reading = 0;
    j->i++;
}
