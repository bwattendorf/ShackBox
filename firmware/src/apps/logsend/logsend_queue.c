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
    } else if (svc == LSVC_LOTW) {
        /* LoTW carries no secret, so the owner may allow the unchecked
         * link (B2); otherwise it waits for a checked one like the rest. */
        if (!s->checked_tls && !q->lotw_allow_unchecked)
            r = LSH_NO_TLS;
    } else {
        /* Every other service sends a password or key: a checked TLS link
         * and the login must both be there. */
        if (!s->checked_tls)
            r = LSH_NO_TLS;
        else if (!s->have_login)
            r = LSH_NO_LOGIN;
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
        } else if (svc == LSVC_LOTW && !c->has_cert) {
            r = LSH_NO_CERT;
        }
    }

    if (reason)
        *reason = r;
    return r == LSH_NONE;
}

/* ---- LOG.STA: '\n'-ended lines "id rev svc state msg" ---- */

int logsend_sta_append(uint8_t *buf, uint32_t cap, uint32_t *len,
                       const struct ls_sta_rec *r, const char *msg)
{
    char line[160];
    int off = format(line, (int)sizeof line, "%lu %u %u %u ",
                     (unsigned long)r->id, (unsigned)r->rev,
                     (unsigned)r->svc, (unsigned)r->state);
    if (off <= 0 || off >= (int)sizeof line)
        return -1;
    if (msg) {
        for (const char *p = msg; *p && off < (int)sizeof line - 1; p++) {
            char ch = *p;
            if (ch == '\n' || ch == '\r')
                ch = ' '; /* keep the record one line */
            line[off++] = ch;
        }
    }
    if (off >= (int)sizeof line - 1)
        return -1;
    line[off++] = '\n';

    if (*len + (uint32_t)off > cap)
        return -1;
    memcpy(buf + *len, line, (unsigned)off);
    *len += (uint32_t)off;
    return 0;
}

/* Read one unsigned from [*p, end): skip leading spaces, read digits. 1 and
 * *@v set and *p advanced, or 0 if no digit was there. */
static int read_u(const char **p, const char *end, uint32_t *v)
{
    const char *s = *p;
    while (s < end && *s == ' ')
        s++;
    if (s >= end || *s < '0' || *s > '9')
        return 0;
    uint32_t n = 0;
    while (s < end && *s >= '0' && *s <= '9') {
        n = n * 10u + (uint32_t)(*s - '0');
        s++;
    }
    *v = n;
    *p = s;
    return 1;
}

/* Parse one line [ln, end) into @r and the message start. 1 ok, 0 malformed. */
static int parse_line(const char *ln, const char *end, struct ls_sta_rec *r,
                      const char **msg, const char **msg_end)
{
    const char *p = ln;
    uint32_t id, rev, svc, st;
    if (!read_u(&p, end, &id) || !read_u(&p, end, &rev) ||
        !read_u(&p, end, &svc) || !read_u(&p, end, &st))
        return 0;
    if (p < end && *p == ' ')
        p++;
    r->id = id;
    r->rev = (uint16_t)rev;
    r->svc = (uint8_t)svc;
    r->state = (uint8_t)st;
    *msg = p;
    *msg_end = end;
    return 1;
}

/* Call @fn for each complete ('\n'-ended) line; a final partial line (a cut
 * mid-write) is skipped. */
static void for_each_line(const uint8_t *buf, uint32_t len,
                          void (*fn)(void *, const char *, const char *),
                          void *ctx)
{
    const char *p = (const char *)buf;
    const char *end = p + len;
    while (p < end) {
        const char *nl = p;
        while (nl < end && *nl != '\n')
            nl++;
        if (nl >= end)
            break; /* no '\n': an unfinished last line, ignore it */
        fn(ctx, p, nl);
        p = nl + 1;
    }
}

struct latest_ctx {
    uint32_t id;
    uint16_t rev;
    int svc;
    int found;
    struct ls_sta_rec out;
    const char *msg;
    const char *msg_end;
};

static void latest_fn(void *vc, const char *ln, const char *end)
{
    struct latest_ctx *c = vc;
    struct ls_sta_rec r;
    const char *m, *me;
    if (!parse_line(ln, end, &r, &m, &me))
        return;
    if (r.id == c->id && r.rev == c->rev && (int)r.svc == c->svc) {
        c->found = 1;
        c->out = r;
        c->msg = m;
        c->msg_end = me;
    }
}

int logsend_sta_latest(const uint8_t *buf, uint32_t len,
                       uint32_t id, uint16_t rev, int svc,
                       struct ls_sta_rec *out, char *msg, uint32_t msgcap)
{
    struct latest_ctx c;
    memset(&c, 0, sizeof c);
    c.id = id;
    c.rev = rev;
    c.svc = svc;
    for_each_line(buf, len, latest_fn, &c);
    if (!c.found)
        return 0;
    if (out)
        *out = c.out;
    if (msg && msgcap) {
        uint32_t n = 0;
        for (const char *p = c.msg; p < c.msg_end && n + 1 < msgcap; p++)
            msg[n++] = *p;
        msg[n] = 0;
    }
    return 1;
}

struct tally_ctx {
    const uint8_t *buf;
    uint32_t len;
    int svc;        /* a service, or -1 for all */
    uint32_t off;   /* byte offset of the line being weighed */
    int *n;
};

/* Is there a later line with the same (id,rev,svc) key than the one at
 * @after in @buf? If so, this one is not the latest and is not tallied. */
static int later_same(const uint8_t *buf, uint32_t len, uint32_t after,
                      uint32_t id, uint16_t rev, uint8_t svc)
{
    const char *p = (const char *)buf + after;
    const char *end = (const char *)buf + len;
    /* step past this line */
    while (p < end && *p != '\n')
        p++;
    if (p < end)
        p++;
    while (p < end) {
        const char *nl = p;
        while (nl < end && *nl != '\n')
            nl++;
        if (nl >= end)
            break;
        struct ls_sta_rec r;
        const char *m, *me;
        if (parse_line(p, nl, &r, &m, &me) && r.id == id && r.rev == rev &&
            r.svc == svc)
            return 1;
        p = nl + 1;
    }
    return 0;
}

void logsend_sta_tally(const uint8_t *buf, uint32_t len, int svc, int *n)
{
    for (int i = 0; i <= LSQ_HELD; i++)
        n[i] = 0;
    const char *p = (const char *)buf;
    const char *end = p + len;
    while (p < end) {
        const char *nl = p;
        while (nl < end && *nl != '\n')
            nl++;
        if (nl >= end)
            break;
        struct ls_sta_rec r;
        const char *m, *me;
        if (parse_line(p, nl, &r, &m, &me) && r.state <= LSQ_HELD &&
            (svc < 0 || (int)r.svc == svc)) {
            uint32_t off = (uint32_t)(p - (const char *)buf);
            if (!later_same(buf, len, off, r.id, r.rev, r.svc))
                n[r.state]++;
        }
        p = nl + 1;
    }
}

struct stop_ctx {
    int svc;
    int stopped; /* 1 after a STOP, back to 0 after a CLEAR */
};

static void stop_fn(void *vc, const char *ln, const char *end)
{
    struct stop_ctx *c = vc;
    struct ls_sta_rec r;
    const char *m, *me;
    if (!parse_line(ln, end, &r, &m, &me))
        return;
    if ((int)r.svc != c->svc)
        return;
    if (r.state == LSQ_STOP)
        c->stopped = 1;
    else if (r.state == LSQ_CLEAR)
        c->stopped = 0;
}

int logsend_svc_stopped(const uint8_t *buf, uint32_t len, int svc)
{
    struct stop_ctx c;
    c.svc = svc;
    c.stopped = 0;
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
