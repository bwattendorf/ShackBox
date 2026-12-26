/* Call alert: see call_alert.h */
#include "call_alert.h"
#include "call_rx.h"
#include "lib.h"

#define ANSWER_MS 60000u                /* a transmission this soon after a call answers it */

enum ca_set ca_set_of(int saved)
{
    return saved == CA_SAVED_OFF ? CA_SET_OFF : saved == CA_SAVED_QUIET ? CA_SET_QUIET : CA_SET_ON;
}

uint8_t ca_set_next(int saved)
{
    switch (ca_set_of(saved)) {
    case CA_SET_ON:    return CA_SAVED_QUIET;
    case CA_SET_QUIET: return CA_SAVED_OFF;
    default:           return 0;
    }
}

/* ------------------------------------------------------------ the call signs */

struct part {
    const char *s;
    int n;
};

static int up(int c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

/* @s without the spaces round it */
static struct part trimmed(const char *s)
{
    struct part p = { s ? s : "", 0 };

    while (*p.s == ' ')
        p.s++;
    for (int i = 0; p.s[i]; i++)
        if (p.s[i] != ' ')
            p.n = i + 1;
    return p;
}

static int is_letter(int c)
{
    return up(c) >= 'A' && up(c) <= 'Z';
}

static int like_a_call(struct part p)
{
    int letters = 0, digits = 0;

    for (int i = 0; i < p.n; i++) {
        letters += is_letter(p.s[i]);
        digits += p.s[i] >= '0' && p.s[i] <= '9';
    }
    return p.n >= 3 && letters && digits;
}

/* the call in "VE3/Q0ABC" or "Q0ABC/P": the longer side, if it is like one */
static struct part base_of(struct part p)
{
    struct part a = p, b = { "", 0 };

    for (int i = 0; i < p.n; i++)
        if (p.s[i] == '/') {
            a.n = i;
            b.s = p.s + i + 1;
            b.n = p.n - i - 1;
            break;
        }
    return b.n > a.n ? b : a;
}

/* @f, a field sent, is the station @my: its call alone, with a module's or a
 * terminal's letter after spaces ("Q0ABC  A"), or with something after '-'
 * or '.' (YSF's and M17's: "Q0ABC-BOB") */
static int names(struct part f, struct part my)
{
    int i;

    if (!my.n || f.n < my.n)
        return 0;
    for (i = 0; i < my.n; i++)
        if (up(f.s[i]) != up(my.s[i]))
            return 0;
    if (i == f.n || f.s[i] == '-' || f.s[i] == '.')
        return 1;
    if (f.s[i] != ' ')
        return 0;
    while (f.s[i] == ' ')
        i++;
    return i == f.n - 1 && is_letter(f.s[i]);
}

static int is_mine(const char *field, const struct ca_own *me)
{
    struct part f = trimmed(field);

    if (!f.n || f.s[0] == '/')          /* D-STAR's "/Q0ABC A": the area of a repeater, no station */
        return 0;
    for (int k = 0; k < 2; k++) {
        struct part my = base_of(trimmed(me->call[k]));

        if (like_a_call(my) && names(base_of(f), my))
            return 1;
    }
    return 0;
}

/* ------------------------------------------------------------ for me? */

int ca_for_me(const struct ca_call *c, const struct ca_own *me)
{
    uint32_t my;

    if (!c || !me)
        return 0;
    switch (c->mode) {
    case CALL_YSF:
    case CALL_M17:
        if (c->net)                     /* the network's room is there, not the destination sent */
            return 0;
        /* fall through */
    case CALL_DSTAR:
        return is_mine(c->to, me) && !is_mine(c->from, me);
    case CALL_DMR:
        my = me->dmr;
        break;
    case CALL_P25:
        my = me->p25 == 0xFFFFFF ? 0 : me->p25;         /* every unit's */
        break;
    case CALL_NXDN48:
    case CALL_NXDN96:
        my = me->nxdn == 0xFFFF ? 0 : me->nxdn;
        break;
    default:
        return 0;
    }
    if (!my || !c->have_ids || (c->flags & (CALL_GROUP | CALL_ALL | CALL_OTHER)))
        return 0;
    return c->dst == my && c->src != my;
}

/* ------------------------------------------------------------ told now? */

static int same_caller(const struct ca_entry *e, const struct ca_entry *x)
{
    if (e->mode != x->mode || e->src != x->src)
        return 0;
    for (int i = 0; i < CA_CALL_MAX; i++) {
        if (up(e->from[i]) != up(x->from[i]))
            return 0;
        if (!e->from[i])
            break;
    }
    return 1;
}

static int beep_may(struct ca_state *s, uint32_t now)
{
    if (s->beeps && now - s->beep_ms[(s->beeps - 1) % CA_BEEPS] < CA_BEEP_GAP_MS)
        return 0;
    if (s->beeps >= CA_BEEPS && now - s->beep_ms[s->beeps % CA_BEEPS] < CA_BEEPS_IN_MS)
        return 0;
    s->beep_ms[s->beeps % CA_BEEPS] = now;
    s->beeps++;
    return 1;
}

int ca_heard(struct ca_state *s, const struct ca_call *c, const struct ca_own *me, int quiet, uint32_t now)
{
    struct ca_entry x, *e;
    struct part from;
    int i, known, news;

    if (!ca_for_me(c, me))
        return 0;
    memset(&x, 0, sizeof x);
    x.mode = c->mode;
    from = trimmed(c->from);
    if (c->have_ids)
        x.src = c->src;
    else
        for (int k = 0; k < from.n && k < CA_CALL_MAX; k++)
            x.from[k] = from.s[k];
    e = &s->e[0];
    if (s->n && e->mode == c->mode && e->id == c->id && !e->src && !e->from[0] && (x.src || x.from[0])) {
        e->src = x.src;                 /* told already, before the caller was known: now he is */
        memcpy(e->from, x.from, sizeof e->from);
        e->last_ms = now;
        s->seq++;
        return 0;
    }
    for (i = 0; i < s->n && !same_caller(&s->e[i], &x); i++)
        ;
    known = i < s->n;
    if (known) {
        e = &s->e[i];
        if (e->id == c->id) {           /* the same transmission, still going on */
            e->last_ms = now;
            e->flags |= c->flags & CALL_CRYPT;
            return 0;
        }
        if (e->talking && now - e->last_ms >= CA_QUIET_MS)
            e->talking = 0;             /* that contact is long over */
        news = !e->talking && now - e->told_ms >= CA_QUIET_MS;
        x = *e;
    } else {
        news = 1;
        i = s->n < CA_N ? s->n++ : CA_N - 1;    /* a full list: the oldest goes */
    }
    memmove(&s->e[1], &s->e[0], (unsigned)i * sizeof s->e[0]);
    e = &s->e[0];
    *e = x;
    e->flags = c->flags;
    e->id = c->id;
    e->last_ms = now;
    e->minute = -1;                     /* call_alert_ui.c's to fill in, with hz and at_s */
    if (e->times < 255)
        e->times++;
    if (!e->talking)
        e->seen = 0;
    s->seq++;
    if (!news)
        return 0;
    e->told_ms = now;
    return !quiet && beep_may(s, now) ? CA_TELL | CA_BEEP : CA_TELL;
}

void ca_i_sent(struct ca_state *s, uint32_t now)
{
    for (int i = 0; i < s->n; i++) {
        struct ca_entry *e = &s->e[i];

        if (now - e->last_ms >= ANSWER_MS || (e->talking && e->seen))
            continue;
        e->talking = e->seen = 1;
        s->seq++;
    }
}

int ca_unseen(const struct ca_state *s)
{
    int k = 0;

    for (int i = 0; i < s->n; i++)
        k += !s->e[i].seen;
    return k;
}

void ca_seen(struct ca_state *s, int i)
{
    for (int k = 0; k < s->n; k++)
        if ((i < 0 || k == i) && !s->e[k].seen) {
            s->e[k].seen = 1;
            s->seq++;
        }
}

void ca_clear(struct ca_state *s)
{
    s->n = 0;
    s->seq++;
}
