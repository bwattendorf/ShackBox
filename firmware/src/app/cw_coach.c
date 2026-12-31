/* The CW coach's reading and advice: see cw_coach.h */
#include <string.h>
#include "cw_coach.h"
#include "cw_fix.h"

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

static void add(char *to, int cap, const char *more)
{
    int n = (int)strlen(to);

    put(to + n, cap - n, more);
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

#define CALLS 4
struct reader {
    char before[CWC_TEXT];              /* the word before */
    int want;                           /* what the word before announced */
    int qth_words;
    char part[CWC_CALL];                /* a call after DE with characters not read */
    char run[CALLS][CWC_CALL];          /* the calls sent one after the other behind it */
    int runs;
};

static void their_call(struct cw_coach_heard *h, const char *w, int guess)
{
    if (guess && same(h->call, w))
        return;                         /* read whole before */
    put(h->call, sizeof h->call, w);
    h->guess = (unsigned char)guess;
}

/* the words after NAME and QTH that are not one */
static int filler(const char *w)
{
    return same(w, "IS") || same(w, "HR") || same(w, "HERE") || same(w, "ES") || same(w, "=") || same(w, "NAME") ||
           same(w, "QTH") || same(w, "OP");
}

/* The call of a run ("K1ABNN K1ABC K1ABC"): the one the others are nearest
 * to; between two alike a usual one (at most three letters at its end), then
 * the later. */
static void best_of_run(struct cw_coach_heard *h, const struct reader *r)
{
    int best = 0, least = 1000, differ = 0, again = 0;

    for (int i = 0; i < r->runs; i++) {
        const char *c = r->run[i];
        int n = (int)strlen(c), far = 0, twice = 0;

        for (int k = 0; k < r->runs; k++) {
            far += 2 * cw_fix_far(r->run[k], c, 6);
            twice += k != i && same(r->run[k], c);
            differ |= !same(r->run[k], c);
        }
        far += n > 4 && letter(c[n - 1]) && letter(c[n - 2]) && letter(c[n - 3]) && letter(c[n - 4]);
        if (far <= least)
            least = far, best = i, again = twice;
    }
    if (r->runs)
        their_call(h, r->run[best], differ && !again);
}

/* "K1A BC" is K1ABC when that is in the run, or comes next */
static int longer(const struct reader *r, const char *const *w, int n, char *out)
{
    char whole[3 * CWC_TEXT];

    whole[0] = 0;
    for (int k = 0; k < n; k++) {
        add(whole, sizeof whole, w[k]);
        if (!k || strlen(whole) >= CWC_CALL || !cw_coach_is_call(whole, (int)strlen(whole)))
            continue;
        for (int i = 0; i <= r->runs; i++)
            if (i < r->runs ? same(whole, r->run[i]) : k + 1 < n && same(whole, w[k + 1])) {
                put(out, CWC_CALL, whole);
                return k + 1;
            }
    }
    return 0;
}

/* behind DE: the waiting words as a call, whole, in pieces ("K1 AB C") or
 * near one of the run already. How many of them it took, and the call in
 * @out; 0: no call here */
static int run_call(const struct reader *r, const char *const *w, int n, const char *mine, char *out)
{
    char spaced[3 * CWC_TEXT], whole[3 * CWC_TEXT];
    int l = longer(r, w, n, out);

    if (l && !same(out, mine))
        return l;
    spaced[0] = whole[0] = 0;
    for (int k = 0; k < n; k++) {
        if (k && (same(w[k], "DE") || same(w[k], "K") || same(w[k], "KN") || cw_coach_is_call(w[k], (int)strlen(w[k]))))
            return 0;
        if (k)
            add(spaced, sizeof spaced, " ");
        add(spaced, sizeof spaced, w[k]);
        add(whole, sizeof whole, w[k]);
        if (mine[0] && cw_fix_far(spaced, mine, 2) <= 2)
            return 0;
        if (cw_coach_is_call(whole, (int)strlen(whole))) {
            int near = !k || (!r->runs && k == 1);

            for (int i = 0; i < r->runs && !near; i++)
                near = cw_fix_far(spaced, r->run[i], 4) <= 4;
            if (near) {
                put(out, CWC_CALL, whole);
                return k + 1;
            }
        }
        for (int i = 0; i < r->runs; i++)
            if (cw_fix_far(spaced, r->run[i], 4) <= 4) {
                put(out, CWC_CALL, r->run[i]);
                return k + 1;
            }
    }
    return 0;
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
        their_call(h, w, 0);
        r->want = WANT_NONE;
    } else if (call && same(r->before, w))
        their_call(h, w, 0);            /* sent twice, with no DE */
    else if (r->want == WANT_CALL && strchr(w, '*') && strlen(w) < CWC_CALL) {
        char whole[CWC_CALL];

        if (cw_fix_merge(r->part, w, whole, sizeof whole) && !same(whole, mycall))
            their_call(h, whole, 1);
        put(r->part, sizeof r->part, w);
    }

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

/* the next whole word of @text, upper case; 0: no more. One too long for a
 * word is left out */
static int next_word(const char **text, char w[CWC_TEXT])
{
    int n = 0;

    for (; **text; (*text)++) {
        int c = up(**text);

        if (!(c <= ' ' || c == ',' || c == '.' || c == ';')) {
            if (n < CWC_TEXT)
                n++;
            if (n < CWC_TEXT)
                w[n - 1] = (char)c;
            continue;
        }
        if (n && n < CWC_TEXT) {
            w[n] = 0;
            return 1;
        }
        n = 0;
    }
    return 0;
}

void cw_coach_read(struct cw_coach_heard *h, const char *mycall, const char *text)
{
    struct reader r;
    char w[3][CWC_TEXT], mine[CWC_TEXT], out[CWC_TEXT], rest[CWC_TEXT];
    int have = 0, i = 0;

    for (; mycall && mycall[i] && i < (int)sizeof mine - 1; i++)
        mine[i] = (char)up(mycall[i]);
    mine[i] = 0;
    memset(&r, 0, sizeof r);
    new_over(h);
    for (;;) {
        const char *const p[3] = { w[0], w[1], w[2] };
        int used;

        while (have < 3 && next_word(&text, w[have]))
            have++;
        if (!have)
            return;
        if ((r.want == WANT_CALL || r.runs) && (used = run_call(&r, p, have, mine, out)) > 0) {
            r.want = WANT_NONE;
            word(h, &r, mine, out);
            if (r.runs < CALLS)
                put(r.run[r.runs++], CWC_CALL, out);
            best_of_run(h, &r);
            goto taken;
        }
        r.runs = 0;
        used = cw_fix_word(p, have, mine, h->call, r.want == WANT_NAME || r.want == WANT_QTH, out, sizeof out, rest);
        word(h, &r, mine, out);
        if (rest[0]) {                  /* two run together: the second one next */
            put(w[0], sizeof w[0], rest);
            continue;
        }
taken:
        have -= used;
        for (int k = 0; k < have; k++)
            memcpy(w[k], w[k + used], sizeof w[0]);
    }
}

int cw_coach_quiet_ms(int wpm)
{
    int ms = wpm > 0 ? 4 * 8400 / wpm : 0;      /* four gaps between words */

    return ms > 3000 ? ms : 3000;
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

static int hold(const struct cw_coach_heard *h)
{
    return h->quiet ? CWA_QUIET : CWA_HOLD;
}

int cw_coach_advice(const struct cw_coach_heard *h, const struct cw_coach_qso *q, const char *mycall)
{
    int take = h->call[0] && !same(h->call, q->call);

    if (!mycall[0])
        return CWA_NO_CALL_OF_MINE;
    if (q->step >= 3)
        return CWA_DONE;
    if (q->waiting)
        return q->step == 1 ? (q->answer ? CWA_WAIT_REPORT : CWA_WAIT) : q->answer ? CWA_WAIT_73 : CWA_WAIT_REPORT;
    if (h->qrs && !h->to_other)
        return CWA_SLOWER;
    if (h->agn && !h->to_other && q->step)
        return CWA_AGAIN;
    /* they are further than the page: the message was sent by hand */
    if (h->to_me && ((!q->step && (!q->answer || q->call[0])) || (q->step == 1 && h->end && h->rst[0] && !h->report)))
        return CWA_GO_NEXT;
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
        return h->words && !h->ended ? hold(h) : CWA_SEND_CALL;
    }
    if (q->step == 1) {                 /* our call, or our CQ, went out */
        if (h->to_other && !h->to_me)
            return CWA_BUSY;
        if (!q->answer && take && !q->call[0])
            return CWA_TAKE;
        if (!h->to_me && !h->report && !(h->words && !q->answer && q->call[0]))
            return CWA_NO_ANSWER;
        return h->ended ? CWA_SEND_REPORT : hold(h);
    }
    if (h->to_other && !h->to_me)
        return CWA_BUSY;
    if (h->end)
        return CWA_BYE;
    if (!h->to_me && !h->report)
        return CWA_NO_ANSWER;
    return h->ended ? CWA_SEND_73 : hold(h);
}
