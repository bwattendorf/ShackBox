/* The CW coach's reading and advice: see cw_coach.h */
#include <string.h>
#include "cw_coach.h"

static int up(int c)
{
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

static int letter(int c)
{
    return c >= 'A' && c <= 'Z';
}

static int digit(int c)
{
    return c >= '0' && c <= '9';
}

static int same(const char *a, const char *b)
{
    return !strcmp(a, b);
}

static void put(char *to, int cap, const char *from)
{
    int i = 0;

    for (; from[i] && i < cap - 1; i++)
        to[i] = from[i];
    to[i] = 0;
}

void cw_coach_clear(struct cw_coach_heard *h)
{
    memset(h, 0, sizeof *h);
}

/* one part of a call, no '/': letters or a digit first, then a digit, then
 * one to four letters to the end */
static int base_call(const char *w, int n)
{
    int d = n - 1, letters = 0;

    if (n < 3 || n > 8)
        return 0;
    while (d >= 0 && letter(up(w[d])))
        d--;
    if (d < 1 || n - 1 - d < 1 || n - 1 - d > 4 || !digit(w[d]))
        return 0;
    for (int i = 0; i < d; i++) {
        if (!letter(up(w[i])) && !digit(w[i]))
            return 0;
        letters += letter(up(w[i]));
    }
    return letters >= 1;
}

int cw_coach_is_call(const char *w, int n)
{
    int at = 0, found = 0;

    if (n >= CWC_CALL)
        return 0;
    for (int i = 0; i <= n; i++) {
        if (i < n && w[i] != '/') {
            if (!letter(up(w[i])) && !digit(w[i]))
                return 0;
            continue;
        }
        if (i == at)
            return 0;                   /* "/P", "K1ABC/" */
        found |= base_call(w + at, i - at);
        at = i + 1;
    }
    return found;
}

/* "599", "5NN", "579", "55N", "339": R 1..5, S 1..9, T 1..9, N for a 9;
 * into @out as digits */
static int report_of(const char *w, char *out)
{
    char t[4];

    if (strlen(w) != 3 || w[0] < '1' || w[0] > '5')
        return 0;
    for (int i = 0; i < 3; i++) {
        t[i] = w[i] == 'N' && i ? '9' : w[i];
        if (t[i] < '1' || t[i] > '9')
            return 0;
    }
    t[3] = 0;
    memcpy(out, t, 4);
    return 1;
}

static int turn_over(const char *w)
{
    return same(w, "K") || same(w, "KN") || same(w, "BK") || same(w, "SK") || same(w, "CL") || same(w, "<SK>") ||
           same(w, "<KN>") || same(w, "<BK>");
}

/* a new over: what belongs to the last one is gone */
static void new_over(struct cw_coach_heard *h)
{
    h->cq = h->to_me = h->to_other = h->report = h->agn = h->qrs = h->end = h->ended = h->kn = h->words = 0;
    h->last[0] = 0;
}

enum { WANT_NONE, WANT_CALL, WANT_NAME, WANT_QTH };

struct reader {
    char before[CWC_TEXT];              /* the word before */
    int want;                           /* what the word before announced */
    int qth_words;
};

/* the words after NAME and QTH that are not one */
static int filler(const char *w)
{
    return same(w, "IS") || same(w, "HR") || same(w, "HERE") || same(w, "ES") || same(w, "=") || same(w, "NAME") ||
           same(w, "QTH") || same(w, "OP");
}

static void word(struct cw_coach_heard *h, struct reader *r, const char *mycall, const char *w)
{
    int call = cw_coach_is_call(w, (int)strlen(w)), mine = mycall[0] && same(w, mycall);
    char rst[4];

    if (h->ended || (same(w, "CQ") && !h->cq)) {
        new_over(h);
        r->want = WANT_NONE;
        r->before[0] = 0;
    }
    h->words += h->words < 255;
    put(h->last, sizeof h->last, w);

    if (mine)
        h->to_me = 1, h->to_other = 0;
    else if (call && r->want == WANT_CALL) {
        put(h->call, sizeof h->call, w);
        r->want = WANT_NONE;
    } else if (call && same(r->before, w))
        put(h->call, sizeof h->call, w);        /* sent twice, with no DE */

    if (same(w, "DE")) {
        r->want = WANT_CALL;
        if (cw_coach_is_call(r->before, (int)strlen(r->before)) && !same(r->before, mycall))
            h->to_other = !h->to_me;
    } else if (same(w, "CQ"))
        h->cq = 1;
    else if (same(w, "AGN") || same(w, "AGN?") || same(w, "?") || same(w, "RPT"))
        h->agn = 1;
    else if (same(w, "QRS"))
        h->qrs = 1;
    else if (same(w, "73") || same(w, "TU") || same(w, "SK") || same(w, "<SK>") || same(w, "CL"))
        h->end = 1;
    else if (same(w, "NAME") || same(w, "OP"))
        r->want = WANT_NAME;
    else if (same(w, "QTH"))
        r->want = WANT_QTH, r->qth_words = 0;
    else if (report_of(w, rst)) {
        memcpy(h->rst, rst, 4);
        h->report = 1;
        r->want = WANT_NONE;
    } else if (r->want == WANT_NAME && !filler(w) && letter(w[0]) && strlen(w) > 1 && !turn_over(w)) {
        put(h->name, sizeof h->name, w);
        r->want = WANT_NONE;
    } else if (r->want == WANT_QTH && !turn_over(w) && letter(w[0]) && (r->qth_words ? !filler(w) : 1)) {
        /* a town of one or two words ("NEW YORK"), the first not a filler */
        int n = (int)strlen(h->qth);

        if (!filler(w) && (!r->qth_words || !same(r->before, w))) {
            if (!r->qth_words)
                put(h->qth, sizeof h->qth, w);
            else if (n + 1 + (int)strlen(w) < (int)sizeof h->qth) {
                h->qth[n] = ' ';
                put(h->qth + n + 1, (int)sizeof h->qth - n - 1, w);
            }
            if (++r->qth_words == 2)
                r->want = WANT_NONE;
        }
    } else if (r->want != WANT_CALL && !filler(w))
        r->want = WANT_NONE;

    if (turn_over(w)) {
        h->ended = 1;
        h->kn = same(w, "KN") || same(w, "<KN>");
    }
    put(r->before, sizeof r->before, w);
}

void cw_coach_read(struct cw_coach_heard *h, const char *mycall, const char *text)
{
    struct reader r = { "", WANT_NONE, 0 };
    char w[CWC_TEXT], mine[CWC_TEXT];
    int n = 0, i = 0;

    for (; mycall && mycall[i] && i < (int)sizeof mine - 1; i++)
        mine[i] = (char)up(mycall[i]);
    mine[i] = 0;
    new_over(h);
    for (; *text; text++) {
        int c = up(*text), gap = c <= ' ' || c == ',' || c == '.' || c == ';';

        if (!gap) {
            if (n < (int)sizeof w)
                n++;
            if (n < (int)sizeof w)
                w[n - 1] = (char)c;
            continue;
        }
        if (n && n < (int)sizeof w) {   /* (a longer one is no word: left out) */
            w[n] = 0;
            word(h, &r, mine, w);
        }
        n = 0;
    }
}

int cw_coach_meaning(const char *table, const char *word, char *out, int cap)
{
    int n = (int)strlen(word), i = 0;

    out[0] = 0;
    if (!n || cap < 1)
        return 0;
    while (*table) {
        if (!strncmp(table, word, (size_t)n) && table[n] == '=') {
            for (table += n + 1; *table && *table != '|'; table++)
                if (i < cap - 1)
                    out[i++] = *table;
            out[i] = 0;
            return 1;
        }
        while (*table && *table++ != '|')
            ;
    }
    return 0;
}

const char *cw_coach_rst(int snr_db)
{
    return snr_db >= 18 ? "599" : snr_db >= 12 ? "579" : snr_db >= 7 ? "559" : "339";
}

void cw_coach_mark(struct cw_coach_mark *m, const struct cw_coach_heard *h)
{
    m->words = h->words;
    m->ended = h->ended;
}

int cw_coach_answered(const struct cw_coach_mark *m, const struct cw_coach_heard *h)
{
    return h->words != m->words || h->ended != m->ended;
}

void cw_coach_level(int *best, char was[CWC_CALL], const struct cw_coach_heard *h, int snr_db)
{
    if (strcmp(was, h->call)) {
        if (was[0])
            *best = 0;                  /* somebody else (the first call: this same signal) */
        put(was, CWC_CALL, h->call);
    }
    if (snr_db > *best)
        *best = snr_db;
}

int cw_coach_advice(const struct cw_coach_heard *h, const struct cw_coach_qso *q, const char *mycall)
{
    int take = h->call[0] && !same(h->call, q->call);

    if (!mycall[0])
        return CWA_NO_CALL_OF_MINE;
    if (q->step >= 3)
        return CWA_DONE;
    if (q->waiting)
        return CWA_WAIT;
    if (h->qrs && !h->to_other)
        return CWA_SLOWER;
    if (h->agn && !h->to_other && q->step)
        return CWA_AGAIN;
    if (!q->answer && !q->step)
        return CWA_RUN_CQ;
    if (q->answer && !q->step) {        /* looking for a CQ to answer */
        if (h->to_other)
            return CWA_BUSY;
        if (!h->cq && !q->call[0])
            return h->call[0] && h->words ? CWA_TAKE : CWA_LISTEN;
        if (take)
            return CWA_TAKE;
        if (!q->call[0])
            return CWA_LISTEN;          /* a CQ, its call not in yet */
        return h->words && !h->ended ? CWA_HOLD : CWA_SEND_CALL;
    }
    if (q->step == 1) {                 /* our call, or our CQ, went out */
        if (h->to_other && !h->to_me)
            return CWA_BUSY;
        if (!q->answer && take && !q->call[0])
            return CWA_TAKE;
        if (!h->to_me && !h->report && !(h->words && !q->answer && q->call[0]))
            return CWA_NO_ANSWER;
        return h->ended ? CWA_SEND_REPORT : CWA_HOLD;
    }
    if (h->to_other && !h->to_me)
        return CWA_BUSY;
    if (h->end)
        return CWA_BYE;
    if (!h->to_me && !h->report)
        return CWA_NO_ANSWER;
    return h->ended ? CWA_SEND_73 : CWA_HOLD;
}
