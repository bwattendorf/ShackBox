/* MENU > DIGITAL > POTA and the card: see pota_card.h */
#define LOG_TAG "pota"
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "page_mem.h"
#include "pota_card.h"
#include "remote.h"
#include "sd_paths.h"
#include "shackbox_pota.h"

#define RETRY pdMS_TO_TICKS(10000)      /* a card that failed: tried again after this */

/* The page's contacts and spot list: from the heap while the page is
 * open (pota_card_open), gone when it closes. The pointer and what it
 * points to change under the critical section only; the long reads (the
 * count, the dupe check) hold the other tasks instead (no interrupt
 * touches them). */
struct pota_mem {
    struct pota_log list;               /* the contacts kept: the day's, and new ones */
    struct pota_spots spots;
    uint32_t list_gen, lib_gen;         /* list changed; the library's log made from list_gen */
    int lib_ok;                         /* the library's work made (sbx_pota_work_init) */
    int park_state, park_err, park_n;   /* the park names asked (POTA_PARK_*) */
    struct pota_park_name park[POTA_CARD_PARKS];
    int near_state, near_n, near_pct;   /* POTA_NEAR_* */
    struct park_near_row near[PARK_NEAR_N];
    uint8_t lib[] __attribute__((aligned(8)));  /* the library's work: sbx_pota_work_size() */
};
static struct pota_mem *mem;
static char station[POTA_CALL_MAX + 1];  /* pota_card_station's */
static char park_want[POTA_REF_MAX + 1];  /* the park names to look up, "" none */
static int park_asked;
static struct { int asked, prog; int32_t lat, lon; } near_want;

/* under the critical section, the page open or not */
static struct {
    struct pota_qso q;
    char my_call[POTA_CALL_MAX + 1];
} pend[POTA_CARD_PEND];                 /* to write, oldest first */
static int pend_n;
static struct pota_selfspot qpend[2];
static int qpend_n;
static uint32_t want_date;              /* 0: no load asked */
static int want_spots;                  /* POTA_PROG_*: a list asked */
static int loading;                     /* the list being read again: new contacts go to pend only */
static int spots_state;
static uint32_t seq = 1;
static char note_text[64];

/* the remote task's own */
static uint32_t dir, dir_of;            /* where new files go (SDP_POTA), for this ic705_dir */
static TickType_t failed_at;
static int failed;
/* the references of a day's activation files: index k is A<date><'A'+k> */
static uint32_t refs_date;
static char refs[26][POTA_REF_MAX + 1];
static int refs_n;

static void changed(void)               /* inside the critical section */
{
    seq++;
}

static void note(const char *fmt, const char *a, const char *b)
{
    char t[sizeof note_text];

    format(t, sizeof t, fmt, a, b);
    taskENTER_CRITICAL();
    memcpy(note_text, t, sizeof t);
    changed();
    taskEXIT_CRITICAL();
}

/* ---------------------------------------------------------- GUI side */

static uint32_t mem_size(void)
{
    return (uint32_t)sizeof(struct pota_mem) + sbx_pota_work_size();
}

int pota_card_open(void)
{
    struct pota_mem *m;

    if (mem)
        return 0;
    if (!(m = page_mem_take(mem_size(), "POTA page")))
        return -1;
    memset(m, 0, sizeof *m);
    m->lib_ok = sbx_pota_work_init(m->lib, sbx_pota_work_size()) == 0;
    m->list_gen = 1;                    /* the library's log to be made */
    taskENTER_CRITICAL();
    mem = m;
    spots_state = POTA_SPOTS_NONE;
    changed();
    taskEXIT_CRITICAL();
    return 0;
}

void pota_card_close(void)
{
    struct pota_mem *m;

    taskENTER_CRITICAL();
    m = mem;
    mem = 0;
    want_date = 0;                      /* nothing to read into now */
    want_spots = 0;
    park_asked = 0;
    near_want.asked = 0;
    changed();
    taskEXIT_CRITICAL();
    if (m && m->lib_ok)                 /* used by this task only (count, dupe) */
        sbx_pota_work_done(m->lib);
    vPortFree(m);                       /* the contacts not yet written stay in pend */
}

int pota_card_is_open(void)
{
    return mem != 0;
}

void pota_card_load(uint32_t date)
{
    taskENTER_CRITICAL();
    want_date = date;
    taskEXIT_CRITICAL();
}

int pota_card_split(const char *list, char out[][POTA_REF_MAX + 1], int max)
{
    int n = 0;

    while (list && *list) {
        int k = 0;

        if (n == max)
            return -1;
        for (; list[k] && list[k] != ','; k++)
            if (k == POTA_REF_MAX)
                return -1;
            else
                out[n][k] = list[k];
        out[n++][k] = 0;
        list += k + (list[k] == ',');
    }
    return n;
}

int pota_card_log(const struct pota_qso *q, const char *my_call)
{
    char mine[POTA_CARD_PARKS][POTA_REF_MAX + 1], theirs[POTA_CARD_PARKS][POTA_REF_MAX + 1];
    int r = -1, k, n_mine, n_theirs;

    if (pota_qso_ok(q) || (n_mine = pota_card_split(q->my_ref, mine, POTA_CARD_PARKS)) < 0 ||
        (n_theirs = pota_card_split(q->their_ref, theirs, POTA_CARD_PARKS)) < 0)
        return -2;
    if (!n_mine)
        mine[n_mine++][0] = 0;
    if (!n_theirs)
        theirs[n_theirs++][0] = 0;
    taskENTER_CRITICAL();
    if (mem && pend_n + n_mine * n_theirs <= POTA_CARD_PEND && mem->list.n + n_mine * n_theirs <= POTA_LOG_N) {
        /* a row for each park of ours and of theirs: each park's file
         * gets the contact, park to park once per park of theirs */
        for (int i = 0; i < n_mine; i++)
            for (int j = 0; j < n_theirs; j++) {
                struct pota_qso *row = &pend[pend_n].q;

                *row = *q;
                memcpy(row->my_ref, mine[i], sizeof row->my_ref);
                memcpy(row->their_ref, theirs[j], sizeof row->their_ref);
                if (!loading)           /* else the end of the reading adds it */
                    pota_log_add(&mem->list, row);
                for (k = 0; my_call && my_call[k] && k < POTA_CALL_MAX; k++)
                    pend[pend_n].my_call[k] = my_call[k];
                pend[pend_n].my_call[k] = 0;
                pend_n++;
            }
        mem->list_gen++;
        changed();
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

void pota_card_station(const char *call)
{
    char c[POTA_CALL_MAX + 1];

    format(c, sizeof c, "%s", call ? call : "");
    taskENTER_CRITICAL();
    if (strcmp(c, station)) {
        memcpy(station, c, sizeof c);
        if (mem)
            mem->list_gen++;            /* the library's log made again with it */
    }
    taskEXIT_CRITICAL();
}

/* @a and @b the same station: their longest parts between "/" the same,
 * case ignored ("w1baw/p" is W1BAW) */
static void base_call(const char *c, const char **at, int *n)
{
    *n = 0;
    *at = c;
    while (*c) {
        int k = 0;

        while (c[k] && c[k] != '/')
            k++;
        if (k > *n)
            *at = c, *n = k;
        c += k + (c[k] == '/');
    }
}

static int same_station(const char *a, const char *b)
{
    const char *pa, *pb;
    int na, nb;

    base_call(a, &pa, &na);
    base_call(b, &pb, &nb);
    if (!na || na != nb)
        return 0;
    for (int i = 0; i < na; i++)
        if ((pa[i] | 0x20) != (pb[i] | 0x20))
            return 0;
    return 1;
}

/* row @b the same contact as row @a, for another park of theirs (park to park) */
static int same_contact(const struct pota_qso *a, const struct pota_qso *b)
{
    return b->their_prog == POTA_PROG_POTA && b->their_ref[0] && strcmp(a->their_ref, b->their_ref) &&
           a->date == b->date && a->time == b->time && a->hz == b->hz && !strcmp(a->call, b->call) &&
           !strcmp(a->mode, b->mode) && !strcmp(a->my_ref, b->my_ref);
}

/* @q as the library's contact, with @their its parks of theirs ("" none) */
static void lib_qso(struct sbx_pota_qso *l, const struct pota_qso *q, const char *their)
{
    const char *m, *sub;

    pota_adif_mode(q->mode, &m, &sub);
    memset(l, 0, sizeof *l);
    l->call = q->call;
    l->date = q->date;
    l->time = q->time;
    l->freq_hz = q->hz;
    l->band = pota_band(q->hz);
    l->mode = m;
    l->submode = sub[0] ? sub : 0;
    l->rst_sent = q->rst_sent;
    l->rst_rcvd = q->rst_rcvd;
    l->their_parks = their[0] ? their : 0;
}

/* the library's log made again from the contacts kept, if they changed:
 * POTA activations only, each row at its park; a contact's rows for more
 * parks of theirs together (one contact, as the library counts it). The
 * other tasks held (the list is the card task's too) */
static void lib_sync(struct pota_mem *m)
{
    void *w = m->lib;

    if (m->lib_gen == m->list_gen)
        return;
    sbx_pota_clear(w);
    sbx_pota_set_station(w, station);
    for (int i = 0; i < m->list.n;) {
        const struct pota_qso *q = &m->list.q[i];
        char their[SBX_POTA_THEIR_PARKS * (POTA_REF_MAX + 1)];
        struct sbx_pota_qso l;
        int j = i + 1, n;

        if (q->my_prog != POTA_PROG_POTA || !q->my_ref[0]) {
            i++;
            continue;
        }
        n = format(their, sizeof their, "%s", q->their_prog == POTA_PROG_POTA ? q->their_ref : "");
        for (; their[0] && j < m->list.n && j - i < SBX_POTA_THEIR_PARKS && same_contact(q, &m->list.q[j]); j++)
            n += format(their + n, (int)sizeof their - n, ",%s", m->list.q[j].their_ref);
        if (sbx_pota_set_parks(w, q->my_ref) >= 0) {
            lib_qso(&l, q, their);
            sbx_pota_log(w, &l);        /* refused (not a contact by POTA's rule): not counted */
        }
        i = j;
    }
    m->lib_gen = m->list_gen;
}

int pota_card_count(int prog, const char *ref, uint32_t date)
{
    int n = 0;

    vTaskSuspendAll();                  /* long: tasks held, interrupts left on */
    if (mem && prog == POTA_PROG_POTA && mem->lib_ok) {
        lib_sync(mem);
        if ((n = sbx_pota_count(mem->lib, date, ref)) < 0)
            n = 0;
    } else if (mem) {
        n = pota_count(&mem->list, prog, ref, date);
    }
    xTaskResumeAll();
    return n;
}

int pota_card_dupe(int prog, const struct pota_qso *q)
{
    int d = 0;

    if (prog != POTA_PROG_SOTA && same_station(q->call, station))
        return mem ? POTA_CARD_SELF : 0;   /* POTA: a station cannot work itself */
    vTaskSuspendAll();
    if (mem && prog == POTA_PROG_POTA && mem->lib_ok) {
        struct sbx_pota_qso l;

        lib_sync(mem);
        if (q->my_ref[0] && sbx_pota_set_parks(mem->lib, q->my_ref) >= 0) {
            lib_qso(&l, q, q->their_prog == POTA_PROG_POTA ? q->their_ref : "");
            d = sbx_pota_is_dupe(mem->lib, &l) == 1;
        }
    } else if (mem) {
        d = pota_is_dupe(&mem->list, prog, q);
    }
    xTaskResumeAll();
    return d;
}

void pota_card_park_ask(const char *list)
{
    taskENTER_CRITICAL();
    if (mem) {
        format(park_want, sizeof park_want, "%s", list ? list : "");
        park_asked = 1;
        mem->park_state = park_want[0] ? POTA_PARK_LOOKING : POTA_PARK_NONE;
        mem->park_n = 0;
        changed();
    }
    taskEXIT_CRITICAL();
}

int pota_card_park(int i, struct pota_park_name *out, int *err)
{
    int st;

    taskENTER_CRITICAL();
    st = mem ? mem->park_state : POTA_PARK_NONE;
    if (err)
        *err = mem ? mem->park_err : 0;
    if (mem && i >= 0 && i < mem->park_n && out)
        *out = mem->park[i];
    else if (out)
        memset(out, 0, sizeof *out);
    taskEXIT_CRITICAL();
    return st;
}

const char *pota_card_near_file(int prog)
{
    return prog == POTA_PROG_SOTA ? SDP_SUMMITS : prog == POTA_PROG_WWFF ? SDP_WWFFLIST : POTA_PARKS_FILE;
}

void pota_card_near_ask(int prog, int32_t lat_e6, int32_t lon_e6)
{
    taskENTER_CRITICAL();
    if (mem) {
        near_want.asked = 1;
        near_want.prog = prog;
        near_want.lat = lat_e6;
        near_want.lon = lon_e6;
        mem->near_state = POTA_NEAR_LOOKING;
        mem->near_n = mem->near_pct = 0;
        changed();
    }
    taskEXIT_CRITICAL();
}

int pota_card_near(int *n, int *percent)
{
    int st;

    taskENTER_CRITICAL();
    st = mem ? mem->near_state : POTA_NEAR_NONE;
    *n = mem ? mem->near_n : 0;
    *percent = mem ? mem->near_pct : 0;
    taskEXIT_CRITICAL();
    return st;
}

int pota_card_near_row(int i, struct park_near_row *out)
{
    int ok;

    taskENTER_CRITICAL();
    ok = mem && i >= 0 && i < mem->near_n;
    if (ok)
        *out = mem->near[i];
    taskEXIT_CRITICAL();
    return ok;
}

int pota_card_recent(int i, struct pota_qso *q)
{
    int ok;

    taskENTER_CRITICAL();
    ok = mem && i >= 0 && i < mem->list.n;
    if (ok)
        *q = mem->list.q[mem->list.n - 1 - i];
    taskEXIT_CRITICAL();
    return ok;
}

int pota_card_queue(const struct pota_selfspot *s)
{
    char line[96];
    int r = -1;

    if (pota_queue_line(line, sizeof line, s) < 0)
        return -1;
    taskENTER_CRITICAL();
    if (qpend_n < (int)(sizeof qpend / sizeof qpend[0])) {
        qpend[qpend_n++] = *s;
        changed();
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

void pota_card_spots_ask(int prog)
{
    taskENTER_CRITICAL();
    if (mem) {
        want_spots = prog;
        spots_state = POTA_SPOTS_READING;
        changed();
    }
    taskEXIT_CRITICAL();
}

int pota_card_spots(int *n, int *bad)
{
    int st;

    taskENTER_CRITICAL();
    *n = mem ? mem->spots.n : 0;
    *bad = mem ? mem->spots.bad : 0;
    st = mem ? spots_state : POTA_SPOTS_NONE;
    taskEXIT_CRITICAL();
    return st;
}

int pota_card_spot(int i, struct pota_spot *out)
{
    int ok;

    taskENTER_CRITICAL();
    ok = mem && i >= 0 && i < mem->spots.n;
    if (ok)
        *out = mem->spots.s[i];
    taskEXIT_CRITICAL();
    return ok;
}

uint32_t pota_card_seq(void)
{
    return seq;
}

void pota_card_note(char *out, int size)
{
    taskENTER_CRITICAL();
    format(out, size, "%s", note_text);
    taskEXIT_CRITICAL();
}

/* ---------------------------------------------------------- the card */

static uint16_t fat_date(uint32_t d)
{
    return (uint16_t)((d / 10000 - 1980) << 9 | (d / 100 % 100) << 5 | d % 100);
}

static uint16_t fat_time(uint32_t t)
{
    return (uint16_t)((t / 10000) << 11 | (t / 100 % 100) << 5 | t % 100 / 2);
}

/* the folder new files go to (SDP_POTA: \SHACKBOX\LOGS\POTA, else
 * \IC-705\POTA), made if need be (@date, @time for a new one); @date 0:
 * only a POTA folder looked for, in either place. 0 or an E_ code */
static int open_dir(uint32_t date, uint32_t time)
{
    uint32_t d;
    int r;

    if (!ic705_dir && card_open())
        return E_NOCARD;
    if (!ic705_dir)
        return E_NOCARD;
    if (dir && dir_of == ic705_dir)
        return 0;
    dir = 0;
    refs_date = 0;                      /* another card, maybe */
    if (!date) {
        r = sdp_new_dir(SDP_POTA, &d);
        return r == E_NOFILE ? sdp_old_dir(SDP_POTA, &d) : r;
    }
    if ((r = sdp_write_dir(SDP_POTA, fat_date(date), fat_time(time), &dir))) {
        dir = 0;
        return r;
    }
    dir_of = ic705_dir;
    return 0;
}

/* file @name's folder into *@in: where it is (0: \SHACKBOX's, else an
 * older card's \IC-705\POTA, so a day's log is not split), else where new
 * files go (E_NOFILE); or the card's E_ code. After open_dir with a date. */
static int where(const char *name, uint32_t *in)
{
    uint32_t cluster, size;
    int r = sdp_find(SDP_POTA, name, in, &cluster, &size);

    if (r == E_NOFILE)
        *in = dir;
    return r;
}

/* file @name of the POTA folder into a block from the heap (to free), at
 * most @max bytes read: its length into *@n; 0 none (*@why: POTA_SPOTS_*) */
static char *read_file(const char *name, uint32_t max, uint32_t *n, int *why)
{
    uint32_t in, cluster, size, room;
    char *b;

    *n = 0;
    *why = POTA_SPOTS_NOFILE;
    if (sdp_find(SDP_POTA, name, &in, &cluster, &size))  /* \SHACKBOX's, else \IC-705's */
        return 0;
    if (size > max) {
        LOGW("%s: %lu bytes, the first %lu read", name, (unsigned long)size, (unsigned long)max);
        size = max;
    }
    room = (size + 511) / 512 * 512;
    if (!room)
        room = 512;
    *why = POTA_SPOTS_NOMEM;
    if (!heap_room(room) || !(b = pvPortMalloc(room)))
        return 0;
    if (size && fat_load(cluster, size, (uint8_t *)b, room)) {
        vPortFree(b);
        *why = POTA_SPOTS_NOFILE;
        LOGW("%s: not read", name);
        return 0;
    }
    *n = size;
    return b;
}

/* the references of @date's activation files, from the first record of each */
static void refs_for(uint32_t date)
{
    char name[16];
    uint32_t n;
    int why;

    if (refs_date == date)
        return;
    refs_date = date;
    refs_n = 0;
    for (int k = 0; k < 26; k++) {
        char *b;
        struct pota_qso q;
        int at = 0;

        if (pota_file_name(name, sizeof name, date, k))
            break;
        if (!(b = read_file(name, 2048, &n, &why)))
            break;                      /* the files are made in order: none after the first missing */
        refs[k][0] = 0;
        if (pota_adif_next(b, (int)n, &at, &q))
            memcpy(refs[k], q.my_ref, sizeof refs[k]);
        vPortFree(b);
        refs_n = k + 1;
    }
}

/* the activation file's index for @ref on @date, a new one if need be; -1 none left */
static int ref_index(uint32_t date, const char *ref)
{
    refs_for(date);
    for (int k = 0; k < refs_n; k++)
        if (!strcmp(refs[k], ref))
            return k;
    if (refs_n >= 26)
        return -1;
    memcpy(refs[refs_n], ref, POTA_REF_MAX + 1);
    return refs_n++;
}

/* contact @q into its file: 0 or an E_ code */
static int write_one(const struct pota_qso *q, const char *my_call)
{
    char name[16], rec[POTA_ADIF_REC_MAX], at[32], path[48];
    uint32_t in, d;
    int k = -1, n, r;

    if ((r = open_dir(q->date, q->time)))
        return r;
    if (q->my_prog != POTA_PROG_NONE && q->my_ref[0] && (k = ref_index(q->date, q->my_ref)) < 0)
        return E_DIRFULL;
    if (pota_file_name(name, sizeof name, q->date, k))
        return E_UNUSABLE;
    if ((r = where(name, &in)) == E_NOFILE) {
        n = pota_adif_header(rec, sizeof rec);
        if (n > 0 && (r = fat_append(in, name, (const uint8_t *)rec, n, fat_date(q->date), fat_time(q->time))))
            return r;
    } else if (r) {
        return r;
    }
    n = pota_adif_record(rec, sizeof rec, q, my_call);
    if (n < 0)
        return E_UNUSABLE;
    if ((r = fat_append(in, name, (const uint8_t *)rec, n, fat_date(q->date), fat_time(q->time))))
        return r;
    LOGI("%s: %s logged", name, q->call);
    sdp_path(SDP_POTA, !sdp_new_dir(SDP_POTA, &d) && d == in ? SDP_AT_NEW : SDP_AT_OLD, at, sizeof at);
    format(path, sizeof path, "%s\\%s", at, name);
    note("%s logged to %s", q->call, path);
    return 0;
}

static int flush(void)
{
    for (;;) {
        struct pota_qso q;
        char call[POTA_CALL_MAX + 1];
        int r, have;

        taskENTER_CRITICAL();
        have = pend_n > 0 && !loading;
        if (have) {
            q = pend[0].q;
            memcpy(call, pend[0].my_call, sizeof call);
        }
        taskEXIT_CRITICAL();
        if (!have)
            return 0;
        if ((r = write_one(&q, call))) {
            note("Not written to the card (%s): kept, tried again%s", error_name(r), "");
            return r;
        }
        taskENTER_CRITICAL();
        pend_n--;
        memmove(&pend[0], &pend[1], pend_n * sizeof pend[0]);
        taskEXIT_CRITICAL();
    }
}

static int flush_queue(void)
{
    for (;;) {
        struct pota_selfspot s;
        char line[96];
        int n, r, have;

        taskENTER_CRITICAL();
        have = qpend_n > 0;
        if (have)
            s = qpend[0];
        taskEXIT_CRITICAL();
        if (!have)
            return 0;
        n = pota_queue_line(line, sizeof line, &s);
        if (n > 0) {
            uint32_t in;

            if ((r = open_dir(s.date, s.time)))
                return r;
            if ((r = where(POTA_QUEUE_FILE, &in)) && r != E_NOFILE)
                return r;
            if ((r = fat_append(in, POTA_QUEUE_FILE, (const uint8_t *)line, n, fat_date(s.date),
                                fat_time(s.time))))
                return r;
            note("Self-spot kept in %s. To send one now: DX CLUSTER%s", POTA_QUEUE_FILE, "");
        }
        taskENTER_CRITICAL();
        qpend_n--;
        memmove(&qpend[0], &qpend[1], qpend_n * sizeof qpend[0]);
        taskEXIT_CRITICAL();
    }
}

/* @date's files read into the page's list, a record at a time (no copy
 * of the list); the contacts not yet written added at the end. The page
 * closed meanwhile: the reading stops. */
static void load(uint32_t date)
{
    char name[16];
    uint32_t n, got = 0;
    int why, r, open;

    if ((r = open_dir(0, 0)) && r != E_NOFILE)
        note("No SD card: contacts kept in RAM only%s%s", "", "");  /* those waiting still listed */
    taskENTER_CRITICAL();
    open = mem != 0;
    if (open) {
        mem->list.n = 0;
        mem->list_gen++;
        loading = 1;
    }
    taskEXIT_CRITICAL();
    if (!open)
        return;
    refs_date = 0;
    if (!r) {
        refs_for(date);
        for (int k = -1; k < refs_n && open; k++) {
            char *b;
            int at = 0;
            struct pota_qso q;

            if (pota_file_name(name, sizeof name, date, k) || !(b = read_file(name, POTA_ADIF_FILE_MAX, &n, &why)))
                continue;
            while (open && pota_adif_next(b, (int)n, &at, &q)) {
                if (pota_qso_ok(&q))
                    continue;
                taskENTER_CRITICAL();
                open = mem != 0;
                if (open && !pota_log_add(&mem->list, &q))
                    got++;
                taskEXIT_CRITICAL();
            }
            vPortFree(b);
        }
    }
    taskENTER_CRITICAL();
    loading = 0;
    if (mem) {
        for (int i = 0; i < pend_n; i++)    /* not on the card yet */
            pota_log_add(&mem->list, &pend[i].q);
        mem->list_gen++;
    }
    changed();
    taskEXIT_CRITICAL();
    LOGI("%lu: %lu contacts read", (unsigned long)date, (unsigned long)got);
}

/* the park file read through the library's callback: a sector at a time */
struct park_job {
    struct fat_reader r;
    uint32_t at;                        /* the sector in sec: its offset, or ~0 */
    uint8_t sec[512], line[SBX_POTA_LINE_MAX];
    struct sbx_pota_park p;
};

static int park_read(void *ctx, uint32_t off, uint8_t *buf, uint32_t cap)
{
    struct park_job *j = ctx;
    uint32_t got = 0;

    while (got < cap && off + got < j->r.size) {
        uint32_t at = off + got, s = at / 512 * 512, n = 512 - (at - s);

        if (s != j->at) {               /* (fat_read_at: no bytes asked past the end) */
            if (fat_read_at(&j->r, s, j->sec, j->r.size - s < 512 ? j->r.size - s : 512))
                return -1;
            j->at = s;
        }
        if (n > cap - got)
            n = cap - got;
        if (n > j->r.size - at)
            n = j->r.size - at;
        memcpy(buf + got, j->sec + (at - s), n);
        got += n;
    }
    return (int)got;
}

/* the names of @list's parks from the park file */
static void park_names(const char *list)
{
    struct pota_park_name got[POTA_CARD_PARKS];
    char refs[POTA_CARD_PARKS][POTA_REF_MAX + 1];
    struct park_job *j = 0;
    uint32_t in, cluster, size;
    int n = pota_card_split(list, refs, POTA_CARD_PARKS), st = POTA_PARK_DONE, err = 0, k;

    memset(got, 0, sizeof got);
    if (n < 0)
        n = 0;
    if (open_dir(0, 0))
        st = ic705_dir ? POTA_PARK_NOFILE : POTA_PARK_NOCARD;
    else if (sdp_find(SDP_POTA, POTA_PARKS_FILE, &in, &cluster, &size))
        st = POTA_PARK_NOFILE;
    else if (!heap_room(sizeof *j) || !(j = pvPortMalloc(sizeof *j)))
        st = POTA_PARK_NOMEM;
    for (k = 0; j && k < n; k++) {
        int r;

        fat_reader_open(&j->r, cluster, size);
        j->at = ~0u;
        memcpy(got[k].ref, refs[k], sizeof got[k].ref);
        r = sbx_pota_park_find(park_read, j, size, j->line, sizeof j->line, refs[k], &j->p);
        if (r < 0) {
            st = POTA_PARK_BAD;
            err = r;
            LOGW("%s: %s not looked up (%d)", POTA_PARKS_FILE, refs[k], r);
            break;
        }
        got[k].found = r == 1;
        if (r == 1) {
            format(got[k].name, sizeof got[k].name, "%s", j->p.name);
            format(got[k].location, sizeof got[k].location, "%s", j->p.location);
            format(got[k].grid, sizeof got[k].grid, "%s", j->p.grid);
        }
    }
    vPortFree(j);
    taskENTER_CRITICAL();
    if (mem && !park_asked) {           /* still open, not asked again meanwhile */
        memcpy(mem->park, got, sizeof got);
        mem->park_n = n;
        mem->park_state = st;
        mem->park_err = err;
    }
    changed();
    taskEXIT_CRITICAL();
}

/* the nearest places: the list read NEAR_PART at a time, for NEAR_MS a turn */
#define NEAR_PART 8192
#define NEAR_MS   25
static struct near_job {
    uint8_t buf[NEAR_PART];             /* first: 8-byte aligned, for the card */
    struct fat_reader r;
    uint32_t at;
    struct park_near p;
} *near_job;

static void near_done(int st)
{
    taskENTER_CRITICAL();
    if (mem && !near_want.asked) {
        mem->near_state = st;
        if (near_job && st == POTA_NEAR_OK) {
            memcpy(mem->near, near_job->p.best, sizeof mem->near);
            mem->near_n = near_job->p.n;
        }
    }
    changed();
    taskEXIT_CRITICAL();
    vPortFree(near_job);
    near_job = 0;
}

static void near_begin(int prog, int32_t lat, int32_t lon)
{
    uint32_t in, cluster, size;

    vPortFree(near_job);                /* the one before, not finished */
    near_job = 0;
    if (open_dir(0, 0)) {
        near_done(ic705_dir ? POTA_NEAR_NOFILE : POTA_NEAR_NOCARD);
    } else if (sdp_find(SDP_POTA, pota_card_near_file(prog), &in, &cluster, &size)) {
        near_done(POTA_NEAR_NOFILE);
    } else if (!heap_room(sizeof *near_job) || !(near_job = pvPortMalloc(sizeof *near_job))) {
        near_done(POTA_NEAR_NOMEM);
    } else {
        fat_reader_open(&near_job->r, cluster, size);
        near_job->at = 0;
        park_near_start(&near_job->p, prog, lat, lon);
    }
}

static void near_step(void)
{
    TickType_t t0 = xTaskGetTickCount();
    struct near_job *j = near_job;
    int pct;

    if (!pota_card_is_open()) {         /* the page closed: no answer wanted */
        vPortFree(near_job);
        near_job = 0;
        return;
    }
    do {
        uint32_t n = j->r.size - j->at;

        if (n > NEAR_PART)
            n = NEAR_PART;
        if (n && fat_read_at(&j->r, j->at, j->buf, n)) {
            LOGW("%s: not read at %lu", pota_card_near_file(j->p.prog), (unsigned long)j->at);
            near_done(POTA_NEAR_BAD);
            return;
        }
        park_near_feed(&j->p, (const char *)j->buf, (int)n);
        j->at += n;
        if (j->at >= j->r.size) {
            park_near_end(&j->p);
            LOGI("%s: %lu places looked at", pota_card_near_file(j->p.prog), (unsigned long)j->p.rows);
            near_done(j->p.heading ? POTA_NEAR_OK : POTA_NEAR_BAD);
            return;
        }
    } while (xTaskGetTickCount() - t0 < pdMS_TO_TICKS(NEAR_MS));
    pct = (int)((uint64_t)j->at * 100 / j->r.size);
    taskENTER_CRITICAL();
    if (mem && mem->near_pct != pct) {
        mem->near_pct = pct;
        changed();
    }
    taskEXIT_CRITICAL();
}

static void read_spots(int prog)
{
    struct pota_spots *got = 0;
    uint32_t n;
    char *b = 0;
    int why = POTA_SPOTS_NOCARD, st;

    if (!heap_room(sizeof *got) || !(got = pvPortMalloc(sizeof *got)))
        st = POTA_SPOTS_NOMEM;
    else if (open_dir(0, 0))
        st = ic705_dir ? POTA_SPOTS_NOFILE : POTA_SPOTS_NOCARD;
    else if (!(b = read_file(prog == POTA_PROG_SOTA ? SDP_SOTASPOT : SDP_POTASPOT, POTA_SPOT_FILE_MAX,
                             &n, &why)))
        st = why;
    else
        st = POTA_SPOTS_OK;
    if (b) {
        pota_spot_parse(prog, b, (int)n, got);  /* outside the critical section: it may be long */
        vPortFree(b);
    }
    taskENTER_CRITICAL();
    if (mem && !want_spots) {           /* still open, the other list not asked meanwhile */
        if (got && st == POTA_SPOTS_OK)
            mem->spots = *got;
        else
            memset(&mem->spots, 0, sizeof mem->spots);
        spots_state = st;
    }
    changed();
    taskEXIT_CRITICAL();
    vPortFree(got);
}

void pota_card_poll(void)
{
    uint32_t date;
    int prog, park;
    char parks[POTA_REF_MAX + 1];
    int near_asked, near_prog;
    int32_t lat, lon;

    if (near_job)
        near_step();
    if (failed && xTaskGetTickCount() - failed_at < RETRY)
        return;
    failed = 0;
    if (flush() || flush_queue()) {
        failed = 1;
        failed_at = xTaskGetTickCount();
    }
    taskENTER_CRITICAL();
    date = want_date;
    want_date = 0;
    prog = want_spots;
    want_spots = 0;
    park = park_asked;
    park_asked = 0;
    memcpy(parks, park_want, sizeof parks);
    near_asked = near_want.asked;
    near_want.asked = 0;
    near_prog = near_want.prog;
    lat = near_want.lat;
    lon = near_want.lon;
    taskEXIT_CRITICAL();
    if (date)
        load(date);
    if (prog)
        read_spots(prog);
    if (park)
        park_names(parks);
    if (near_asked)
        near_begin(near_prog, lat, lon);
}
