/* The LOG SEND upload queue's policy and its LOG.STA journal
 * (docs/LOGGING_DESIGN.md C3). Pure: no LVGL, FFI, card or network. See
 * logsend_queue.h. Nothing here keys, tunes or asks to transmit. */
#include "logsend_queue.h"
#include "lib.h"   /* format, memcpy */

int logsend_decide(const struct ls_contact *c, int svc,
                   const struct ls_queue_cfg *q, int *reason)
{
    int r = LSH_NONE;

    if (svc < 0 || svc >= LSVC_N) {
        if (reason)
            *reason = LSH_SVC_OFF;
        return 0;
    }
    const struct ls_svc_cfg *s = &q->svc[svc];

    /* Step 3: the gate (service-wide). */
    if (!q->master_on) {
        r = LSH_MASTER_OFF;
    } else if (!s->on) {
        r = LSH_SVC_OFF;
    } else if (svc == LSVC_CLUBLOG && s->key_missing) {
        r = LSH_NO_KEY;
    } else if (!s->checked_tls) {
        r = LSH_NO_TLS;         /* LoTW too: it could be told "taken" by anyone */
    } else if (svc != LSVC_LOTW && !s->have_login) {
        r = LSH_NO_LOGIN;       /* the others send a password or a key */
    }

    /* Step 5: never-sent (per contact), only if the gate let it through. */
    if (r == LSH_NONE) {
        if (!c->adif_ok) {
            r = LSH_BAD_ADIF;
        } else if (!c->time_checked) {
            r = LSH_TIME_UNCHECKED;
        } else if (c->path != LS_PATH_DIRECT) {
            int pr = c->path == LS_PATH_RPT        ? LSH_RPT
                     : c->path == LS_PATH_INTERNET ? LSH_INTERNET
                     : c->path == LS_PATH_ECHO     ? LSH_ECHO
                                                   : LSH_IRLP;
            /* A log-only path never goes to LoTW; it goes to another
             * service only if the operator allowed it there. */
            if (svc == LSVC_LOTW || !s->allow_log_only)
                r = pr;
        } else if (svc == LSVC_LOTW) {
            /* what LoTW asks more than the others: who signs, a mode of its
             * list, and where the contact was made from (B4.3) */
            r = !c->has_cert  ? LSH_NO_CERT
                : c->ended    ? LSH_CERT_ENDED
                : c->no_der   ? LSH_NO_DER
                : c->no_mode  ? LSH_NO_MODE
                : c->no_place ? LSH_NO_PLACE
                              : LSH_NONE;
        }
        /* a log there is one call's: no other call's contacts go into it */
        if (r == LSH_NONE && svc != LSVC_LOTW && c->other_call)
            r = LSH_OTHER_CALL;
    }

    if (reason)
        *reason = r;
    return r == LSH_NONE;
}

/* ---- LOG.STA (docs/LOGGING_DESIGN.md C1.1) ----
 *
 * One file for the whole radio: ShackBox (app/qso_log.c, app/needed_card.c)
 * and the library (crates/logbook status.rs) read and write its S lines, so
 * ours are the same to the byte:
 *
 *   S|id|rev|LOTW|SENT|20261226*HH
 *
 * HH the exclusive-or of all before the '*'. What else is kept here goes in
 * lines of other letters, which those readers pass over:
 *
 *   N|id|rev|QRZ|the service's words*HH            of the S line before it
 *   K|id|rev|LOTW|89ABCDEF*HH                      what was sent (ls_row's sum)
 *   G|id|rev|LOTW|SIGNED|89ABCDEF*HH               in a signed file, not sent; or BYHAND
 *   Q|QRZ|STOP|20261226*HH                         a service stopped, or CLEAR
 *   B|T261226A.TQ8|SENT|20261226|180522|1|words*HH a signed file, times sent */

static const char *const svc_names[LSVC_N] = { "LOTW", "QRZ", "EQSL", "CLUBLOG", "HAMQTH", "WAVELOG" };
static const struct { int st; const char *name; } st_names[] = {
    { LSQ_WAITING, "WAITING" }, { LSQ_SENT, "SENT" },   { LSQ_DONE, "DONE" },
    { LSQ_REFUSED, "REFUSED" }, { LSQ_HELD, "HELD" },   { LSQ_CONFIRMED, "CONFIRMED" },
};
static const char *const file_names[] = { "SENT", "ACCEPTED", "REJECTED", "AGAIN", "SIGNED", "BYHAND" };
static const char *const own_names[] = { "SIGNED", "BYHAND" };        /* from LSQ_SIGNED on */

static const char *state_name(int st)
{
    for (unsigned i = 0; i < sizeof st_names / sizeof st_names[0]; i++)
        if (st_names[i].st == st)
            return st_names[i].name;
    return 0;
}

/* @line (@off bytes so far) sealed and onto @buf: 0, or -1 no room */
static int seal_put(uint8_t *buf, uint32_t cap, uint32_t *len, char *line, int off)
{
    static const char hex[] = "0123456789ABCDEF";
    uint8_t x = 0;

    if (off <= 0 || off > LS_STA_LINE - 6)
        return -1;
    for (int i = 0; i < off; i++)
        x ^= (uint8_t)line[i];
    line[off++] = '*';
    line[off++] = hex[x >> 4];
    line[off++] = hex[x & 15];
    line[off++] = '\r';
    line[off++] = '\n';
    if (*len + (uint32_t)off > cap)
        return -1;
    memcpy(buf + *len, line, (unsigned)off);
    *len += (uint32_t)off;
    return 0;
}

/* @msg after @off, as far as it fits: a line end or a '|' or '*' in it is a
 * space, and so is anything not plain ASCII (a server's words) */
static int put_words(char *line, int off, const char *msg)
{
    for (const char *p = msg; p && *p && off < LS_STA_LINE - 8; p++)
        line[off++] = *p < ' ' || *p > '~' || *p == '|' || *p == '*' ? ' ' : *p;
    return off;
}

int logsend_sta_append(uint8_t *buf, uint32_t cap, uint32_t *len,
                       const struct ls_sta_rec *r, const char *msg)
{
    char line[LS_STA_LINE];
    uint32_t was = *len;
    const char *st = state_name(r->state);

    if (r->svc >= LSVC_N)
        return -1;
    if (r->state == LSQ_STOP || r->state == LSQ_CLEAR)
        return seal_put(buf, cap, len, line,
                        format(line, sizeof line, "Q|%s|%s|%lu", svc_names[r->svc],
                               r->state == LSQ_STOP ? "STOP" : "CLEAR", (unsigned long)r->date));
    if (!st || seal_put(buf, cap, len, line,
                        format(line, sizeof line, "S|%lu|%u|%s|%s|%lu", (unsigned long)r->id, (unsigned)r->rev,
                               svc_names[r->svc], st, (unsigned long)r->date)))
        return -1;
    if (msg && msg[0] &&
        seal_put(buf, cap, len, line,
                 put_words(line, format(line, sizeof line, "N|%lu|%u|%s|", (unsigned long)r->id, (unsigned)r->rev,
                                        svc_names[r->svc]), msg))) {
        *len = was;                     /* both or neither */
        return -1;
    }
    return 0;
}

int logsend_sta_sum_of(uint8_t *buf, uint32_t cap, uint32_t *len, uint32_t id, uint16_t rev, int svc, uint32_t sum)
{
    char line[LS_STA_LINE];

    if (svc < 0 || svc >= LSVC_N)
        return -1;
    return seal_put(buf, cap, len, line,
                    format(line, sizeof line, "K|%lu|%u|%s|%08lx", (unsigned long)id, (unsigned)rev, svc_names[svc],
                           (unsigned long)sum));
}

int logsend_sta_sum(uint8_t *buf, uint32_t cap, uint32_t *len, uint32_t id, uint16_t rev, uint32_t sum)
{
    return logsend_sta_sum_of(buf, cap, len, id, rev, LSVC_LOTW, sum);
}

int logsend_sta_own(uint8_t *buf, uint32_t cap, uint32_t *len, uint32_t id, uint16_t rev, int state, uint32_t sum)
{
    char line[LS_STA_LINE];

    if (state != LSQ_SIGNED && state != LSQ_BYHAND)
        return -1;
    return seal_put(buf, cap, len, line,
                    format(line, sizeof line, "G|%lu|%u|LOTW|%s|%08lx", (unsigned long)id, (unsigned)rev,
                           own_names[state - LSQ_SIGNED], (unsigned long)sum));
}

int logsend_sta_file(uint8_t *buf, uint32_t cap, uint32_t *len, const struct ls_sta_file *f)
{
    char line[LS_STA_LINE];

    if (f->state >= sizeof file_names / sizeof file_names[0])
        return -1;
    return seal_put(buf, cap, len, line,
                    put_words(line, format(line, sizeof line, "B|%s|%s|%lu|%lu|%u|", f->name, file_names[f->state],
                                           (unsigned long)f->date, (unsigned long)f->time, (unsigned)f->tries),
                              f->words));
}

int logsend_sta_hash(uint8_t *buf, uint32_t cap, uint32_t *len, const char *name, const uint8_t hash[32])
{
    char line[LS_STA_LINE];
    int n = format(line, sizeof line, "F|%s|", name);

    for (int i = 0; i < 32; i++)
        n += format(line + n, sizeof line - (unsigned)n, "%02x", hash[i]);
    return seal_put(buf, cap, len, line, n);
}

/* the next field of [*p, end) up to a '|', into @out: its length, or -1
 * none left or too long */
static int field(const char **p, const char *end, char *out, int size)
{
    int n = 0;

    if (*p > end)
        return -1;
    while (*p < end && **p != '|') {
        if (n + 1 >= size)
            return -1;
        out[n++] = *(*p)++;
    }
    out[n] = 0;
    (*p)++;                             /* the '|', or past the end */
    return n;
}

static int number(const char **p, const char *end, uint32_t base, uint32_t *v)
{
    char t[12];
    int n = field(p, end, t, sizeof t);

    *v = 0;
    for (int i = 0; i < n; i++) {
        uint32_t d = t[i] >= '0' && t[i] <= '9' ? (uint32_t)(t[i] - '0')
                     : t[i] >= 'A' && t[i] <= 'F' ? (uint32_t)(t[i] - 'A') + 10u
                     : t[i] >= 'a' && t[i] <= 'f' ? (uint32_t)(t[i] - 'a') + 10u : 99u;

        if (d >= base || *v > (0xFFFFFFFFu - d) / base)
            return 0;
        *v = *v * base + d;
    }
    return n > 0;
}

static int same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

static int service(const char **p, const char *end, uint8_t *svc)
{
    char t[12];

    if (field(p, end, t, sizeof t) > 0)
        for (int i = 0; i < LSVC_N; i++)
            if (same(t, svc_names[i])) {
                *svc = (uint8_t)i;
                return 1;
            }
    return 0;
}

int logsend_sta_line(const uint8_t *data, uint32_t n, struct ls_sta_line *l)
{
    static const char hex[] = "0123456789ABCDEF";
    const char *p = (const char *)data, *end;
    uint32_t v = 0;
    uint8_t x = 0;
    char t[12];

    while (n && (p[n - 1] == '\n' || p[n - 1] == '\r'))
        n--;
    if (n < 6 || n > LS_STA_LINE || p[1] != '|' || p[n - 3] != '*')
        return 0;
    for (uint32_t i = 0; i < n - 3; i++)
        x ^= (uint8_t)p[i];
    if (p[n - 2] != hex[x >> 4] || p[n - 1] != hex[x & 15])
        return 0;
    end = p + n - 3;
    memset(l, 0, sizeof *l);
    l->at = data;
    l->kind = *p;
    p += 2;
    switch (l->kind) {
    case 'S':
    case 'N':
    case 'K':
    case 'G':
        if (!number(&p, end, 10, &l->r.id) || !number(&p, end, 10, &v) || v > 0xFFFF || !service(&p, end, &l->r.svc))
            return 0;
        l->r.rev = (uint16_t)v;
        if (l->kind == 'K')
            return number(&p, end, 16, &l->sum);
        if (l->kind == 'N') {
            l->words = p;
            l->words_n = p < end ? (uint32_t)(end - p) : 0;
            return 1;
        }
        if (field(&p, end, t, sizeof t) < 1)
            return 0;
        if (l->kind == 'G') {
            l->r.state = same(t, own_names[0]) ? LSQ_SIGNED : LSQ_BYHAND;
            return (l->r.state == LSQ_SIGNED || same(t, own_names[1])) && number(&p, end, 16, &l->sum);
        }
        if (!number(&p, end, 10, &l->r.date))
            return 0;
        for (unsigned i = 0; i < sizeof st_names / sizeof st_names[0]; i++)
            if (same(t, st_names[i].name)) {
                l->r.state = (uint8_t)st_names[i].st;
                return 1;
            }
        return 0;
    case 'Q':
        if (!service(&p, end, &l->r.svc) || field(&p, end, t, sizeof t) < 1)
            return 0;
        l->r.state = same(t, "STOP") ? LSQ_STOP : LSQ_CLEAR;
        return same(t, "STOP") || same(t, "CLEAR");
    case 'F':
        if (field(&p, end, l->f.name, sizeof l->f.name) < 1 || end - p != 64)
            return 0;
        for (int i = 0; i < 64; i++) {
            char h[2] = { p[i], 0 };
            const char *q = h;

            if (!number(&q, h + 1, 16, &v))
                return 0;
            l->hash[i / 2] = (uint8_t)(l->hash[i / 2] << 4 | v);
        }
        return 1;
    case 'B': {
        uint32_t tries, i;

        if (field(&p, end, l->f.name, sizeof l->f.name) < 1 || field(&p, end, t, sizeof t) < 1 ||
            !number(&p, end, 10, &l->f.date) || !number(&p, end, 10, &l->f.time) || !number(&p, end, 10, &tries))
            return 0;
        l->f.tries = tries > 99 ? 99 : (uint8_t)tries;
        for (i = 0; p < end && i + 1 < sizeof l->f.words; i++)
            l->f.words[i] = *p++;
        for (i = 0; i < sizeof file_names / sizeof file_names[0]; i++)
            if (same(t, file_names[i])) {
                l->f.state = (uint8_t)i;
                return 1;
            }
        return 0;
    }
    default:
        return 0;
    }
}

/* Call @fn for each whole line of @buf that is one of ours; a last one
 * without its '\n' (a cut while it was written) is none. */
static void for_each_line(const uint8_t *buf, uint32_t len, void (*fn)(void *, const struct ls_sta_line *), void *ctx)
{
    for (uint32_t i = 0, from = 0; i < len; i++)
        if (buf[i] == '\n') {
            struct ls_sta_line l;

            if (logsend_sta_line(buf + from, i - from, &l))
                fn(ctx, &l);
            from = i + 1;
        }
}

struct latest_ctx {
    struct ls_sta_rec want, out;
    int found;
    const char *msg;
    uint32_t msg_n;
};

static int same_key(const struct ls_sta_rec *a, const struct ls_sta_rec *b)
{
    return a->id == b->id && a->rev == b->rev && a->svc == b->svc;
}

static void latest_fn(void *vc, const struct ls_sta_line *l)
{
    struct latest_ctx *c = vc;

    if ((l->kind != 'S' && l->kind != 'N') || !same_key(&l->r, &c->want))
        return;
    if (l->kind == 'S') {
        c->found = 1;
        c->out = l->r;
        c->msg_n = 0;
    } else {
        c->msg = l->words;
        c->msg_n = l->words_n;
    }
}

int logsend_sta_latest(const uint8_t *buf, uint32_t len,
                       uint32_t id, uint16_t rev, int svc,
                       struct ls_sta_rec *out, char *msg, uint32_t msgcap)
{
    struct latest_ctx c;

    memset(&c, 0, sizeof c);
    c.want.id = id;
    c.want.rev = rev;
    c.want.svc = (uint8_t)svc;
    for_each_line(buf, len, latest_fn, &c);
    if (!c.found)
        return 0;
    if (out)
        *out = c.out;
    if (msg && msgcap) {
        uint32_t n = c.msg_n < msgcap ? c.msg_n : msgcap - 1;

        if (n)
            memcpy(msg, c.msg, n);
        msg[n] = 0;
    }
    return 1;
}

struct tally_ctx {
    const uint8_t *buf;
    uint32_t len;
    int svc;                            /* a service, or -1 for all */
    int *n;
};

/* a contact counted once, at its first line, as its last one says */
static void tally_fn(void *vc, const struct ls_sta_line *l)
{
    struct tally_ctx *c = vc;
    struct ls_sta_rec last;

    if (l->kind != 'S' || (c->svc >= 0 && l->r.svc != c->svc) ||
        logsend_sta_latest(c->buf, (uint32_t)(l->at - c->buf), l->r.id, l->r.rev, l->r.svc, 0, 0, 0))
        return;
    if (logsend_sta_latest(c->buf, c->len, l->r.id, l->r.rev, l->r.svc, &last, 0, 0))
        c->n[last.state == LSQ_CONFIRMED ? LSQ_DONE : last.state]++;
}

void logsend_sta_tally(const uint8_t *buf, uint32_t len, int svc, int *n)
{
    struct tally_ctx c = { buf, len, svc, n };

    for (int i = 0; i <= LSQ_HELD; i++)
        n[i] = 0;
    for_each_line(buf, len, tally_fn, &c);
}

struct stop_ctx {
    int svc;
    int stopped;                        /* 1 after a STOP, back to 0 after a CLEAR */
};

static void stop_fn(void *vc, const struct ls_sta_line *l)
{
    struct stop_ctx *c = vc;

    if (l->kind == 'Q' && l->r.svc == c->svc)
        c->stopped = l->r.state == LSQ_STOP;
}

int logsend_svc_stopped(const uint8_t *buf, uint32_t len, int svc)
{
    struct stop_ctx c = { svc, 0 };

    for_each_line(buf, len, stop_fn, &c);
    return c.stopped;
}

int logsend_resume_action(int prev_state)
{
    switch (prev_state) {
    case LSQ_WAITING:
        return LSQ_ACT_SEND;
    case LSQ_SENT:
        return LSQ_ACT_RESEND;
    default: /* DONE, REFUSED, HELD, or a service-level record */
        return LSQ_ACT_SKIP;
    }
}

int logsend_retry_delay_s(int attempt)
{
    switch (attempt) {
    case 0:
        return 60;
    case 1:
        return 300;
    case 2:
        return 1800;
    default:
        return -1; /* wait for the next power-on */
    }
}
