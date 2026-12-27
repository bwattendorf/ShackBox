/* LOG SEND's other sender: see logsend_rec.h */
#include <stddef.h>
#include "lib.h"
#include "logsend_job.h"
#include "logsend_rec.h"
#include "logsend_run_in.h"
#include "logsend_tq8.h"
#include "settings.h"
#include "shackbox_logj.h"
#include "shackbox_tq8.h"

static const char *clublog_key = LS_CLUBLOG_KEY;

static struct {                         /* the secrets, all of them but the passphrase */
    struct ls_creds draft;
    struct {
        struct ls_logins l;
        uint8_t filler[16];             /* opening it needs room for the cipher's last block too */
    } opened;
} secret;
static uint8_t *req;                    /* the last request, the login in it: LS_REC_REQ_MAX bytes of the app's RAM */
static volatile int has_open, has_req, reading;

static struct ls_cfg cfg;
static int picked;
static uint32_t mask;
static struct ls_rec_view view;
static struct ls_rec_end ends[LSVC_N];
static struct ls_logins_head head;
static int head_state = 1;
static struct lsr_mem m;
static char station[17];
static uint32_t today;

struct one { uint32_t id, sum, at; uint16_t rev; };      /* @at: its record in the pool */
static struct one pick[LS_REC_PRESS];
static int picks;
static uint32_t pool_used;

const struct ls_rec_view *ls_rec_view(void) { return &view; }
const struct ls_rec_end *ls_rec_end(int svc) { return &ends[svc]; }
const struct ls_logins_head *ls_rec_logins(void) { return &head; }
int ls_rec_logins_state(void) { return head_state; }
struct ls_creds *ls_rec_draft(void) { return &secret.draft; }
int ls_rec_reading(void) { return reading; }
void ls_rec_with(const struct ls_cfg *c) { cfg = *c; }
void ls_rec_pick(int svc) { picked = svc; }
void ls_rec_mask(uint32_t services) { mask = services; }

int ls_rec_has_key(int svc) { return svc != LSVC_CLUBLOG || clublog_key[0]; }
int ls_rec_may_log_only(int svc) { return svc == LSVC_QRZ || svc == LSVC_CLUBLOG || svc == LSVC_WAVELOG; }
/* Club Log and HamQTH ask that a program does not send a log through this
 * way, only contacts as they are made */
int ls_rec_may_old(int svc) { return svc == LSVC_QRZ || svc == LSVC_EQSL || svc == LSVC_WAVELOG; }

static void gone(void *p, uint32_t n)
{
    volatile uint8_t *b = p;

    while (n--)
        *b++ = 0;
}

int ls_rec_secret(void)
{
    const volatile char *d = (const volatile char *)&secret.draft;
    char any = 0;

    for (unsigned i = 0; i < sizeof secret.draft; i++)
        any |= d[i];
    return any || has_open || has_req;
}

static void close_all(void)             /* what a job opened; what is typed stays */
{
    gone(&secret.opened, sizeof secret.opened);
    has_open = 0;
    if (has_req)
        gone(req, LS_REC_REQ_MAX);
    has_req = 0;
}

void ls_rec_wipe(void)
{
    close_all();
    gone(&secret.draft, sizeof secret.draft);
}

static int stopped(void) { return *lsr_stop(); }

static int rec_go(void *ctx, int n)     /* in the passphrase's sums */
{
    (void)ctx, (void)n;
    return !stopped();
}

/* ---- the logins' file ---- */

static uint8_t file[LS_LOGINS_FILE_MAX] __attribute__((aligned(4)));
static uint32_t file_n;

static void c_logins_load(void *arg)
{
    *(int *)arg = ls_logins_load(file, &file_n, &head);
}

static void c_logins_save(void *arg)
{
    *(int *)arg = ls_logins_save(file, file_n);
}

static void c_logins_forget(void *arg)
{
    *(int *)arg = ls_logins_forget();
}

/* 0 there, 1 none, -1 the card */
static int heads(void)
{
    int r = -1;

    if (ls_on_card(c_logins_load, &r))
        r = -1;
    return head_state = r;
}

int ls_rec_heads(void) { return heads(); }

/* the file opened into @secret.opened.l: 0, or an LRE_ */
static int open_logins(void)
{
    int n;

    has_open = 1;
    n = sbx_tq8_open_seal(file + LS_LOGINS_HEAD, (int)(file_n - LS_LOGINS_HEAD), (const uint8_t *)lsr_pass(),
                          (int)strlen(lsr_pass()), (uint8_t *)&secret.opened, sizeof secret.opened, rec_go, 0);
    if (n == SBX_TQ8_STOPPED)
        return LRE_STOPPED;
    if (n != LS_LOGINS_PLAIN || !ls_logins_true(&secret.opened.l, &head))
        return LRE_PASS;
    return 0;
}

/* ---- the look through the log for one service ---- */

static struct ls_state state;

static void rec_sta(const struct ls_sta_line *l, void *ctx)
{
    if (l->kind == 'Q' && l->r.svc == state.svc)
        view.stopped = l->r.state == LSQ_STOP;
    ls_state_line(ctx, l);
}

static struct {                         /* a record as the library reads it */
    uint8_t line[1200], full[1200];
    char adif[1100];
    struct ls_contact c;
    uint32_t id, rev, day;
    char call[17], date[11];
    int got;
} t;

static void set(char *to, int size, const char *from)
{
    int i = 0;

    for (; from && from[i] && i < size - 1; i++)
        to[i] = from[i];
    to[i] = 0;
}

static int same_call(const char *a, const char *b)
{
    for (;; a++, b++) {
        char x = *a >= 'a' && *a <= 'z' ? (char)(*a - 32) : *a, y = *b >= 'a' && *b <= 'z' ? (char)(*b - 32) : *b;

        if (x != y)
            return 0;
        if (!x)
            return 1;
    }
}

static void rec_read(const struct sbx_logj_entry *e, void *user)
{
    const char *p = e->prop_mode ? e->prop_mode : "";
    const char *by = e->station_callsign && e->station_callsign[0] ? e->station_callsign : station;

    (void)user;
    t.got = 1;
    t.id = e->id;
    t.rev = e->rev;
    t.day = e->date;
    set(t.call, sizeof t.call, e->call);
    format(t.date, sizeof t.date, "%04lu-%02lu-%02lu", (unsigned long)(e->date / 10000 % 10000),
           (unsigned long)(e->date / 100 % 100), (unsigned long)(e->date % 100));
    t.c.path = !strcmp(p, "RPT") ? LS_PATH_RPT : !strcmp(p, "INTERNET") ? LS_PATH_INTERNET :
               !strcmp(p, "ECH") ? LS_PATH_ECHO : !strcmp(p, "IRL") ? LS_PATH_IRLP : LS_PATH_DIRECT;
    t.c.time_checked = e->tsrc == 'G' || e->tsrc == 'N';
    t.c.adif_ok = e->id && e->rev <= 0xffff && e->call && e->call[0] && e->mode && e->mode[0] && e->freq_hz &&
                  e->date > 19000000 && by[0];
    t.c.other_call = head.call[state.svc][0] && !same_call(by, head.call[state.svc]);
}

static void listed(uint8_t why)
{
    int i = view.listed;

    if (i >= LS_HELD_MAX) {             /* the newest are the ones to look at */
        memmove(&view.list[0], &view.list[1], (LS_HELD_MAX - 1) * sizeof view.list[0]);
        i = LS_HELD_MAX - 1;
    } else {
        view.listed++;
    }
    memcpy(view.list[i].call, t.call, sizeof view.list[i].call);
    memcpy(view.list[i].date, t.date, sizeof view.list[i].date);
    view.list[i].why = why;
}

static void rec_record(const uint8_t *rec, uint32_t n, void *user)
{
    const struct ls_sent *was;
    struct ls_queue_cfg q;
    int k, why = LSH_NONE, svc = state.svc;
    uint32_t sum;

    (void)user;
    t.got = 0;
    memset(&t.c, 0, sizeof t.c);
    sbx_logj_read(rec, n, t.line, sizeof t.line, 1, rec_read, 0, 0);
    if (!t.got)
        return;
    was = ls_state_of(&state, t.id);
    if (was && was->state == LSQ_SENT) {
        view.doubt++;
        listed(LS_WHY_DOUBT);
        return;
    }
    if (was && (was->state == LSQ_DONE || was->state == LSQ_CONFIRMED)) {
        view.taken++;
        view.edited += t.rev > was->rev;        /* it has the one of before: changed there by hand */
        return;
    }
    if (t.day < cfg.from[svc]) {
        view.older++;
        return;
    }
    k = sbx_logj_export_record(rec, n, SBX_LOGJ_EXPORT_FULL, station, 0, 0, t.line, sizeof t.line, t.full,
                               sizeof t.full - 1);
    if (k > 0)
        t.full[k] = 0;
    k = k > 0 ? ls_adif_for(svc, (const char *)t.full, t.adif, sizeof t.adif) : -1;
    if (k <= 0)
        t.c.adif_ok = 0;
    memset(&q, 0, sizeof q);            /* the switches are asked before: here only the contact's own reasons */
    q.master_on = q.svc[svc].on = q.svc[svc].checked_tls = q.svc[svc].have_login = 1;
    q.svc[svc].allow_log_only = ls_rec_may_log_only(svc) && cfg.allow_log_only[svc];
    logsend_decide(&t.c, svc, &q, &why);
    sum = k > 0 ? sbx_logj_crc32((const uint8_t *)t.adif, (uint32_t)k) | 1u : 1u;
    if (was && was->state == LSQ_REFUSED && !(t.rev > was->rev && was->sum && was->sum != sum)) {
        view.refused++;
        listed(LS_WHY_REFUSED);
        return;
    }
    if (why) {
        view.held++;
        listed((uint8_t)why);
        return;
    }
    view.waiting++;
    if (picks < LS_REC_PRESS && pool_used + (uint32_t)k + 1 <= m.pool_n) {
        memcpy(m.pool + pool_used, t.adif, (unsigned)k + 1);
        pick[picks++] = (struct one){ t.id, sum, pool_used, (uint16_t)t.rev };
        pool_used += (uint32_t)k + 1;
    }
}

/* only LOG.STA's part of it: LSV_READY, or why not */
static int look_sta(int svc)
{
    memset(&view, 0, sizeof view);
    view.svc = svc;
    picks = 0;
    pool_used = 0;
    if (lsr_begin(&m))
        return LSV_NO_MEM;
    req = m.body;
    ls_state_start(&state, m.sent, m.sents);
    state.svc = (uint8_t)svc;
    if (lsr_sta(rec_sta, &state))
        return stopped() ? LSV_STOPPED : LSV_CARD;
    return state.full ? LSV_NO_MEM : LSV_READY;         /* what was sent is not all known: nothing may go */
}

static int look(int svc)
{
    char call[sizeof ((struct settings *)0)->ft8_call];
    int r = look_sta(svc);

    if (r != LSV_READY)
        return r;
    SETTINGS_FIELD(ft8_call, &call);
    set(station, sizeof station < sizeof call + 1 ? sizeof station : sizeof call + 1, call);
    r = lsr_log(rec_record);
    if (r != LSV_READY)                 /* nothing half looked at may be sent */
        picks = view.waiting = 0;
    return r;
}

static void ended(int svc, int why)
{
    memset(&ends[svc], 0, sizeof ends[svc]);
    ends[svc].why = (uint8_t)why;
}

void ls_rec_run_look(void)
{
    if (heads() < 0) {
        memset(&view, 0, sizeof view);
        view.svc = picked;
        view.state = LSV_CARD;
        return;
    }
    view.state = look(picked);
    picks = 0;                          /* a page's look: the sending looks anew */
}

/* ---- the sending ---- */

/* one contact's line, and what was sent of it, in one append */
static int down(const struct one *o, int svc, int st, const char *words)
{
    struct ls_sta_rec r = { o->id, o->rev, (uint8_t)svc, (uint8_t)st, today };
    uint32_t len = 0;

    return logsend_sta_append(m.add, m.add_n, &len, &r, words) ||
           ((st == LSQ_SENT || st == LSQ_REFUSED) &&
            logsend_sta_sum_of(m.add, m.add_n, &len, o->id, o->rev, svc, o->sum)) || lsr_append(len) ? -1 : 0;
}

/* a line for the service itself: STOP, or CLEAR */
static int latch(int svc, int st)
{
    struct ls_sta_rec r = { 0, 0, (uint8_t)svc, (uint8_t)st, today };
    uint32_t len = 0;

    return logsend_sta_append(m.add, m.add_n, &len, &r, "") || lsr_append(len) ? -1 : 0;
}

struct sending { const struct one *o; int svc, begun; };

/* the link is there, its server checked, nothing sent: written down first */
static int rec_begin(void *ctx)
{
    struct sending *s = ctx;

    if (down(s->o, s->svc, LSQ_SENT, ""))
        return -1;
    s->begun = 1;
    return 0;
}

/* the service's words without the login, if it said that back */
static void clean(char *words, const struct ls_creds *c)
{
    /* (eQSL's user name is mostly the call itself: no secret, and it stands in what it says) */
    const char *const no[] = { c->secret, same_call(c->user, c->call) ? "" : c->user, c->server, clublog_key };

    for (unsigned i = 0; i < sizeof no / sizeof no[0]; i++) {
        int k = (int)strlen(no[i]);

        for (int a = 0; k > 2 && words[a]; a++)
            if (!strncmp(words + a, no[i], (unsigned)k)) {
                words[0] = 0;
                return;
            }
    }
}

/* the most of a service's words that a login cut off by the room for them
 * could stand at the end of */
#define WORDS_READ 320

/* one contact: 0 taken, 1 refused, or the LRE_ this service ends with */
static int one_out(const struct one *o, int svc, struct ls_rec_end *e)
{
    static char words[WORDS_READ];
    static volatile uint32_t went;
    const struct ls_creds *c = &secret.opened.l.of[svc];
    struct sending s = { o, svc, 0 };
    struct ls_login l;
    struct ls_req q;
    struct ls_post p;
    uint32_t n = 0;
    int r, how;

    ls_creds_login(svc, c, clublog_key, &l);
    has_req = 1;
    if (ls_req_build(svc, (const char *)m.pool + o->at, &l, &q, (char *)req, LS_REC_REQ_MAX) < 0)
        return LRE_NO_LOGIN;
    p = (struct ls_post){ .host = q.host, .port = q.port, .path = q.path, .head = q.head, .type = q.type,
                          .body = (const uint8_t *)q.body, .len = (uint32_t)q.len, .utc = lsr_utc(),
                          .begin = rec_begin, .ctx = &s, .stop = lsr_stop(), .sent = &went };
    r = ls_net_post(&p, m.reply, m.reply_n, &n);
    gone(req, LS_REC_REQ_MAX);
    has_req = 0;
    e->link = *ls_net_link();
    switch (r) {
    case LSN_ANSWER:        break;
    case LSN_STOPPED:       return LRE_STOPPED;
    case LSN_NOT_CHECKED:
    case LSN_NO_NET:        return LRE_LINK;
    case LSN_NOT_BEGUN:     return LRE_CARD;
    default:                return LRE_DOUBT;
    }
    how = ls_http_answer(svc, m.reply, (int)n, words, sizeof words);
    gone(m.reply, n);
    clean(words, c);
    set(e->words, sizeof e->words, words);
    gone(words, sizeof words);
    switch (how) {
    case LSS_OK:
    case LSS_DUP:
        e->words[0] = 0;
        return down(o, svc, LSQ_DONE, "") ? LRE_CARD : 0;
    case LSS_REFUSED:
        return down(o, svc, LSQ_REFUSED, e->words) ? LRE_CARD : 1;
    case LSS_LATER:
        return down(o, svc, LSQ_WAITING, "") ? LRE_CARD : LRE_LATER;
    case LSS_BAD_LOGIN:                 /* the contact was not looked at; nothing more goes there with this login */
        return latch(svc, LSQ_STOP) || down(o, svc, LSQ_WAITING, "") ? LRE_CARD : LRE_LOGIN;
    default:
        return LRE_DOUBT;               /* it stays SENT */
    }
}

/* a second between two: 0, or 1 STOP */
static int pause_a_bit(void)
{
    for (int i = 0; i < LS_REC_PAUSE_MS / 10; i++) {
        if (stopped())
            return 1;
        ls_net_rest();
    }
    return stopped();
}

/* the switches, the login, the key: 0, or why nothing goes to @svc */
static int may(int svc)
{
    return !cfg.master || !cfg.on[svc] ? LRE_OFF : !ls_rec_has_key(svc) ? LRE_NO_KEY :
           head_state || !head.call[svc][0] ? LRE_NO_LOGIN : !cfg.from[svc] ? LRE_OFF : 0;
}

/* @svc's contacts of this press: LRE_ */
static int send_to(int svc, struct ls_rec_end *e)
{
    int r = look(svc), no = 0, most = svc == LSVC_CLUBLOG ? 1 : 3;      /* refusals one after another */

    if (r != LSV_READY)
        return r == LSV_STOPPED ? LRE_STOPPED : r == LSV_NO_LOG ? LRE_NOTHING : r == LSV_CARD ? LRE_CARD : LRE_LOG;
    if (view.stopped)
        return LRE_STOPPED_THERE;
    if (ls_creds_wrong(svc, &secret.opened.l.of[svc]) >= 0)
        return LRE_NO_LOGIN;
    e->left = view.waiting;
    if (!picks)
        return LRE_NOTHING;
    lsr_at(LSP_REC, (uint32_t)picks);
    for (int i = 0; i < picks; i++) {
        if (i && pause_a_bit())
            return LRE_STOPPED;
        lsr_done((uint32_t)i + 1);
        if ((r = one_out(&pick[i], svc, e)) > 1)
            return r;
        e->left--;
        r ? e->refused++ : e->taken++;
        no = r ? no + 1 : 0;
        if (no >= most)
            return LRE_REFUSED;
    }
    return LRE_DONE;
}

static int send(void)
{
    int any = 0, r;

    for (int svc = LSVC_LOTW + 1; svc < LSVC_N; svc++)
        ended(svc, LRE_NONE);
    if (heads() < 0)
        return LRE_CARD;
    if (!lsr_utc())
        return LRE_OFF;
    today = lsr_today();
    for (int svc = LSVC_LOTW + 1; svc < LSVC_N; svc++)
        if (mask >> svc & 1) {
            ends[svc].why = (uint8_t)may(svc);
            any |= !ends[svc].why;
        }
    if (!any)
        return LRE_NONE;                /* nothing opened */
    lsr_at(LSP_OPEN, 0);
    reading = 1;
    if (stopped())
        return LRE_STOPPED;
    r = open_logins();
    lsr_pass_gone();                    /* before a single byte goes anywhere */
    if (r)
        return r;
    for (int svc = LSVC_LOTW + 1; svc < LSVC_N; svc++) {
        if (!(mask >> svc & 1) || ends[svc].why)
            continue;
        ends[svc].why = (uint8_t)(r = send_to(svc, &ends[svc]));
        gone(&secret.opened.l.of[svc], sizeof secret.opened.l.of[svc]);         /* not needed any more */
        if (r == LRE_STOPPED || r == LRE_CARD || (r == LRE_LINK && ends[svc].link.why <= LSL_NET))
            return r;                   /* nor is there a link for the next one */
    }
    return LRE_NONE;
}

/* @r onto those it was for that have no end of their own yet */
static void for_all(int r)
{
    for (int svc = LSVC_LOTW + 1; svc < LSVC_N; svc++)
        if (r && mask >> svc & 1 && !ends[svc].why)
            ends[svc].why = (uint8_t)r;
}

void ls_rec_run_send(void)
{
    for_all(send());
    ls_run_wipe();
    reading = 0;
}

/* ---- the operator's TRY AGAIN ---- */

static int again(int svc)
{
    uint32_t len = 0;

    today = lsr_today();
    if (look_sta(svc) != LSV_READY)
        return LRE_CARD;
    if (view.stopped && latch(svc, LSQ_CLEAR))
        return LRE_CARD;
    for (uint32_t i = 0; i < state.room; i++) {
        const struct ls_sent *s = &state.at[i];
        struct ls_sta_rec r = { s->id, s->rev, (uint8_t)svc, LSQ_WAITING, today };

        if (!s->id || (s->state != LSQ_REFUSED && s->state != LSQ_SENT))
            continue;
        if (logsend_sta_append(m.add, m.add_n - 512, &len, &r, "")) {
            if (lsr_append(len))
                return LRE_CARD;
            len = 0;
            logsend_sta_append(m.add, m.add_n - 512, &len, &r, "");
        }
    }
    return len && lsr_append(len) ? LRE_CARD : LRE_AGAIN;
}

void ls_rec_run_again(void)
{
    ended(picked, again(picked));
}

/* ---- a login, onto the card ---- */

static int save(int svc)
{
    char call[sizeof ((struct settings *)0)->ft8_call];
    uint8_t rnd[32];
    int r = heads(), n;

    if (r < 0)
        return LRE_CARD;
    lsr_at(LSP_SAVE, 0);
    if (logsend_seal_random(rnd))       /* it may take long: nothing of a secret is read before */
        return stopped() ? LRE_STOPPED : LRE_RANDOM;
    reading = 1;
    if (stopped())
        return LRE_STOPPED;
    SETTINGS_FIELD(ft8_call, &call);
    set(secret.draft.call, sizeof secret.draft.call, "");
    set(secret.draft.call, sizeof secret.draft.call < sizeof call + 1 ? sizeof secret.draft.call : sizeof call + 1, call);
    if (!secret.draft.call[0] || ls_creds_wrong(svc, &secret.draft) >= 0)
        return LRE_NO_LOGIN;
    if (r) {
        gone(&secret.opened, sizeof secret.opened);
        has_open = 1;
    } else if ((r = open_logins())) {
        return r;                       /* what was typed stays, for another passphrase */
    }
    secret.opened.l.of[svc] = secret.draft;
    n = ls_logins_head(&secret.opened.l, head.seq + 1, file);
    r = logsend_seal_bytes((const uint8_t *)&secret.opened.l, sizeof secret.opened.l, lsr_pass(), rnd, file + n,
                           (uint32_t)(sizeof file - (unsigned)n), rec_go, 0);
    if (r == SBX_TQ8_STOPPED)
        return LRE_STOPPED;
    if (r <= 0)
        return LRE_CARD;
    file_n = (uint32_t)(n + r);
    ls_logins_sum(file, file_n);
    r = -1;
    if (ls_on_card(c_logins_save, &r) || r < 0)
        return LRE_CARD;
    gone(&secret.draft, sizeof secret.draft);
    heads();
    n = look_sta(svc) != LSV_READY;     /* a new login: what the last one had stopped goes on */
    today = lsr_today();
    if (!n && view.stopped)
        latch(svc, LSQ_CLEAR);
    return r ? LRE_OLD_KEPT : LRE_SAVED;
}

void ls_rec_run_save(void)
{
    int r = save(picked);

    close_all();
    lsr_pass_gone();
    reading = 0;
    ended(picked, r);
}

void ls_rec_run_forget(void)
{
    int r = -1;

    if (ls_on_card(c_logins_forget, &r) || r)
        r = -1;
    heads();
    ended(picked, r ? LRE_CARD : LRE_SAVED);
}

#if SIM
void ls_rec_demo_svc(int svc) { view.svc = svc; }

void ls_rec_demo(int work)
{
    static const struct { const char *call; uint8_t why; } made[] = {
        { "Q1ABC", LS_WHY_DOUBT }, { "Q2DEF/P", LSH_OTHER_CALL }, { "Q3GHI", LSH_TIME_UNCHECKED },
        { "Q4JKL", LSH_RPT }, { "Q6PQR", LS_WHY_REFUSED }, { "Q2EFG", LSH_BAD_ADIF },
    };

    memset(&view, 0, sizeof view);
    memset(ends, 0, sizeof ends);
    view = (struct ls_rec_view){ .svc = LSVC_QRZ, .state = LSV_READY, .waiting = 14, .older = 812, .doubt = 1,
                                 .taken = 96, .refused = 1, .held = 4 };
    for (unsigned i = 0; i < sizeof made / sizeof made[0]; i++) {
        set(view.list[i].call, sizeof view.list[i].call, made[i].call);
        set(view.list[i].date, sizeof view.list[i].date, "2026-12-24");
        view.list[i].why = made[i].why;
        view.listed++;
    }
    head_state = 0;
    memset(&head, 0, sizeof head);
    set(head.call[LSVC_QRZ], 17, "Q0XYZ");
    set(head.call[LSVC_WAVELOG], 17, "Q0XYZ");
    if (work == 1) {
        lsr_at(LSP_REC, 14);
        lsr_done(3);
    }
    if (work == 2) {
        ends[LSVC_QRZ] = (struct ls_rec_end){ .why = LRE_DONE, .taken = 14 };
        ends[LSVC_WAVELOG] = (struct ls_rec_end){ .why = LRE_LINK, .left = 14, .link = { LSL_ROOT, 0, LSR_THERE, -453, 0 } };
    }
}
#endif
