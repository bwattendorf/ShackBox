/* JT9's messages and dials: see jt9_msg.h */
#include "jt9_msg.h"
#include "lib.h"

/* 630 m, 474.2 kHz: "JT9 activity is typically on 474.2 kHz USB dial", its
 * signals 1000 to 1300 Hz above it. The others: the JT9 column of a
 * published list of dial frequencies. Both sources: docs/PROVENANCE.md
 * (JT9.BIN). None is given for 60 m, so there is none here. */
const uint32_t jt9_dials[] = {
    474200, 1839000, 3572000, 7078000, 10140000, 14078000, 18104000, 21078000, 24919000, 28078000, 50312000,
};
const int jt9_dials_n = (int)(sizeof jt9_dials / sizeof jt9_dials[0]);

uint32_t jt9_dial_next(uint32_t hz, int (*can)(uint32_t hz))
{
    int at = 0;

    for (int i = 0; i < jt9_dials_n; i++) {
        uint32_t d = jt9_dials[i], off = d > hz ? d - hz : hz - d;

        if (off && off < hz / 10 && (!can || can(d)))
            return d;                   /* the same band, elsewhere in it */
    }
    while (at < jt9_dials_n && jt9_dials[at] <= hz)
        at++;
    for (int k = 0; k < jt9_dials_n; k++) {
        uint32_t d = jt9_dials[(at + k) % jt9_dials_n];

        if (!can || can(d))
            return d;
    }
    return hz;
}

/* ------------------------------------------------------- the messages */

static int same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

/* @s after @at characters of @out, which holds @cap bytes */
static int put(char *out, int at, int cap, const char *s)
{
    while (*s && at < cap - 1)
        out[at++] = *s++;
    out[at] = 0;
    return at;
}

/* a word of @t from *@i into @out (@cap bytes): its length, 0 no more */
static int word(const char *t, int *i, char *out, int cap)
{
    int n = 0;

    while (t[*i] == ' ')
        ++*i;
    for (; t[*i] && t[*i] != ' '; ++*i)
        if (n < cap - 1)
            out[n++] = t[*i];
    out[n] = 0;
    return n;
}

static int digits(const char *s, int n)
{
    for (int i = 0; i < n; i++)
        if (s[i] < '0' || s[i] > '9')
            return 0;
    return s[n] == 0;
}

/* letters and digits, one of each at least: a call, not a word or a number */
static int is_call(const char *s)
{
    int a = 0, d = 0, n = 0;

    for (; s[n]; n++) {
        if (s[n] >= '0' && s[n] <= '9')
            d++;
        else if (s[n] >= 'A' && s[n] <= 'Z')
            a++;
        else if (s[n] != '/')
            return 0;
    }
    return n >= 3 && a && d;
}

static int is_cq(const char *s)
{
    return same(s, "CQ") || same(s, "QRZ") || same(s, "DE");
}

int jt9_from(const char *text, char call[JT9_CALL], char rest[8])
{
    char first[JT9_CALL];
    int i = 0;

    call[0] = rest[0] = 0;
    if (!word(text, &i, first, sizeof first) || !(is_cq(first) || is_call(first)))
        return -1;
    if (!word(text, &i, call, JT9_CALL))
        return -1;
    if (is_cq(first) && !is_call(call) && !word(text, &i, call, JT9_CALL))
        return -1;                      /* "CQ 123 K1ABC", "CQ DX K1ABC" */
    if (!is_call(call)) {
        call[0] = 0;
        return -1;
    }
    word(text, &i, rest, 8);
    return 0;
}

static int to_us(const char *text, const char *me)
{
    char first[JT9_CALL];
    int i = 0;

    return me[0] && word(text, &i, first, sizeof first) && same(first, me);
}

/* the message that answers @rest */
static int answer_to(const char *rest)
{
    if (rest[0] == 'R' && rest[1] == '-' && digits(rest + 2, 2))
        return JT9_RRR;
    if (rest[0] == '-' && digits(rest + 1, 2))
        return JT9_R_REPORT;
    if (same(rest, "RO") || same(rest, "RRR") || same(rest, "RR73") || same(rest, "73"))
        return same(rest, "RO") ? JT9_RRR : JT9_73;
    return JT9_REPORT;                  /* its grid, or nothing */
}

int jt9_heard(struct jt9_qso *q, const char *text, int snr, uint32_t slot_utc, const char *me, int tap)
{
    struct jt9_qso n = *q;
    char call[JT9_CALL], rest[8];
    int us = to_us(text, me);

    if (jt9_from(text, call, rest) || same(call, me))
        return 0;
    if (!tap && (!us || q->step == JT9_OWN || !(same(call, q->call) || q->step == JT9_CQ)))
        return 0;
    if (!same(call, q->call)) {
        memset(&n, 0, sizeof n);
        put(n.call, 0, sizeof n.call, call);
    }
    if (us && answer_to(rest) == JT9_R_REPORT)
        put(n.got, 0, sizeof n.got, rest);
    else if (us && answer_to(rest) == JT9_RRR && rest[1] == '-')
        put(n.got, 0, sizeof n.got, rest + 1);
    n.step = (uint8_t)(us ? answer_to(rest) : JT9_ANSWER);
    n.snr = (int8_t)(snr > -1 ? -1 : snr < -30 ? -30 : snr);
    if (slot_utc)
        n.parity = (int8_t)(1 - (int)(slot_utc / 60u & 1u));    /* the minutes it does not send in */
    else
        n.parity = -1;
    *q = n;
    return 1;
}

int jt9_make(char out[JT9_TEXT], const struct jt9_qso *q, const char *me, const char *grid, const char *own)
{
    char r[8] = "";
    int at, v = -q->snr;

    out[0] = 0;
    if (!me[0])
        return -1;
    if (q->step == JT9_OWN) {
        put(out, 0, JT9_TEXT, own);
        return own[0] ? 0 : -1;
    }
    if (q->step == JT9_CQ) {
        at = put(out, 0, JT9_TEXT, "CQ ");
        at = put(out, at, JT9_TEXT, me);
    } else {
        if (!q->call[0])
            return -1;
        at = put(out, 0, JT9_TEXT, q->call);
        at = put(out, at, JT9_TEXT, " ");
        at = put(out, at, JT9_TEXT, me);
    }
    at = put(out, at, JT9_TEXT, " ");
    switch (q->step) {
    case JT9_CQ:
    case JT9_ANSWER:
        if (strlen(grid) < 4) {
            out[0] = 0;
            return -1;
        }
        for (int i = 0; i < 4; i++)
            r[i] = grid[i];
        break;
    case JT9_REPORT:
    case JT9_R_REPORT:
        v = v < 1 ? 1 : v > 30 ? 30 : v;
        at = put(out, at, JT9_TEXT, q->step == JT9_REPORT ? "-" : "R-");
        r[0] = (char)('0' + v / 10);
        r[1] = (char)('0' + v % 10);
        break;
    case JT9_RRR:
        put(r, 0, sizeof r, "RRR");
        break;
    default:
        put(r, 0, sizeof r, "73");
        break;
    }
    put(out, at, JT9_TEXT, r);
    return 0;
}

void jt9_next(struct jt9_qso *q, int own)
{
    do
        q->step = (uint8_t)((q->step + 1) % JT9_STEPS);
    while ((q->step == JT9_OWN && !own) || (q->step != JT9_OWN && q->step != JT9_CQ && !q->call[0]));
}
