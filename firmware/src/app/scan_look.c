/* The scans' eye: see scan_look.h. Receive only. */
#include "scan_look.h"
#include "dv_look.h"
#include "fm_sql.h"
#include "radio.h"

struct scan_look_count scan_look_count;

#define EARLY (-1)                      /* of the channel before yet, or may be */

void scan_look_begin(struct scan_look *l, uint32_t hz, int mode)
{
    l->hz = hz;
    l->mode = mode;
    l->last = SCAN_LOOK_NONE;
    l->empty = l->signal = l->seen = l->tone = l->there = 0;
    scan_look_count.tuned++;
}

int scan_draw_due(struct scan_draw *d, int hopping, uint32_t now, uint32_t every)
{
    if (hopping && d->held && now - d->at < every)
        return 0;
    d->at = now;
    d->held = 1;
    return 1;
}

int scan_look_sql_open(int mode, int sql, int quiet)
{
    if (mode >= RADIO_DV)
        return 0;                       /* silent without a call, SQL or not */
    return (mode == RADIO_FM || mode == RADIO_AM) && quiet >= 0 ? sql <= 0 : sql < 127;
}

/* AM: the carrier reading, where the DSP's program has one (#288), and from
 * the middle of SQL up the S-meter too */
static int am_says(const struct radio_look *r, const struct scan_sql *q)
{
    int s = q->sql < 127 ? SCAN_LOOK_NONE : q->s_over ? SCAN_LOOK_SIGNAL : q->s_near ? SCAN_LOOK_NEITHER : SCAN_LOOK_EMPTY;

    if (r->quiet < 0)
        return s;                       /* below the middle: open whatever comes in */
    if (q->sql <= 0)
        return SCAN_LOOK_NONE;
    if (r->quiet <= SCAN_FM_EMPTY)
        return SCAN_LOOK_EMPTY;
    if (q->sql >= 127 && s != SCAN_LOOK_SIGNAL)
        return s;
    return r->quiet >= fm_sql_threshold(q->sql) ? SCAN_LOOK_SIGNAL : SCAN_LOOK_NEITHER;
}

int scan_look_says(const struct radio_look *r, const struct scan_sql *q)
{
    int s_sql = q->sql >= 127;          /* radio.c squelch(): from here on the S-meter counts */
    int t;

    if (!r->locked || r->smeter < 0)
        return SCAN_LOOK_NONE;
    if (r->mode == RADIO_AM)
        return am_says(r, q);
    if (r->mode != RADIO_FM || q->sql <= 0 || r->quiet < 0)
        return SCAN_LOOK_NONE;
    t = fm_sql_threshold(q->sql);
    if (r->quiet < t)
        return r->quiet <= SCAN_FM_EMPTY ? SCAN_LOOK_EMPTY : SCAN_LOOK_NEITHER;
    if (s_sql && (r->there_ms < SCAN_FM_S_MS || !q->s_over))
        return SCAN_LOOK_NEITHER;       /* a carrier: strong enough? */
    return SCAN_LOOK_SIGNAL;
}

/* ... and EARLY while it may still be of the channel before */
static int judge(const struct radio_look *r, const struct scan_sql *q)
{
    int from = (r->mode == RADIO_FM ? SCAN_FM_MS : SCAN_AM_MS) + (r->jump ? SCAN_JUMP_MS : 0);
    int what = scan_look_says(r, q);

    return what != SCAN_LOOK_NONE && r->there_ms < from ? EARLY : what;
}

void scan_look_feed(struct scan_look *l, uint32_t now, const struct radio_look *r, const struct scan_sql *q)
{
    int what;

    scan_look_count.polls++;
    if (r->n == l->n)
        return;
    l->n = r->n;
    if (r->hz != l->hz || r->mode != l->mode || (what = judge(r, q)) == SCAN_LOOK_NONE)
        return;
    l->at = now;
    l->last = what;
    l->there = r->there_ms;
    if (what == EARLY)
        return;
    l->tone = q->tone && r->mode == RADIO_FM;
    l->empty = what == SCAN_LOOK_EMPTY ? l->empty + 1 : 0;
    l->signal = what == SCAN_LOOK_SIGNAL ? l->signal + 1 : 0;
    if (what != SCAN_LOOK_EMPTY)
        l->seen = 1;
}

int scan_look_empty(const struct scan_look *l)
{
    return !l->seen && l->empty >= SCAN_EMPTY_N;
}

int scan_look_signal(const struct scan_look *l)
{
    return !l->tone && l->signal >= SCAN_SIGNAL_N;
}

int scan_look_stale_open(const struct scan_look *l, uint32_t now)
{
    return (l->last == SCAN_LOOK_EMPTY || l->last == EARLY || (l->tone && l->there < SCAN_TONE_FROM_MS)) &&
           now - l->at < SCAN_OLD_MS;
}

uint32_t scan_look_dwell(const struct scan_look *l, uint32_t now, uint32_t ms)
{
    ms = dv_look_dwell(l->mode, ms);    /* a digital mode's decoder takes longer than a squelch */
    return (l->last == EARLY || (l->tone && l->signal)) && now - l->at < SCAN_OLD_MS && ms < SCAN_LONG_MS ? SCAN_LONG_MS
                                                                                                        : ms;
}
