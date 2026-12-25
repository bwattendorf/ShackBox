/* The route file and REPEATER.CSV for the ROUTE app: see route_file.h.
 *
 * The route file (ROUTE.GPX, else ROUTE.TXT) is read whole into a lent
 * buffer and parsed at once, so a track point's open tag may sit on more
 * than one line; REPEATER.CSV is streamed a few sectors a turn, a line at
 * a time, so a long list neither fills the memory nor holds the card for
 * long. Both go to the route library (shackbox_route.h), the remote task
 * alone; the gui task reads the copy it takes. The files are only read;
 * nothing tunes or transmits. */
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "page_mem.h"
#include "remote.h"
#include "route_file.h"
#include "sd_paths.h"

#undef LOG_TAG
#define LOG_TAG "route"

enum { P_OPEN, P_CSV };                  /* the route file, then REPEATER.CSV */

struct job {
    void *work;                         /* the route library's work area */
    struct fat_reader csv;              /* REPEATER.CSV, read a sector at a time */
    uint8_t sector[512] __attribute__((aligned(4)));
    char line[ROUTE_LINE];
    int line_n;                         /* bytes gathered in line[] */
    int line_over;                      /* the line ran past ROUTE_LINE: cut */
    uint32_t csv_size, csv_at;
    uint32_t max_m;
    int phase;
    struct route_answer answer;
};

/* under a critical section: the gui task asks, takes and cancels; the
 * remote task works while RT_BUSY and only then */
static volatile int state;
static volatile int cancel;
static struct job *job;

int route_file_ask(uint32_t max_m)
{
    struct job *j, *old = 0;

    taskENTER_CRITICAL();
    if (state == RT_BUSY) {
        taskEXIT_CRITICAL();
        return -1;
    }
    if (state == RT_DONE) {             /* an answer not taken: replaced */
        old = job;
        job = 0;
    }
    state = RT_IDLE;
    taskEXIT_CRITICAL();
    if (old) {
        if (old->work)
            sbx_route_work_done(old->work), vPortFree(old->work);
        vPortFree(old);
    }
    if (!(j = page_mem_take(sizeof *j, "route search"))) {
        state = RT_NOMEM;
        return 0;
    }
    memset(j, 0, sizeof *j);
    j->max_m = max_m;
    if (!(j->work = page_mem_take(sbx_route_work_size(), "route work")) ||
        sbx_route_work_init(j->work, sbx_route_work_size())) {
        if (j->work)
            vPortFree(j->work);
        vPortFree(j);
        state = RT_NOMEM;
        return 0;
    }
    taskENTER_CRITICAL();
    job = j;
    cancel = 0;
    state = RT_BUSY;
    taskEXIT_CRITICAL();
    return 0;
}

int route_file_state(void)
{
    return state;
}

int route_file_take(struct route_answer *out)
{
    struct job *j = 0;

    taskENTER_CRITICAL();
    if (state == RT_DONE && job) {
        j = job;
        job = 0;
        state = RT_IDLE;
    }
    taskEXIT_CRITICAL();
    if (!j)
        return -1;
    *out = j->answer;
    if (j->work)
        sbx_route_work_done(j->work), vPortFree(j->work);
    vPortFree(j);
    return 0;
}

void route_file_cancel(void)
{
    struct job *j = 0;

    taskENTER_CRITICAL();
    if (state == RT_BUSY) {
        cancel = 1;                     /* the remote task gives it back at its next turn */
    } else {
        j = job;
        job = 0;
        state = RT_IDLE;
    }
    taskEXIT_CRITICAL();
    if (j) {
        if (j->work)
            sbx_route_work_done(j->work), vPortFree(j->work);
        vPortFree(j);
    }
}

/* ------------------------------------------------------------ the remote task */

/* the job ends with @to (RT_DONE, or why there is nothing); its memory
 * given back unless the answer waits to be taken */
static void finish(struct job *j, int to)
{
    struct job *dead = 0;

    j->answer.kind = to;
    taskENTER_CRITICAL();
    if (cancel) {                       /* the page closed meanwhile */
        to = RT_IDLE;
        cancel = 0;
    }
    if (to != RT_DONE) {
        dead = job;
        job = 0;
    }
    state = to;
    taskEXIT_CRITICAL();
    if (dead) {
        if (dead->work)
            sbx_route_work_done(dead->work), vPortFree(dead->work);
        vPortFree(dead);
    }
}

/* the route file read whole and fed to the library: the library's point
 * count and *@from, or an RT_* why-not */
static int load_route(struct job *j, int *from)
{
    static const struct { int sdf; const char *name; int gpx; } files[] = {
        { SDF_ROUTE_GPX, ROUTE_FILE, 1 },
        { SDF_ROUTE_WPT, ROUTEW_FILE, 0 },
    };
    uint32_t dir, cluster, size = 0, room;
    uint8_t *buf;
    int found = -1, r, added;

    for (unsigned i = 0; i < sizeof files / sizeof files[0]; i++) {
        if (sdp_file_dir(files[i].sdf, &dir))
            continue;
        if (!fat_find_in(dir, files[i].name, 0, &cluster, &size)) {
            found = (int)i;
            break;
        }
    }
    if (found < 0)
        return RT_NOROUTE;
    if (!size)
        return RT_EMPTY;
    if (size > ROUTE_FILE_MAX)
        return RT_BIG;
    room = (size + 511u) / 512u * 512u;             /* fat_load reads whole sectors */
    if (!(buf = page_mem_take(room, "route file")))
        return RT_NOMEM;
    if ((r = fat_load(cluster, size, buf, room))) {
        vPortFree(buf);
        LOGW("%s: %s", files[found].name, error_name(r));
        return r == E_NOCARD ? RT_NOCARD : RT_ERROR;
    }
    added = files[found].gpx ? sbx_route_gpx_in(j->work, (const char *)buf, (int)size)
                             : sbx_route_waypoints_in(j->work, (const char *)buf, (int)size);
    vPortFree(buf);
    *from = files[found].gpx ? ROUTE_FROM_GPX : ROUTE_FROM_WPT;
    j->answer.points = added;
    return added > 0 ? RT_BUSY : RT_EMPTY;
}

/* the route read, the search begun, REPEATER.CSV mapped: RT_BUSY to go on */
static int open_job(struct job *j)
{
    uint32_t dir, cluster, size = 0;
    int r;

    if (!ic705_dir)
        return RT_NOCARD;
    if ((r = load_route(j, &j->answer.from)) != RT_BUSY)
        return r;
    if (sbx_route_begin_in(j->work, j->max_m) < 0)
        return RT_EMPTY;
    j->answer.len_m = sbx_route_len_m_in(j->work);
    /* REPEATER.CSV: the directory's own file. Missing is not an error: the
     * route is still shown, with no repeaters on it. */
    if (sdp_file_dir(SDF_REPEATER, &dir))
        return RT_DONE;
    if (fat_find_in(dir, REPEATER_FILE, 0, &cluster, &size) || !size || size > ROUTE_CSV_MAX)
        return RT_DONE;
    fat_reader_open(&j->csv, cluster, size);
    j->csv_size = size;
    j->csv_at = 0;
    j->answer.csv_bytes = size;
    j->phase = P_CSV;
    return RT_BUSY;
}

static void feed_line(struct job *j)
{
    int n = j->line_n;

    if (n > 0 && j->line[n - 1] == '\r')
        n--;
    if (n > 0)
        sbx_route_line_in(j->work, j->line, n);
    j->line_n = 0;
    j->line_over = 0;
}

/* @n bytes of REPEATER.CSV cut into lines fed to the library */
static void feed(struct job *j, const char *s, int n)
{
    for (int i = 0; i < n; i++) {
        if (s[i] == '\n') {
            feed_line(j);
        } else if (j->line_n < ROUTE_LINE) {
            j->line[j->line_n++] = s[i];
        } else {
            j->line_over = 1;           /* past ROUTE_LINE: the rest of the line dropped */
        }
    }
}

/* the kept repeaters read out of the library into the answer */
static void collect(struct job *j)
{
    int n;

    if (j->line_n)                      /* a last line with no newline */
        feed_line(j);
    n = sbx_route_count_in(j->work);
    if (n > ROUTE_UI_MAX)
        n = ROUTE_UI_MAX;
    for (int i = 0; i < n; i++)
        if (sbx_route_get_in(j->work, i, &j->answer.r[i])) {
            n = i;
            break;
        }
    j->answer.n = n;
    sbx_route_stats_in(j->work, &j->answer.lines, &j->answer.errors, &j->answer.matched);
    LOGI("route: %d points, %llu m, %d lines, %d kept", j->answer.points,
         (unsigned long long)j->answer.len_m, j->answer.lines, j->answer.n);
}

void route_file_poll(void)
{
    struct job *j;
    int r;

    if (state != RT_BUSY)
        return;
    j = job;
    if (!j)                             /* cannot be while RT_BUSY, but be safe */
        return;
    if (cancel) {
        finish(j, RT_IDLE);
        return;
    }
    if (j->phase == P_OPEN) {
        if ((r = open_job(j)) != RT_BUSY)
            finish(j, r);
        return;                         /* the CSV read from the next turn */
    }
    for (int k = 0; k < ROUTE_SECTORS && j->csv_at < j->csv_size; k++) {
        uint32_t want = j->csv_size - j->csv_at < 512 ? j->csv_size - j->csv_at : 512;

        if ((r = fat_read_at(&j->csv, j->csv_at, j->sector, want))) {
            LOGW("%s: %s", REPEATER_FILE, error_name(r));
            collect(j);                 /* keep what was read */
            finish(j, RT_DONE);
            return;
        }
        feed(j, (const char *)j->sector, (int)want);
        j->csv_at += want;
    }
    if (j->csv_at < j->csv_size)
        return;
    collect(j);
    finish(j, RT_DONE);
}
