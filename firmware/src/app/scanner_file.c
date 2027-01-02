/* The scanner's card side: see scanner_file.h. Receive only. */
#undef LOG_TAG
#define LOG_TAG "scanner"
#include "FreeRTOS.h"
#include "task.h"
#include "csv_edit.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "page_mem.h"
#include "radio.h"
#include "remote.h"
#include "sd_paths.h"
#include "scanner_file.h"
#include "scanner_log.h"
#include "sd.h"

#define DATE 0x5B87                     /* 2025-12-07: no clock for the card yet (as memory.c) */
#define BARRIER() __asm__ volatile("" ::: "memory")

static struct scanner_mem *volatile blk;
static volatile int state = SCNR_F_IDLE;

enum { J_ADD, J_NEW, J_RENAME, J_DELETE };
struct list_job {
    int op;
    char list[SCNR_LIST_NAME + 1], to[SCNR_LIST_NAME + 1];
    uint32_t hz;
    int mode;
    char name[SCNR_NAME + 1], group[SCNR_GNAME + 1];
};
struct add_job {                        /* J_ADD's room as well */
    struct list_job j;
    struct scanner_list list;
    struct scanner_rd rd;
    struct csv_edit edit;
};
static struct list_job *volatile job;   /* the remote task's from when it is set until the state says so */
static volatile int added;              /* SCNR_A_* */

struct keep_job {
    struct scanner_keep k;
    char text[SCNR_KEEP_TEXT] __attribute__((aligned(4)));
};
static struct keep_job *volatile keep_job;      /* the same, STATE.TXT's */
static volatile int kept;

/* ------------------------------------------------------------ the GUI task */

struct scanner_mem *scanner_file_open(int *wait, const struct scanner_keep *k, int dirty, int lists)
{
    struct scanner_mem *m;

    *wait = state != SCNR_F_IDLE;
    if (*wait)
        return 0;
    if (!(m = page_mem_take(sizeof *m, "scanner")))
        return 0;
    memset(m, 0, sizeof *m);
    m->keep = *k;
    m->dirty = dirty != 0;
    m->no_lists = !lists;
    blk = m;
    BARRIER();
    state = SCNR_F_LOADING;
    return m;
}

int scanner_file_state(void)
{
    int s = state;

    BARRIER();
    return s;
}

void scanner_file_line(struct scanner_mem *m, const char *t, int n)
{
    uint32_t head = m->head, used = head - m->tail;

    if (n <= 0)
        return;
    if (used + (uint32_t)n > SCNR_RING) {
        m->lost_ring++;
        return;
    }
    for (int i = 0; i < n; i++)
        m->ring[(head + (uint32_t)i) % SCNR_RING] = t[i];
    BARRIER();
    m->head = head + (uint32_t)n;
}

void scanner_file_close(struct scanner_mem *m)
{
    if (!m || m != blk)
        return;
    BARRIER();
    taskENTER_CRITICAL();
    state = SCNR_F_CLOSING;
    taskEXIT_CRITICAL();
}

static struct list_job *job_take(int op, const char *list, const char *to)
{
    unsigned n = op == J_ADD ? sizeof(struct add_job) : sizeof(struct list_job);
    struct list_job *j;

    if (added != SCNR_A_IDLE || !(j = page_mem_take(n, "scanner list")))
        return 0;
    memset(j, 0, n);
    j->op = op;
    format(j->list, sizeof j->list, "%s", list);
    format(j->to, sizeof j->to, "%s", to);
    return j;
}

static int job_ask(struct list_job *j)
{
    if (!j)
        return -1;
    added = SCNR_A_BUSY;
    BARRIER();
    job = j;
    return 0;
}

int scanner_file_add(const char *list, uint32_t hz, int mode, const char *name, const char *group)
{
    struct list_job *j = job_take(J_ADD, list, "");

    if (j) {
        j->hz = hz;
        j->mode = mode;
        format(j->name, sizeof j->name, "%s", name);
        format(j->group, sizeof j->group, "%s", group);
    }
    return job_ask(j);
}

int scanner_file_new(const char *list)
{
    return job_ask(job_take(J_NEW, list, ""));
}

int scanner_file_rename(const char *list, const char *to)
{
    return job_ask(job_take(J_RENAME, list, to));
}

int scanner_file_delete(const char *list)
{
    return job_ask(job_take(J_DELETE, list, ""));
}

int scanner_file_keep(const struct scanner_keep *k)
{
    struct keep_job *j;

    if (kept != SCNR_A_IDLE || !(j = page_mem_take(sizeof *j, "scanner state")))
        return -1;
    j->k = *k;
    kept = SCNR_A_BUSY;
    BARRIER();
    keep_job = j;
    return 0;
}

/* @at's answer, once */
static int answer(volatile int *at)
{
    int a = *at;

    if (a != SCNR_A_IDLE && a != SCNR_A_BUSY)
        *at = SCNR_A_IDLE;
    return a;
}

int scanner_file_added(void)
{
    return answer(&added);
}

int scanner_file_kept(void)
{
    return answer(&kept);
}

const char *scanner_file_path(void)
{
    static char t[40];                  /* (the gui task's) */

    sdp_file_path(SDF_SCANNER, t, sizeof t);
    return t;
}

/* ------------------------------------------------------------ the remote task */

/* the folder of file @f (sd_paths.h), 0 if no card */
static uint32_t dir_now(int f)
{
    uint32_t dir;

    if (!ic705_dir && card_open())
        return 0;
    return ic705_dir && !sdp_file_dir(f, &dir) ? dir : 0;
}

/* \SHACKBOX\CONFIG\SCAN, the other lists' folder, into *@dir: 0 or an
 * E_ code; made if it is missing and @make (the start makes it, but a card
 * may be put in later) */
static int scan_dir(uint32_t *dir, int make)
{
    uint32_t config;
    int r;

    if (!ic705_dir && card_open())
        return E_NOCARD;
    if (!ic705_dir)
        return E_NOCARD;
    r = sdp_new_dir(SDP_SCAN, dir);
    if (r == E_NOFILE && make && !(r = sdp_new_dir(SDP_CONFIG, &config)))
        r = fat_mkdir(config, SDP_D_SCAN, DATE, 0, dir);
    return r;
}

/* list @name's file names: NAME.CSV, .TMP, .OLD */
struct names {
    char csv[SCNR_LIST_NAME + 5], tmp[SCNR_LIST_NAME + 5], old[SCNR_LIST_NAME + 5];
};

static void file_names(struct names *f, const char *name)
{
    format(f->csv, sizeof f->csv, "%s." SCAN_LISTS_EXT, name);
    format(f->tmp, sizeof f->tmp, "%s.TMP", name);
    format(f->old, sizeof f->old, "%s.OLD", name);
}

/* ... and the folder they are in: 0, or why not */
static int list_dir(const char *name, struct names *f, uint32_t *dir, int make)
{
    file_names(f, name);
    if (!strcmp(name, SCNR_LIST_FIRST))
        return (*dir = dir_now(SDF_SCANNER)) ? 0 : E_NOCARD;
    return scanner_list_name_ok(name) ? scan_dir(dir, make) : E_UNUSABLE;
}

/* list @i of m->keep, the next part of m->list: SCNR_R_*; only
 * SCNR_R_FILE leaves anything there */
static int read_list(struct scanner_mem *m, int i)
{
    struct names f;
    uint32_t dir, cluster, size, spc;
    int k, r;

    if (list_dir(m->keep.l[i].name, &f, &dir, 0))
        return SCNR_R_NOFILE;
    csv_edit_recover(dir, f.csv, f.tmp);
    if (fat_find_in(dir, f.csv, 0, &cluster, &size))
        return SCNR_R_NOFILE;
    if (size > SCNR_FILE_MAX)
        return SCNR_R_BIG;
    if (size && (k = fat_map(cluster, size, m->lba, SCNR_LBA, &spc)) < 0) {
        LOGW("%s: %s", f.csv, error_name(k));
        return k == E_TOOBIG ? SCNR_R_BIG : SCNR_R_ERROR;
    }
    if (scanner_from_begin(&m->list, i, m->keep.l[i].name))
        return SCNR_R_BIG;
    scanner_rd_more(&m->rd, &m->list, radio_can_tune);
    for (uint32_t o = 0; o < size; o += 512) {
        uint32_t n = size - o < 512 ? size - o : 512;

        if ((r = sd_read(m->lba[o / (512 * spc)] + o / 512 % spc, 1, m->sector))) {
            LOGW("%s: %s", f.csv, error_name(r));
            scanner_from_drop(&m->list);
            return SCNR_R_ERROR;
        }
        scanner_rd_feed(&m->rd, (const char *)m->sector, (int)n);
    }
    scanner_rd_end(&m->rd);
    scanner_from_end(&m->list);
    LOGI("%s: %d channels, %d groups, %d lines skipped", f.csv, m->list.from[m->list.n_from - 1].n,
         m->list.from[m->list.n_from - 1].n_g, m->list.from[m->list.n_from - 1].bad);
    return SCNR_R_FILE;
}

/* ---- which lists there are */

#define SEEN_CSV 1                      /* (in found.l[].on while the folder is looked through) */
#define SEEN_TMP 2

struct look {
    struct scanner_keep *k;
    int more;                           /* lists left out: nine are there */
};

static void look_at(const char *name, uint32_t size, int is_dir, void *arg)
{
    struct look *c = arg;
    char base[SCNR_LIST_NAME + 1];
    int n = 0, i, seen;

    (void)size;
    for (; name[n] && name[n] != '.' && n < SCNR_LIST_NAME; n++)
        base[n] = name[n];
    base[n] = 0;
    if (is_dir || name[n] != '.' || !strcmp(name, SCAN_STATE_TMP))
        return;
    seen = !strcmp(name + n + 1, SCAN_LISTS_EXT) ? SEEN_CSV : !strcmp(name + n + 1, "TMP") ? SEEN_TMP : 0;
    if (!seen || !scanner_list_name_ok(base) || !strcmp(base, SCNR_LIST_FIRST))
        return;
    if ((i = scanner_keep_find(c->k, base)) < 0 && (i = scanner_keep_add(c->k, base)) < 0) {
        c->more++;                      /* the first eight of the alphabet are taken */
        if (strcmp(base, c->k->l[SCNR_LISTS - 1].name) > 0)
            return;
        scanner_keep_drop(c->k, SCNR_LISTS - 1);
        i = scanner_keep_add(c->k, base);
    }
    c->k->l[i].on |= (uint8_t)seen;
}

/* m->keep made the lists that are in @dir now: what is known of each kept */
static void find_lists(struct scanner_mem *m, uint32_t dir)
{
    struct scanner_keep *f = &m->found, *k = &m->keep;
    struct look c = { f, 0 };
    uint32_t cluster, size;
    int r;

    memset(f, 0, sizeof *f);
    f->n = 1;
    f->l[0] = k->l[0];
    f->sets = k->sets;
    if ((r = fat_dir(dir, look_at, &c))) {
        LOGW("%s: %s", SDP_D_SCAN, error_name(r));
        return;                         /* not known: as they were */
    }
    if (c.more)
        LOGW("%s: %d lists more than %d: left out", SDP_D_SCAN, c.more, SCNR_LISTS);
    for (int i = f->n - 1; i > 0; i--) {
        struct names n;
        int old;

        file_names(&n, f->l[i].name);
        if (f->l[i].on & SEEN_TMP) {    /* a power cut while it was written */
            csv_edit_recover(dir, n.csv, n.tmp);
            if (fat_find_in(dir, n.csv, 0, &cluster, &size)) {
                scanner_keep_drop(f, i);
                continue;
            }
        }
        f->l[i].on = 0;                 /* a list not known yet: off */
        if ((old = scanner_keep_find(k, f->l[i].name)) > 0)
            f->l[i] = k->l[old];
    }
    *k = *f;
}

static void read_state(struct scanner_mem *m, uint32_t dir)
{
    struct fat_reader rd;
    uint32_t cluster, size;

    csv_edit_recover(dir, SCAN_STATE, SCAN_STATE_TMP);
    if (fat_find_in(dir, SCAN_STATE, 0, &cluster, &size) || !size || size > sizeof m->ring)
        return;                         /* none yet: SCANNER.CSV, as before there were more */
    fat_reader_open(&rd, cluster, size);
    if (fat_read_at(&rd, 0, (uint8_t *)m->ring, size) || !scanner_keep_read(&m->keep, m->ring, (int)size))
        LOGW("%s not read", SCAN_STATE);
}

static int load(struct scanner_mem *m)
{
    int why = SCNR_R_NOFILE, r;
    uint32_t dir;

    m->bad_list = -1;
    scanner_list_clear(&m->list);
    if (!m->keep.n) {
        static const struct scanner_saved none;

        scanner_keep_first(&m->keep, &none);
    }
    if (!dir_now(SDF_SCANNER))
        return SCNR_R_NOCARD;
    if (!(r = scan_dir(&dir, 0))) {
        if (!m->dirty)
            read_state(m, dir);
        find_lists(m, dir);
    }
    for (int i = 0; i < m->keep.n && !m->no_lists; i++) {
        if (!m->keep.l[i].on)
            continue;
        if ((r = read_list(m, i)) != SCNR_R_FILE) {
            if (why != SCNR_R_FILE)
                why = r;
            if (i || r != SCNR_R_NOFILE) {      /* (no SCANNER.CSV is nothing wrong) */
                m->bad_list = (int8_t)i;
                m->bad_why = (uint8_t)r;
            }
            continue;
        }
        why = SCNR_R_FILE;
    }
    return why;
}

/* ---- changes */

static int gone(uint32_t dir, const char *name)
{
    int r = fat_delete(dir, name);

    return r == E_NOFILE ? 0 : fat_done(r);
}

/* ADD: the list read, the new line read after it as the scanner will, and
 * written only if it is then one channel longer */
static int add(struct add_job *w)
{
    struct list_job *j = &w->j;
    struct scanner_list *l = &w->list;
    struct names f;
    char t[SCNR_ADD_LINE];
    uint32_t dir, cluster, size = 0;
    struct fat_reader rd;
    int n, r, had;

    if (list_dir(j->list, &f, &dir, 1))
        return SCNR_A_FAILED;
    csv_edit_recover(dir, f.csv, f.tmp);
    scanner_rd_init(&w->rd, l, radio_can_tune);
    r = fat_find_in(dir, f.csv, 0, &cluster, &size);
    if (r && r != E_NOFILE)
        return SCNR_A_FAILED;
    if (r)
        size = 0;
    if (size > SCNR_FILE_MAX - SCNR_ADD_LINE)
        return SCNR_A_FULL;
    fat_reader_open(&rd, cluster, size);
    for (uint32_t o = 0; o < size; o += 512) {
        uint32_t k = size - o < 512 ? size - o : 512;

        if (fat_read_at(&rd, o, w->edit.in, k))
            return SCNR_A_FAILED;
        scanner_rd_feed(&w->rd, (const char *)w->edit.in, (int)k);
    }
    scanner_rd_end(&w->rd);
    for (int i = 0; i < l->n; i++)
        if (l->ch[i].hz == j->hz)
            return SCNR_A_THERE;
    had = l->n;
    for (int again = 0; ; again++) {
        if (!(n = scanner_add_line(t, j->hz, j->mode, j->name, j->group)))
            return SCNR_A_FAILED;
        scanner_rd_feed(&w->rd, t, n);
        scanner_rd_feed(&w->rd, "\n", 1);
        if (l->n > had)
            break;
        if (again || l->n >= SCNR_MAX_CH || l->n_groups < SCNR_GROUPS)
            return SCNR_A_FULL;
        strcpy(j->group, l->group[SCNR_GROUPS - 1]);    /* eight groups already: with the last one's */
    }
    if (!(r = csv_edit_begin(&w->edit, dir, f.csv, f.tmp, f.old, 0, SCNR_ADD_HEAD, t)))
        while ((r = csv_edit_step(&w->edit, 16)) == 1)
            ;
    return r ? SCNR_A_FAILED : SCNR_A_DONE;
}

/* @from in @dir renamed @to, or the W line and why not */
static int renamed(uint32_t dir, const char *from, const char *to)
{
    int r = fat_rename(dir, from, to);

    if (r)
        LOGW("%s to %s: %s", from, to, error_name(r));
    return r;
}

/* NEW, RENAME, DELETE: SCNR_A_* */
static int change(const struct list_job *j)
{
    static const uint8_t head[] __attribute__((aligned(4))) = SCNR_ADD_HEAD "\r\n";
    struct names f, to;
    uint32_t dir, cluster, size;
    int r, there;

    if (!strcmp(j->list, SCNR_LIST_FIRST))
        return j->op == J_NEW ? SCNR_A_THERE : SCNR_A_FAILED;
    if (list_dir(j->list, &f, &dir, j->op == J_NEW))
        return SCNR_A_FAILED;
    csv_edit_recover(dir, f.csv, f.tmp);
    r = fat_find_in(dir, f.csv, 0, &cluster, &size);
    if (r && r != E_NOFILE)
        return SCNR_A_FAILED;
    there = !r;
    if (j->op == J_NEW) {
        if (there)
            return SCNR_A_THERE;
        if ((r = fat_done(fat_write(dir, f.tmp, head, sizeof head - 1, DATE, 0)))) {
            LOGW("%s: %s", f.tmp, error_name(r));
            gone(dir, f.tmp);
            return SCNR_A_FAILED;
        }
        return renamed(dir, f.tmp, f.csv) ? SCNR_A_FAILED : SCNR_A_DONE;
    }
    if (j->op == J_DELETE)              /* not there: that is what was asked */
        return there && (gone(dir, f.old) || renamed(dir, f.csv, f.old)) ? SCNR_A_FAILED : SCNR_A_DONE;
    if (!there || !scanner_list_name_ok(j->to))
        return SCNR_A_FAILED;
    file_names(&to, j->to);
    csv_edit_recover(dir, to.csv, to.tmp);
    if (!strcmp(j->to, SCNR_LIST_FIRST) || !(r = fat_find_in(dir, to.csv, 0, &cluster, &size)))
        return SCNR_A_THERE;
    if (r != E_NOFILE || renamed(dir, f.csv, to.csv))
        return SCNR_A_FAILED;
    /* the list before its last ADD with it, unless one of that name is there */
    if (!fat_find_in(dir, f.old, 0, &cluster, &size) && fat_find_in(dir, to.old, 0, &cluster, &size) == E_NOFILE)
        renamed(dir, f.old, to.old);
    return SCNR_A_DONE;
}

/* STATE.TXT written whole under its other name, then swapped in */
static int write_state(struct keep_job *j)
{
    uint32_t dir;
    int n = scanner_keep_text(j->text, sizeof j->text, &j->k), r;

    if (!(r = scan_dir(&dir, 1))) {
        csv_edit_recover(dir, SCAN_STATE, SCAN_STATE_TMP);
        if ((r = fat_done(fat_write(dir, SCAN_STATE_TMP, (const uint8_t *)j->text, (uint32_t)n, DATE, 0))))
            gone(dir, SCAN_STATE_TMP);
        else if (!(r = gone(dir, SCAN_STATE)))
            r = fat_rename(dir, SCAN_STATE_TMP, SCAN_STATE);
    }
    if (r)
        LOGW("%s: %s", SCAN_STATE, error_name(r));
    return r ? SCNR_A_FAILED : SCNR_A_DONE;
}

/* the ring's lines to the card: all, or (@all 0) once due */
static void flush(struct scanner_mem *m, uint32_t now, int all)
{
    uint32_t tail = m->tail, head = m->head, used = head - tail, dir;
    int r = 0, lines = 0;

    BARRIER();
    if (!used || (!all && used < SCNR_RING / 2 && now - m->last_ms < SCNR_FLUSH_MS))
        return;
    for (uint32_t i = tail; i != head; i++)
        lines += m->ring[i % SCNR_RING] == '\n';
    if (!(dir = dir_now(SDF_SCANLOG))) {
        r = E_NOCARD;
    } else {
        uint32_t at = tail % SCNR_RING, first = SCNR_RING - at < used ? SCNR_RING - at : used;

        /* the ring's end first, then its start (lines may straddle it:
         * the two appends join them up) */
        r = scanner_log_write(dir, m->ring + at, first, SCNR_LOG_MAX, DATE, 0);
        if (!r && used > first)
            r = fat_append(dir, SCAN_LOG, (const uint8_t *)m->ring, used - first, DATE, 0);
    }
    if (r) {
        LOGW("%s: %s", SCAN_LOG, error_name(r));
        m->lost_card += (uint32_t)lines;
    } else {
        m->written += (uint32_t)lines;
    }
    m->last_ms = now;
    BARRIER();
    m->tail = head;
}

void scanner_file_poll(uint32_t now_ms)
{
    struct scanner_mem *m = blk;
    struct list_job *j = job;
    struct keep_job *kj = keep_job;
    int s = state;

    BARRIER();
    if (kj) {
        int a = write_state(kj);

        keep_job = 0;
        vPortFree(kj);
        BARRIER();
        kept = a;
    }
    if (j) {
        int a = j->op == J_ADD ? add((struct add_job *)j) : change(j);

        job = 0;
        vPortFree(j);
        BARRIER();
        added = a;
    }
    if (!m)
        return;
    if (s == SCNR_F_LOADING) {
        m->result = load(m);
        m->last_ms = now_ms;
        BARRIER();
        taskENTER_CRITICAL();           /* closed meanwhile: CLOSING stands */
        if (state == SCNR_F_LOADING)
            state = SCNR_F_LOADED;
        taskEXIT_CRITICAL();
    } else if (s == SCNR_F_LOADED) {
        flush(m, now_ms, 0);
    } else if (s == SCNR_F_CLOSING) {
        flush(m, now_ms, 1);
        if (m->lost_ring || m->lost_card)
            LOGW("%s: %u lines written, %u lost", SCAN_LOG, (unsigned)m->written,
                 (unsigned)(m->lost_ring + m->lost_card));
        blk = 0;
        vPortFree(m);
        BARRIER();
        state = SCNR_F_IDLE;
    }
}
