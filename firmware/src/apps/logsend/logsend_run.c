/* LOG SEND's work of sending: see logsend_run.h */
#define LOG_TAG "logsend"
#include <stddef.h>
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "cert_store.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "sha256.h"
#include "log.h"
#include "log_locs.h"
#include "logsend_job.h"
#include "logsend_net.h"
#include "logsend_rows.h"
#include "logsend_rec.h"
#include "logsend_run.h"
#include "logsend_run_in.h"
#include "logsend_tq8.h"
#include "logsend_send.h"
#include "qso_resolve.h"
#include "sd_paths.h"
#include "settings.h"
#include "shackbox_logj.h"
#include "shackbox_tq8.h"
#include "timeset.h"

#define WIN       32768u                /* the log's window */
#define ROWS      (LS_PER_FILE * LS_FILES_MAX)
#define TQ8_MAX   65536u                /* a file */
#define BODY_MAX  (TQ8_MAX + 1024u)
#define REPLY_MAX 8192u
#define ADD_MAX   16384u                /* one append to LOG.STA: a file's 100 contacts, two lines each */

struct member { uint32_t id, sum; uint16_t rev; };
struct out {                            /* a file to go */
    char name[13];
    uint8_t hash[32];                   /* its SHA-256 as it was signed; 0: not known */
    int n;
    struct member of[LS_PER_FILE];
};

/* the app's own free RAM (app_kit_spans), lent once */
static struct {
    uint8_t *win, *tq8, *body, *reply, *add;
    struct ls_row *row;
    uint16_t *pick;
    sbx_tq8_item *item;
    struct ls_zones *zone;
    struct ls_sent *sent;
    uint32_t sents;
    struct qso_rslot *slot;
    uint32_t slots;
    int asked;
} m;

static struct ls_view view;
static struct ls_end end;
static struct ls_state state;
static struct ls_with with;
static int rows;
static uint32_t utc;
static int allowed;                     /* the switches */
static char picked[13];
static uint8_t der[CERT_DER_MAX];
static uint32_t der_n;

static struct {                         /* the secrets, all of them */
    char pass[LS_PASS_MAX];
    uint8_t key[LS_KEY_MAX];
} secret;
static volatile int has_secret;
static volatile int stop;
static volatile int phase;
static volatile uint32_t done, of;

const struct ls_view *ls_view(void) { return &view; }
const struct ls_end *ls_end(void) { return &end; }
int ls_run_secret(void) { return has_secret || ls_rec_secret(); }
void ls_run_stop(void) { stop = 1; }

void ls_progress(int *p, uint32_t *d, uint32_t *o)
{
    *d = done;
    *o = of;
    *p = phase == LSP_SEND && *d >= *o ? LSP_ANSWER : phase;
}

static void at(int p, uint32_t n)
{
    done = 0;
    of = n;
    phase = p;
}

void ls_run_with(uint32_t now, struct cert_date today, int on)
{
    utc = now;
    with.today = today;
    allowed = on;
    stop = 0;
    at(LSP_LOG, 0);
}

void ls_run_pick(const char *name)
{
    memcpy(picked, name, sizeof picked);
}

void ls_run_pass(const char *pass)
{
    int i;

    has_secret = 1;
    for (i = 0; i < LS_PASS_MAX - 1 && pass[i]; i++)
        secret.pass[i] = pass[i];
    secret.pass[i] = 0;
}

static void gone(void *p, uint32_t n)
{
    volatile uint8_t *b = p;

    while (n--)
        *b++ = 0;
}

void ls_run_wipe(void)
{
    gone(&secret, sizeof secret);
    has_secret = 0;
    ls_rec_wipe();
}

/* ---- the RAM ---- */

static uint8_t *cut(uint8_t **p, uint32_t *left, uint32_t n)
{
    uint8_t *r = *p;

    n = (n + 7u) & ~7u;
    if (*left < n)
        return 0;
    *p += n;
    *left -= n;
    return r;
}

static int memory(void)
{
    struct app_kit_span sp[6];
    uint8_t *p;
    uint32_t left, k;
    int n, best = -1;

    if (m.slots)
        return 0;
    if (m.asked)
        return -1;
    m.asked = 1;
    n = app_kit_spans(sp, 6);
    for (int i = 0; i < n; i++)
        if (best < 0 || sp[i].len > sp[best].len)
            best = i;
    if (best < 0)
        return -1;
    k = (uint32_t)(-(uintptr_t)sp[best].at & 31u);
    if (sp[best].len < k)
        return -1;
    p = sp[best].at + k;
    left = sp[best].len - k;
    m.win = cut(&p, &left, WIN + 512);
    m.tq8 = cut(&p, &left, TQ8_MAX + 512);
    m.body = cut(&p, &left, BODY_MAX);
    m.reply = cut(&p, &left, REPLY_MAX);
    m.add = cut(&p, &left, ADD_MAX);
    m.row = (struct ls_row *)cut(&p, &left, ROWS * sizeof *m.row);
    m.pick = (uint16_t *)cut(&p, &left, ROWS * sizeof *m.pick);
    m.item = (sbx_tq8_item *)cut(&p, &left, LS_PER_FILE * sizeof *m.item);
    m.zone = (struct ls_zones *)cut(&p, &left, LS_PER_FILE * sizeof *m.zone);
    k = left / 3;                       /* two parts for what was sent, one for what was edited */
    m.sents = 2 * k / sizeof *m.sent;
    m.sent = (struct ls_sent *)cut(&p, &left, m.sents * sizeof *m.sent);
    if (!m.sent || left / sizeof *m.slot < 64)
        return -1;                      /* asked for all of them: the first that failed left the rest 0 */
    m.slot = (struct qso_rslot *)p;
    m.slots = left / sizeof *m.slot;
    return m.win && m.tq8 && m.body && m.reply && m.add && m.row && m.pick && m.item && m.zone ? 0 : (m.slots = 0, -1);
}

/* ---- the card's pieces (the remote task) ---- */

static uint16_t fat_day(void)
{
    struct timeset_tm t;

    if (!utc)
        return 0x5D97;                  /* no clock: 2026-12-23 */
    timeset_civil(utc, &t);
    return (uint16_t)((t.year - 1980) << 9 | t.month << 5 | t.day);
}

struct book {                           /* one of BOOK's files, read */
    const char *name;
    struct fat_reader rd;
    uint32_t size, off, n;
    uint8_t *to;
    int r;                              /* E_NOFILE none, 0 there */
};

static void c_open(void *arg)
{
    struct book *b = arg;
    uint32_t dir, cl;

    b->size = 0;
    if (!(b->r = sdp_find(SDP_BOOK, b->name, &dir, &cl, &b->size)) && b->size)
        fat_reader_open(&b->rd, cl, b->size);
}

static void c_read(void *arg)
{
    struct book *b = arg;

    b->r = fat_read_at(&b->rd, b->off, b->to, b->n);
}

static int book_open(struct book *b, const char *name)
{
    b->name = name;
    b->r = -1;
    if (ls_on_card(c_open, b))
        return -1;
    return b->r;
}

static int book_read(void *user, uint32_t off, uint8_t *to, uint32_t n)
{
    struct book *b = user;

    b->off = off;
    b->to = to;
    b->n = n;
    b->r = -1;
    if (ls_on_card(c_read, b))
        return -1;
    return b->r;
}

/* the certificates and the places */
static void c_with(void *arg)
{
    struct cert_io io;
    int e;

    cert_store_card_io(&io);
    cert_store_tidy(&io);
    *(int *)arg = logsend_certs(&io, with.cert, with.used, with.has_der, &e) < 0;
    with.locs = log_locs_load(with.loc);
    if (with.locs < 0) {
        with.locs = 0;
        *(int *)arg = 1;
    }
}

/* @m.add's @n bytes onto LOG.STA in one append: there whole, or not at all */
static uint32_t added;                  /* what of m.add went onto the card at the last one */
static void c_append(void *arg)
{
    static uint8_t last[512] __attribute__((aligned(4)));
    uint32_t dir, cl, size = 0, n = *(uint32_t *)arg;
    int r;

    *(uint32_t *)arg = 1;               /* not done */
    r = sdp_find(SDP_BOOK, BOOK_STA_FILE, &dir, &cl, &size);
    if (r == E_NOFILE)
        r = sdp_write_dir(SDP_BOOK, fat_day(), 0, &dir);
    if (r)
        return;
    if (size) {                         /* a line another program left without its end */
        struct fat_reader rd;
        uint32_t off = (size - 1) & ~511u;

        fat_reader_open(&rd, cl, size);
        if (fat_read_at(&rd, off, last, size - off))
            return;
        if (last[(size - 1) & 511] != '\n') {
            if (n + 1 > ADD_MAX)
                return;
            memmove(m.add + 1, m.add, n);
            m.add[0] = '\n';
            n++;
        }
    }
    if (!fat_append(dir, BOOK_STA_FILE, m.add, n, fat_day(), 0)) {
        added = n;
        *(uint32_t *)arg = 0;
    }
}

/* what is on the card now is in @state too, read the same way */
static int append(uint32_t n)
{
    struct ls_sta_line l;

    if (ls_on_card(c_append, &n) || n)
        return -1;
    for (uint32_t i = 0, from = 0; i < added; i++)
        if (m.add[i] == '\n') {
            if (logsend_sta_line(m.add + from, i + 1 - from, &l))
                ls_state_line(&state, &l);
            from = i + 1;
        }
    return 0;
}

/* \SHACKBOX\LOGS\TQ8: the signed files, as they were sent */
static int tq8_dir(int make, uint32_t *dir)
{
    uint32_t logs, size;
    int r;

    if (make) {
        if ((r = sdp_write_dir(SDP_LOGS, fat_day(), 0, &logs)))
            return r;
        return fat_mkdir_n(logs, SDP_D_TQ8, 256, fat_day(), 0, dir);
    }
    if ((r = sdp_new_dir(SDP_LOGS, &logs)) && (r = sdp_old_dir(SDP_LOGS, &logs)))
        return r;
    return fat_find_in(logs, SDP_D_TQ8, 1, dir, &size);
}

struct file { char *name; uint32_t n; int r; };

/* @m.tq8's @n bytes as a new file of today: its name into @name */
static void c_new(void *arg)
{
    struct file *f = arg;
    struct timeset_tm t;
    uint32_t dir, cl, size, day;

    timeset_civil(utc, &t);
    day = (uint32_t)(t.year * 10000 + t.month * 100 + t.day);
    f->r = LSE_CARD;
    if (tq8_dir(1, &dir))
        return;
    for (int k = 0; k < LS_DAY_FILES; k++) {
        ls_file_name(f->name, day, k);
        if (view.test)
            f->name[0] = 'X';           /* no name of a file that may go */
        if (ls_state_file(&state, f->name))
            continue;                   /* sent, and deleted since: its name stays its own */
        switch (fat_find_in(dir, f->name, 0, &cl, &size)) {
        case 0:
            continue;
        case E_NOFILE:
            if (!fat_done(fat_write(dir, f->name, m.tq8, f->n, fat_day(), 0)))
                f->r = 0;
            return;
        default:
            return;
        }
    }
    f->r = LSE_DAY;
}

static void c_load(void *arg)
{
    struct file *f = arg;
    uint32_t dir, cl;
    int r;

    f->n = 0;
    if (!(r = tq8_dir(0, &dir)) && !(r = fat_find_in(dir, f->name, 0, &cl, &f->n)))
        r = !f->n || f->n > TQ8_MAX ? E_NOFILE : fat_load(cl, f->n, m.tq8, TQ8_MAX + 512);
    f->r = r == E_NOFILE ? LSE_GONE : r ? LSE_CARD : 0;
}

struct key { int slot; uint8_t sealed[2048]; uint32_t n; int r; };
static void c_key(void *arg)
{
    struct key *k = arg;
    struct cert_io io;

    cert_store_card_io(&io);
    k->r = cert_store_card_key(k->slot, k->sealed, sizeof k->sealed, &k->n) ||
           cert_store_read_der(&io, k->slot, der, sizeof der, &der_n) != CERT_IO_OK;
}

/* ---- the look through the log ---- */

/* each whole line of LOG.STA to @fn: 0; -1 the card, or stopped */
static int sta_lines(void (*fn)(const struct ls_sta_line *l, void *ctx), void *ctx)
{
    struct book b;
    char line[LS_STA_LINE];
    uint32_t n = 0;
    struct ls_sta_line l;
    int r = book_open(&b, BOOK_STA_FILE), at_line = 0;

    if (r)
        return r == E_NOFILE ? 0 : -1;
    for (uint32_t off = 0; off < b.size; off += WIN) {
        uint32_t k = b.size - off < WIN ? b.size - off : WIN;

        if (stop || book_read(&b, off, m.win, k))
            return -1;
        for (uint32_t i = 0; i < k; i++) {
            if (m.win[i] != '\n') {
                if (n < sizeof line)
                    line[n] = (char)m.win[i];
                n++;
                continue;
            }
            if (n < sizeof line && logsend_sta_line((const uint8_t *)line, n, &l))
                fn(&l, ctx);
            n = 0;
            at_line++;
        }
    }
    return 0;
}

static void on_sta(const struct ls_sta_line *l, void *ctx)
{
    ls_state_line(ctx, l);
}

static void listed(const struct ls_row *r, uint8_t why)
{
    int i = view.listed;

    if (i >= LS_HELD_MAX) {             /* the newest are the ones to look at */
        memmove(&view.list[0], &view.list[1], (LS_HELD_MAX - 1) * sizeof view.list[0]);
        i = LS_HELD_MAX - 1;
    } else {
        view.listed++;
    }
    memcpy(view.list[i].call, r->call, sizeof view.list[i].call);
    memcpy(view.list[i].date, r->date, sizeof view.list[i].date);
    view.list[i].why = why;
}

static void on_record(const uint8_t *rec, uint32_t n, void *user)
{
    const struct ls_sent *was;
    struct ls_row r;
    uint32_t id = 0, rev = 0;

    (void)user;
    if (qso_rec_id(rec, n, &id, &rev, 0) && (was = ls_state_of(&state, id)) != 0) {
        if (was->state == LSQ_SENT || was->state == LSQ_SIGNED) {
            was->state == LSQ_SENT ? view.doubt++ : view.signed_++;
            return;
        }
        if (was->state == LSQ_BYHAND && rev <= was->rev) {
            view.byhand++;
            return;
        }
        if ((was->state == LSQ_DONE || was->state == LSQ_CONFIRMED) && rev <= was->rev) {
            view.taken++;                  /* most of a long log: no more to work out */
            return;
        }
    } else {
        was = 0;
    }
    if (!ls_row_from(rec, n, &with, &r))
        return;
    if (!ls_state_new(was, r.rev, r.sum)) {
        if (was->state == LSQ_REFUSED) {
            view.refused++;
            listed(&r, LS_WHY_REFUSED);
        } else if (was->state == LSQ_BYHAND) {
            view.byhand++;
        } else {
            view.taken++;
        }
        return;
    }
    if (r.why) {
        view.held++;
        listed(&r, r.why);
        return;
    }
    if (view.test && r.slot != view.slot && with.cert[r.slot].f.issuer_is_arrl) {
        view.others = view.waiting;     /* a real one before a test one, whichever contact came first */
        view.slot = -1;
        rows = 0;
    }
    if (view.slot < 0) {
        view.slot = r.slot;
        view.test = !with.cert[r.slot].f.issuer_is_arrl;
        memcpy(view.call, with.cert[r.slot].f.call, sizeof view.call - 1);
        view.call[sizeof view.call - 1] = 0;
    }
    if (r.slot != view.slot)
        view.others++;
    view.waiting++;
    if (rows < ROWS && r.slot == view.slot)
        m.row[rows++] = r;              /* more than one press takes stay for the next */
}

/* a file with no answer: 1 it may go again now, 0 not yet or not by itself */
static int due(const struct ls_sta_file *f)
{
    uint32_t t = timeset_unix_of((int)(f->date / 10000), (int)(f->date / 100 % 100), (int)(f->date % 100),
                                 (int)(f->time / 10000), (int)(f->time / 100 % 100), (int)(f->time % 100));

    if (f->state == LSF_AGAIN)
        return 1;
    return f->state == LSF_SENT && f->tries < 2 && utc >= t + LS_AGAIN_S;
}

/* how the files stand, for the page */
static void files(void)
{
    view.due = view.later = view.signed_files = view.files = 0;
    for (int i = 0; i < state.files; i++) {
        const struct ls_sta_file *f = &state.file[i];

        if (!ls_file_open(f))
            continue;
        if (f->state == LSF_SIGNED)
            view.signed_files++;
        else
            due(f) ? view.due++ : view.later++;
        memcpy(view.file[view.files].name, f->name, sizeof f->name);
        view.file[view.files].n = f->n;
        view.file[view.files++].sent = f->state != LSF_SIGNED;
    }
}

/* which of them are not on the card any more */
static void c_there(void *arg)
{
    uint32_t dir, cl, size;
    int r = tq8_dir(0, &dir);

    (void)arg;
    for (int i = 0; i < view.files; i++)
        view.file[i].gone = r == E_NOFILE || (!r && fat_find_in(dir, view.file[i].name, 0, &cl, &size) == E_NOFILE);
}

/* each contact of the log as it is now to @fn: LSV_READY, or why not */
static int log_through(void (*fn)(const uint8_t *rec, uint32_t n, void *user))
{
    static const enum qso_rpass pass[2] = { QSO_R_REVISED, QSO_R_EMIT };
    struct qso_rstream t;
    struct book b;
    int r;

    if ((r = book_open(&b, BOOK_LOG_FILE)))
        return r == E_NOFILE ? LSV_NO_LOG : LSV_CARD;
    if (!b.size)
        return LSV_NO_LOG;
    at(LSP_LOG, b.size / 512);
    memset(m.slot, 0, m.slots * sizeof *m.slot);
    for (int p = 0; p < 2; p++) {
        qso_rslv_start(&t, 0);
        do {
            if (stop)
                return LSV_STOPPED;
            r = qso_rslv_step(&t, &b, book_read, b.size, m.win, WIN, m.slot, m.slots, pass[p], fn, 0);
            done = (t.pos + (p ? b.size : 0)) / 1024;
        } while (r == 1);
        if (r < 0)
            return LSV_CARD;
        if (t.flag & QSO_R_FULL)
            return LSV_NO_MEM;          /* an older revision could be taken for the last */
    }
    return LSV_READY;
}

static int look(void)
{
    char call[sizeof ((struct settings *)0)->ft8_call];
    int bad = 1;

    memset(&view, 0, sizeof view);
    view.slot = -1;
    rows = 0;
    if (memory())
        return LSV_NO_MEM;
    if (ls_on_card(c_with, &bad) || bad)
        return LSV_CARD;
    SETTINGS_FIELD(ft8_call, &call);
    memset(with.station, 0, sizeof with.station);
    memcpy(with.station, call, sizeof call < sizeof with.station ? sizeof call : sizeof with.station - 1);
    ls_state_start(&state, m.sent, m.sents);
    if (sta_lines(on_sta, &state))
        return stop ? LSV_STOPPED : LSV_CARD;
    if (state.full)
        return LSV_NO_MEM;              /* what was sent is not all known: nothing may go */
    files();
    if (view.files && ls_on_card(c_there, 0))
        return LSV_CARD;
    return log_through(on_record);
}

void ls_run_look(void)
{
    int s = look();

    if (s != LSV_READY) {               /* nothing half looked at may be sent */
        rows = 0;
        view.waiting = view.others = 0;
        view.slot = -1;
    }
    view.state = s;
}

/* ---- the signing ---- */

static int go_on(void *ctx, int n)
{
    done = *(uint32_t *)ctx + (uint32_t)n;
    return !stop;
}

/* ... in the passphrase's sums */
static int opening(void *ctx, int n)
{
    (void)ctx, (void)n;
    return !stop;
}

static void stamp(struct ls_sta_file *f)
{
    struct timeset_tm t;

    timeset_civil(utc, &t);
    f->date = (uint32_t)(t.year * 10000 + t.month * 100 + t.day);
    f->time = (uint32_t)(t.hh * 10000 + t.mm * 100 + t.ss);
}

/* is what was read into @m.tq8 what this radio signed? */
static int as_signed(const struct out *o, uint32_t n)
{
    uint8_t is[32];

    sha256(m.tq8, n, is);
    return !memcmp(is, o->hash, sizeof is);
}

/* contacts of @m.pick the library did not sign, on the list of the
 * refused: they would be tried at every press */
static int not_signed(const int32_t *how, const uint16_t *pick, int n)
{
    uint32_t len = 0;

    for (int i = 0; i < n; i++)
        if (how[i]) {
            const struct ls_row *r = &m.row[pick[i]];
            struct ls_sta_rec s = { r->id, r->rev, LSVC_LOTW, LSQ_REFUSED, 0 };
            struct ls_sta_file f;
            char why[40];

            stamp(&f);
            s.date = f.date;
            format(why, sizeof why, "not signed by the radio: %ld", (long)how[i]);
            if (logsend_sta_append(m.add, ADD_MAX, &len, &s, why) ||
                logsend_sta_sum(m.add, ADD_MAX, &len, r->id, r->rev, r->sum))
                return -1;
        }
    return len ? append(len) : 0;
}

/* @o's file's sum and its contacts SIGNED, and the file's line after them,
 * in one append */
static int signed_down(const struct out *o)
{
    struct ls_sta_file f = { .state = LSF_SIGNED };
    uint32_t len = 0;

    memcpy(f.name, o->name, sizeof f.name);
    stamp(&f);
    if (logsend_sta_hash(m.add, ADD_MAX, &len, o->name, o->hash))
        return -1;
    for (int i = 0; i < o->n; i++)
        if (logsend_sta_own(m.add, ADD_MAX, &len, o->of[i].id, o->of[i].rev, LSQ_SIGNED, o->of[i].sum))
            return -1;
    return logsend_sta_file(m.add, ADD_MAX, &len, &f) || append(len) ? -1 : 0;
}

static int sign(void)
{
    static const char ident[] = "ShackBox Lib: V1.0 Config: V0.0 AllowDupes: false Source: ADIF 3.1.8 Writer: ShackBox";
    static struct key k;
    int32_t how[LS_PER_FILE];
    int n, key_n, r, open = 0;

    if (memory())
        return LSE_CARD;
    at(LSP_OPEN, 0);
    k.slot = view.slot;
    if (k.slot < 0 || !rows || !utc)
        return LSE_KEY;
    if (ls_on_card(c_key, &k) || k.r)
        return LSE_CARD;
    if (!logsend_rec_true(&with.cert[k.slot], der, der_n))
        return LSE_KEY;                 /* not the one that was looked at: view.test is that one's */
    if (stop)
        return LSE_STOPPED;
    for (int i = 0; i < state.files; i++)
        open += ls_file_open(&state.file[i]);
    if (open >= LS_FILES && !view.test)
        return LSE_FULL;
    key_n = sbx_tq8_open_seal(k.sealed, (int)k.n, (const uint8_t *)secret.pass, (int)strlen(secret.pass), secret.key,
                              sizeof secret.key, opening, 0);
    gone(secret.pass, sizeof secret.pass);
    if (key_n == SBX_TQ8_STOPPED)
        return LSE_STOPPED;
    if (key_n <= 0)
        return LSE_PASS;
    at(LSP_SIGN, (uint32_t)rows);
    for (int from = 0; from < rows; from += n) {
        static struct out o;
        uint32_t before = (uint32_t)from;
        struct file f = { o.name, 0, 0 };
        int len = 0;

        if (open >= LS_FILES && !view.test)
            break;                      /* the rest wait until some of them went */
        n = rows - from < LS_PER_FILE ? rows - from : LS_PER_FILE;
        for (int i = 0; i < n; i++) {
            const struct ls_row *q = &m.row[from + i];

            m.pick[from + i] = (uint16_t)(from + i);
            ls_item(q, &with.loc[q->loc], with.cert[k.slot].f.dxcc, &m.zone[i], &m.item[i]);
        }
        r = sbx_tq8_build_lotw(secret.key, key_n, der, (int)der_n, (const uint8_t *)ident, sizeof ident - 1, m.item, n,
                               how, m.tq8, TQ8_MAX, &len, go_on, &before);
        if (r == SBX_TQ8_STOPPED)
            return LSE_STOPPED;
        if (r < 0) {
            LOGW("not signed: %d", r);
            return LSE_KEY;
        }
        if (r < n && !view.test && not_signed(how, &m.pick[from], n))
            return LSE_CARD;
        if (!r)
            continue;
        f.n = (uint32_t)len;
        sha256(m.tq8, f.n, o.hash);
        if (ls_on_card(c_new, &f))
            return LSE_CARD;
        if (f.r)
            return f.r;
        /* the card may have said yes to something else: read back */
        if (ls_on_card(c_load, &f) || f.r || !as_signed(&o, f.n)) {
            LOGW("%s: not on the card as it was signed", o.name);
            return LSE_CARD;
        }
        o.n = 0;
        for (int i = 0; i < n; i++)
            if (!how[i]) {
                const struct ls_row *q = &m.row[from + i];

                o.of[o.n++] = (struct member){ q->id, q->sum, q->rev };
            }
        /* from here on they are never signed again, whatever comes; cut
         * before, the file is one nobody knows, and they still wait. A test
         * certificate's stays one nobody knows: only what LOG.STA has is
         * ever sent */
        if (!view.test && signed_down(&o))
            return LSE_CARD;
        if (!end.files++)
            memcpy(end.file, o.name, sizeof end.file);
        end.signed_ += o.n;
        open++;
    }
    return view.test ? LSE_TEST : LSE_SIGNED;
}

void ls_run_sign(void)
{
    memset(&end, 0, sizeof end);
    end.why = sign();
    ls_run_wipe();                      /* before a single byte goes anywhere */
    if (end.files) {                    /* what is left to sign, only a look at the log can say */
        rows = 0;
        view.waiting = 0;
    }
    files();
}

/* ---- the sending ---- */

struct going {
    const struct out *o;
    int first;                          /* 1: its contacts are not in LOG.STA yet */
    struct ls_sta_file f;
};

/* the contacts of @o in state @st, and the file's line after them, in one
 * append */
static int put_down(const struct out *o, int n, int st, const struct ls_sta_file *f)
{
    uint32_t len = 0;

    for (int i = 0; i < n; i++) {
        struct ls_sta_rec r = { o->of[i].id, o->of[i].rev, LSVC_LOTW, (uint8_t)st, f->date };

        if (logsend_sta_append(m.add, ADD_MAX, &len, &r, "") ||
            (st == LSQ_SENT && logsend_sta_sum(m.add, ADD_MAX, &len, r.id, r.rev, o->of[i].sum)))
            return -1;
    }
    return logsend_sta_file(m.add, ADD_MAX, &len, f) || append(len) ? -1 : 0;
}

/* the link is there, nothing sent: written down first */
static int begin(void *ctx)
{
    struct going *g = ctx;

    g->f.state = LSF_SENT;
    g->f.tries++;
    g->f.words[0] = 0;
    if (put_down(g->o, g->first ? g->o->n : 0, LSQ_SENT, &g->f))
        return -1;
    end.file[0] = 0;
    phase = LSP_SEND;
    return 0;
}

/* who the certificate in the file in @m.tq8 is from, whatever the card says
 * now of the one it was signed with: 0 the ARRL, or why it does not go */
static int its_cert(uint32_t n)
{
    int k = sbx_tq8_file_cert(m.tq8, (int)n, m.body, BODY_MAX, der, sizeof der);

    return k <= 0 ? LSE_CHANGED : logsend_der_arrl(der, (uint32_t)k) ? 0 : LSE_TEST_FILE;
}

/* one file: 0 LoTW took it, or an LSE_ */
static int send_file(const struct out *o, int first, int tries)
{
    static uint8_t reply_words[72];
    struct going g = { o, first, { .tries = (uint8_t)tries } };
    struct file f = { (char *)o->name, 0, 0 };
    char bnd[40], type[80];
    struct ls_post p;
    uint32_t n = 0;
    int r, len, w = 0, status = 0;

    memcpy(g.f.name, o->name, sizeof g.f.name);
    stamp(&g.f);
    if (ls_on_card(c_load, &f))
        return LSE_CARD;
    if (!f.r && !as_signed(o, f.n))     /* (none known reads as zeros: no file's) */
        f.r = LSE_CHANGED;
    if (!f.r)
        f.r = its_cert(f.n);
    if (first || f.r == LSE_GONE || f.r == LSE_CHANGED || f.r == LSE_TEST_FILE)
        memcpy(end.file, o->name, sizeof end.file);
    if (f.r)
        return f.r;
    /* no part of the file reads as the line between the parts: its own sum is in it */
    len = format(bnd, sizeof bnd, "ShackBox%08lx%08lx", (unsigned long)sbx_logj_crc32(m.tq8, f.n), (unsigned long)utc);
    r = sbx_tq8_content_type((const uint8_t *)bnd, len, (uint8_t *)type, sizeof type - 1);
    if (r <= 0)
        return LSE_CARD;
    type[r] = 0;
    len = sbx_tq8_multipart((const uint8_t *)bnd, len, (const uint8_t *)o->name, (int)strlen(o->name), m.tq8, (int)f.n,
                            m.body, BODY_MAX);
    if (len <= 0)
        return LSE_CARD;
    at(LSP_LINK, (uint32_t)len);
    p = (struct ls_post){ .type = type, .body = m.body, .len = (uint32_t)len, .utc = utc, .begin = begin, .ctx = &g,
                          .stop = &stop, .sent = &done };
    r = ls_net_post(&p, m.reply, REPLY_MAX, &n);
    end.link = *ls_net_link();
    switch (r) {
    case LSN_ANSWER:    break;
    case LSN_STOPPED:   return LSE_STOPPED;
    case LSN_NOT_CHECKED: return LSE_NOT_CHECKED;
    case LSN_NOT_BEGUN: return LSE_CARD;
    case LSN_NO_NET:    return LSE_NO_NET;
    default:            return LSE_DOUBT;
    }
    /* a yes or a no only in a page the server says is one: "200" */
    status = n > 13 && !memcmp(m.reply, "HTTP/1.", 7) && !memcmp(m.reply + 8, " 200", 4) && m.reply[12] <= ' ' ?
             sbx_tq8_upload_reply(m.reply, (int)n, reply_words, sizeof reply_words, &w) : SBX_TQ8_UPL_NONE;
    for (int i = 0; i < (int)sizeof end.words - 1 && i < w; i++)
        end.words[i] = reply_words[i] >= ' ' && reply_words[i] <= '~' ? (char)reply_words[i] : ' ';
    if (status != SBX_TQ8_UPL_ACCEPTED && status != SBX_TQ8_UPL_REJECTED) {
        /* a page of something else: the file may be there or not. Its first line says what */
        for (int i = 0; i < (int)sizeof end.words - 1 && i < (int)n && m.reply[i] >= ' ' && m.reply[i] <= '~'; i++)
            end.words[i] = (char)m.reply[i];
        return LSE_DOUBT;
    }
    memcpy(g.f.words, end.words, sizeof g.f.words);
    g.f.state = status == SBX_TQ8_UPL_ACCEPTED ? LSF_ACCEPTED : LSF_REJECTED;
    if (put_down(o, o->n, status == SBX_TQ8_UPL_ACCEPTED ? LSQ_DONE : LSQ_REFUSED, &g.f)) {
        LOGW("%s: the answer came, but the card did not take it", o->name);
        return status == SBX_TQ8_UPL_ACCEPTED ? LSE_CARD : LSE_REFUSED;
    }
    if (status == SBX_TQ8_UPL_REJECTED)
        return LSE_REFUSED;
    end.taken += o->n;
    return 0;
}

/* the contacts of file @name: the SIGNED or SENT lines just before its own */
struct members {
    const char *name;
    struct out *o;
    struct member run[LS_PER_FILE];
    int n;
    char kind;                          /* of the lines in @run: a file's are all of one */
};
static void on_member(const struct ls_sta_line *l, void *ctx)
{
    struct members *c = ctx;

    if ((l->kind == 'S' && l->r.svc == LSVC_LOTW && l->r.state == LSQ_SENT) ||
        (l->kind == 'G' && l->r.state == LSQ_SIGNED)) {
        if (c->kind != l->kind)
            c->n = 0;
        c->kind = l->kind;
        if (c->n < LS_PER_FILE)
            c->run[c->n++] = (struct member){ l->r.id, l->sum, l->r.rev };
        return;
    }
    if (l->kind == 'F') {
        if (!strcmp(l->f.name, c->name))
            memcpy(c->o->hash, l->hash, sizeof c->o->hash);
        return;
    }
    if (l->kind == 'K') {               /* of the SENT line before it */
        if (c->n && c->kind == 'S' && c->run[c->n - 1].id == l->r.id)
            c->run[c->n - 1].sum = l->sum;
        return;
    }
    if (l->kind == 'B' && l->f.state == (c->kind == 'S' ? LSF_SENT : LSF_SIGNED) && c->n && !strcmp(l->f.name, c->name)) {
        memcpy(c->o->of, c->run, sizeof c->run);
        c->o->n = c->n;
    }
    c->n = 0;
}

static int members(const char *name, struct out *o)
{
    static struct members c;

    memset(&c, 0, sizeof c);
    c.name = name;
    c.o = o;
    memset(o, 0, sizeof *o);
    memcpy(o->name, name, sizeof o->name);
    return sta_lines(on_member, &c) || !o->n ? -1 : 0;
}

/* file @f of @state's, whatever its line says now: 0, or an LSE_ */
static int go(const struct ls_sta_file *f)
{
    static struct out o;

    if (stop)
        return LSE_STOPPED;
    if (members(f->name, &o))
        return LSE_CARD;
    return send_file(&o, f->state == LSF_SIGNED, f->tries);
}

/* the switches and the clock: 0, or why nothing is even opened */
static int may(void)
{
    if (memory())
        return LSE_CARD;
    if (!allowed)
        return LSE_OFF;
    return utc ? 0 : LSE_NO_NET;
}

static int send(void)
{
    uint8_t want[LS_FILES];             /* as things are now: each file once a press, whatever comes of it */
    int n = state.files, r = may();
    char gone_[13] = "";
    int why = LSE_DONE;

    if (r)
        return r;
    for (int i = 0; i < n; i++)
        want[i] = state.file[i].state == LSF_SIGNED || due(&state.file[i]);
    for (int i = 0; i < n; i++)
        if (want[i] && (r = go(&state.file[i]))) {
            if (r != LSE_GONE && r != LSE_CHANGED && r != LSE_TEST_FILE)
                return r;               /* one that did not go stays, for the next press */
            why = r;
            memcpy(gone_, end.file, sizeof gone_);      /* said at the end: the others go all the same */
        }
    memcpy(end.file, gone_, sizeof end.file);
    return why;
}

void ls_run_send(void)
{
    memset(&end, 0, sizeof end);
    end.why = send();
    files();
}

/* ---- CHECK LINK ---- */

static char link_line[200];
const char *ls_run_link_line(void) { return link_line; }

void ls_run_link(void)
{
    static const char *const why[] = {
        "", "no network", "the server's name was not found", "no connection", "it took too long", "no memory",
        "the module has no root certificate to check it by", "the module can not read our root certificate",
        "our root certificate is not in the module's own list of known roots (its catalog)",
        "the server's certificate is not signed by our root", "a certificate's dates do not fit the clock",
        "the certificate is for another name", "a certificate was revoked", "the TLS connection failed",
    };
    static const char *const roots[] = { "OFF", "ON", "ON, but not on the module" };
    char t[sizeof link_line];
    const struct ls_link *l = &end.link;
    int r;

    memset(&end, 0, sizeof end);
    at(LSP_LINK, 0);
    r = utc ? ls_net_check(utc, &stop) : LSN_NO_NET;
    end.link = *ls_net_link();
    end.why = r == LSN_ANSWER ? LSE_LINK : r == LSN_STOPPED ? LSE_STOPPED : LSE_NO_LINK;
    if (r == LSN_ANSWER)
        format(t, sizeof t, "YES, " LS_HOST " was checked, %s; nothing sent. Root certificates %s",
               l->ours ? "by our root certificate" : "by the module alone", roots[l->roots]);
    else if (r == LSN_STOPPED)
        format(t, sizeof t, "stopped");
    else
        format(t, sizeof t, "NO, %s (module error %d); nothing sent. Root certificates %s", why[l->why], l->err, roots[l->roots]);
    if (r == LSN_ANSWER)
        LOGI("check link: %s", t);
    else
        LOGW("check link: %s", t);
    taskENTER_CRITICAL();
    memcpy(link_line, t, sizeof link_line);
    taskEXIT_CRITICAL();
}

/* ---- one file, as the operator says ---- */

static struct ls_sta_file *the_picked(void)
{
    struct ls_sta_file *f = ls_state_file(&state, picked);

    return f && ls_file_open(f) ? f : 0;
}

void ls_run_one(void)
{
    const struct ls_sta_file *f = the_picked();

    memset(&end, 0, sizeof end);
    if (!(end.why = may()))
        end.why = !f ? LSE_CARD : (end.why = go(f)) ? end.why : LSE_DONE;
    files();
}

static int mark(void)
{
    static struct out o;
    struct ls_sta_file *was = the_picked(), f;
    uint32_t len = 0;

    if (memory() || !was)
        return LSE_CARD;
    f = *was;
    if (members(f.name, &o))
        return LSE_CARD;
    if (utc)
        stamp(&f);
    f.state = LSF_BYHAND;
    f.words[0] = 0;
    /* SENT for the rest of the radio, and that it was not this radio */
    for (int i = 0; i < o.n; i++) {
        struct ls_sta_rec r = { o.of[i].id, o.of[i].rev, LSVC_LOTW, LSQ_SENT, f.date };

        if (logsend_sta_append(m.add, ADD_MAX, &len, &r, "") ||
            logsend_sta_own(m.add, ADD_MAX, &len, r.id, r.rev, LSQ_BYHAND, o.of[i].sum))
            return LSE_CARD;
    }
    return logsend_sta_file(m.add, ADD_MAX, &len, &f) || append(len) ? LSE_CARD : LSE_MARKED;
}

void ls_run_mark(void)
{
    memset(&end, 0, sizeof end);
    end.why = mark();
    files();
}

static int anew(void)
{
    static struct out o;
    struct ls_sta_file *was = the_picked(), f;
    struct file there = { picked, 0, 0 };

    if (memory() || !was || members(was->name, &o) || ls_on_card(c_load, &there) || there.r != LSE_GONE)
        return LSE_CARD;
    f = *was;
    f.state = LSF_REJECTED;             /* as in again(): settled, and its name never used again */
    f.words[0] = 0;
    return put_down(&o, o.n, LSQ_WAITING, &f) ? LSE_CARD : LSE_ANEW;
}

void ls_run_anew(void)
{
    memset(&end, 0, sizeof end);
    end.why = anew();
    files();
}

/* ---- the operator's TRY AGAIN ---- */

static int again(void)
{
    static struct out o;
    uint32_t len = 0;

    if (memory())
        return LSE_CARD;
    for (int i = 0; i < state.files; i++) {
        struct ls_sta_file f = state.file[i];
        struct file there = { f.name, 0, 0 };

        if (f.state != LSF_SENT)
            continue;
        if (members(f.name, &o) || ls_on_card(c_load, &there) || there.r == LSE_CARD)
            return LSE_CARD;
        f.state = there.r ? LSF_REJECTED : LSF_AGAIN;       /* gone from the card: its contacts are signed anew */
        f.words[0] = 0;
        if (put_down(&o, there.r ? o.n : 0, LSQ_WAITING, &f))
            return LSE_CARD;
    }
    for (uint32_t i = 0; i < state.room; i++) {
        const struct ls_sent *s = &state.at[i];
        struct ls_sta_rec r = { s->id, s->rev, LSVC_LOTW, LSQ_WAITING, 0 };

        if (!s->id || s->state != LSQ_REFUSED)
            continue;
        if (logsend_sta_append(m.add, ADD_MAX - 512, &len, &r, "")) {
            if (append(len))
                return LSE_CARD;
            len = 0;
            logsend_sta_append(m.add, ADD_MAX - 512, &len, &r, "");
        }
    }
    return len && append(len) ? LSE_CARD : LSE_NONE;
}

void ls_run_again(void)
{
    memset(&end, 0, sizeof end);
    end.why = again();
}

/* ---- for logsend_rec.c (logsend_run_in.h) ---- */

int lsr_begin(struct lsr_mem *to)
{
    if (memory())
        return -1;
    /* the two share the RAM: what the look for LoTW found is not there any
     * more, and nothing is signed or sent by it before the next look */
    memset(&state, 0, sizeof state);
    memset(&view, 0, sizeof view);
    view.slot = -1;
    rows = 0;
    *to = (struct lsr_mem){ m.tq8, TQ8_MAX, m.body, BODY_MAX, m.reply, REPLY_MAX, m.add, ADD_MAX, m.sent, m.sents };
    return 0;
}

uint32_t lsr_utc(void) { return utc; }
const volatile int *lsr_stop(void) { return &stop; }
char *lsr_pass(void) { return secret.pass; }
void lsr_pass_gone(void)
{
    gone(&secret, sizeof secret);
    has_secret = 0;
}
void lsr_at(int p, uint32_t n) { at(p, n); }
void lsr_done(uint32_t n) { done = n; }
uint32_t lsr_today(void)
{
    struct ls_sta_file f;

    if (!utc)
        return 0;
    stamp(&f);
    return f.date;
}
int lsr_append(uint32_t n) { return append(n); }
int lsr_sta(void (*fn)(const struct ls_sta_line *l, void *ctx), void *ctx) { return sta_lines(fn, ctx); }

int lsr_log(void (*fn)(const uint8_t *rec, uint32_t n, void *user))
{
    return log_through(fn);
}

#if SIM
void ls_run_demo(int work)
{
    static const struct { const char *call; uint8_t why; } made[] = {
        { "Q1ABC", LSH_NO_PLACE }, { "Q2DEF/P", LSH_NO_CERT }, { "Q3GHI", LSH_TIME_UNCHECKED },
        { "Q4JKL", LSH_RPT }, { "Q5MNO", LSH_INTERNET }, { "Q6PQR", LS_WHY_REFUSED },
        { "Q7STU", LSH_CERT_ENDED }, { "Q8VWX", LSH_NO_MODE }, { "Q9YZA", LSH_NO_DER },
        { "Q1BCD", LSH_ECHO }, { "Q2EFG", LSH_BAD_ADIF },
    };

    memset(&view, 0, sizeof view);
    view = (struct ls_view){ .state = LSV_READY, .waiting = 137, .signed_ = 160, .doubt = 12, .byhand = 9,
                             .taken = 2041, .refused = 1, .held = 10, .later = 1, .signed_files = 2, .files = 4,
                             .slot = 0, .call = "Q0XYZ",
                             .file = { { .n = 12, .sent = 1 }, { .n = 7, .gone = 1 }, { .n = 100 }, { .n = 60 } } };
    for (int i = 0; i < view.files; i++)
        ls_file_name(view.file[i].name, i < 2 ? 20261224u + (uint32_t)i : 20261226, i == 3);
    for (unsigned i = 0; i < sizeof made / sizeof made[0]; i++) {
        strcpy(view.list[i].call, made[i].call);
        strcpy(view.list[i].date, "2026-12-24");
        view.list[i].why = made[i].why;
        view.listed++;
    }
    view.test = work == 3;
    phase = work == 2 ? LSP_LINK : work ? LSP_SIGN : LSP_LOG;
    done = 48;
    of = 137;
}
#endif
