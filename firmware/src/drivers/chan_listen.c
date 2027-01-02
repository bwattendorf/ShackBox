/* Is anybody on this frequency: see chan_listen.h */
#include <string.h>
#include "chan_listen.h"

#define UNITS(db) ((int32_t)((db) * CHAN_UNITS_X100 * 256 / 100))     /* dB in the floor's 1/256 units */

void chan_listen_init(struct chan_listen *l)
{
    memset(l, 0, sizeof *l);
}

/* listened to from here on, what was heard before gone; the floor stays */
static void from_here(struct chan_listen *l, uint32_t ms)
{
    l->since = ms;
    l->heard_ms = 0;
    l->fresh = 0;
    l->over_ms4 = 0;
}

static uint32_t apart(uint32_t a, uint32_t b)
{
    return a > b ? a - b : b - a;
}

static void moved(struct chan_listen *l, const struct chan_read *r)
{
    int same = l->known && l->mode == r->mode && l->set == r->set;

    if (same && l->floor_ok) {
        l->was_ok = 1;
        l->was = l->floor;
        l->was_at = r->ms;
        l->was_hz = l->hz;
    }                                   /* turned through without a stop: the one before stays */
    if (!same || apart(r->hz, l->was_hz) >= CHAN_DOUBT_HZ)
        l->was_ok = 0;
    l->known = 1;
    l->hz = r->hz;
    l->mode = r->mode;
    l->set = r->set;
    l->floor_ok = 0;
    l->busy = 0;
    l->n = r->n;
    from_here(l, r->ms);
}

static void floor_step(struct chan_listen *l, int32_t v, uint32_t dt, int over)
{
    if (!l->heard_ms)
        l->avg = v;                     /* the first one since it listens */
    else
        l->avg += (v - l->avg) * (int32_t)dt / (int32_t)(CHAN_SMOOTH_MS + dt);
    if (l->heard_ms < CHAN_SMOOTH_MS)
        return;                         /* one reading's chance, not a level */
    if (!l->floor_ok)
        l->high = l->avg;
    if (l->avg < l->high - UNITS(CHAN_OVER_DB)) {       /* what was there has just stopped: it was somebody */
        l->high = l->avg;
        l->busy = 1;
        l->busy_at = l->read_at;
    }
    if (!l->floor_ok || l->avg < l->floor) {
        l->floor_ok = 1;
        l->floor = l->avg;
    } else {                            /* UNITS(1) in CHAN_RISE_MS; 256ths, so no step is lost at 10 ms */
        int32_t up = UNITS(1) * (int32_t)dt / CHAN_RISE_MS;

        if (over) {
            l->rise_ms += dt;
            up = UNITS(1) * (int32_t)l->rise_ms / (CHAN_RISE_MS * CHAN_RISE_SLOW);
            if (up)
                l->rise_ms = 0;
        }
        l->floor = l->floor + up < l->avg ? l->floor + up : l->avg;
    }
    l->high -= UNITS(1) * (int32_t)dt / CHAN_RISE_MS;
    if (l->high < l->floor)
        l->high = l->floor;
}

void chan_listen_step(struct chan_listen *l, const struct chan_read *r)
{
    uint32_t dt;
    int over;

    if (!l->known || r->hz != l->hz || r->mode != l->mode || r->set != l->set)
        moved(l, r);
    if (!r->on) {
        l->on = 0;
        from_here(l, r->ms);
        return;
    }
    if (!l->on) {
        l->on = 1;
        l->n = r->n;                    /* one from before says nothing */
        from_here(l, r->ms);
    }
    if (l->busy && r->ms - l->busy_at > 60000u)
        l->busy = 0;                    /* long over (and r->ms going round never makes it new) */
    if (l->was_ok && r->ms - l->was_at > CHAN_DOUBT_OLD_MS)
        l->was_ok = 0;
    if (l->fresh && r->ms - l->read_at > CHAN_DEAD_MS)
        from_here(l, r->ms);            /* the readings stopped: listened to anew from the next */
    if (r->n == l->n)
        return;
    l->n = r->n;
    if (r->level < 0 || r->there_ms < r->settle_ms || (int32_t)(r->ms - l->since) < r->settle_ms) {
        l->fresh = 0;
        l->heard_ms = 0;
        return;
    }
    dt = l->fresh ? r->ms - l->read_at : 0;
    l->fresh = 1;
    l->read_at = r->ms;
    over = r->loud || r->quiet || r->call ||
           (l->floor_ok && r->level * 256 > l->floor + UNITS(CHAN_OVER_DB));
    floor_step(l, r->level * 256, dt, over);
    l->heard_ms += dt;
    l->over_ms4 += over ? (int)dt * 4 : -(int)dt;
    if (l->over_ms4 < 0)
        l->over_ms4 = 0;
    if (l->over_ms4 > CHAN_TRIP_MS * 8)
        l->over_ms4 = CHAN_TRIP_MS * 8;
    if (over && l->over_ms4 >= CHAN_TRIP_MS * 4) {
        l->busy = 1;
        l->busy_at = r->ms;
    }
}

void chan_listen_shape(struct chan_listen *l, uint32_t ms, int found)
{
    if (found && chan_listen_settled(l)) {
        l->busy = 1;
        l->busy_at = ms;
    }
}

int chan_listen_settled(const struct chan_listen *l)
{
    return l->on && l->fresh;
}

int chan_listen_state(const struct chan_listen *l, uint32_t ms, uint32_t want_ms)
{
    if (!l->known || !l->on)
        return CHAN_L_UNKNOWN;
    if (l->busy && ms - l->busy_at < want_ms)
        return CHAN_L_BUSY;
    if (!l->fresh || ms - l->read_at > CHAN_DEAD_MS || !l->floor_ok || l->heard_ms < want_ms)
        return CHAN_L_UNKNOWN;
    if (l->was_ok && l->floor > l->was + UNITS(CHAN_DOUBT_DB) && l->heard_ms < CHAN_DOUBT_MS)
        return CHAN_L_UNKNOWN;          /* noise so much stronger than next door: a long burst, perhaps */
    return CHAN_L_FREE;
}

/* ------------------------------------------------------------ the wait */

void chan_wait_begin(struct chan_wait *w)
{
    memset(w, 0, sizeof *w);
}

int chan_wait_step(struct chan_wait *w, const struct chan_listen *l, uint32_t ms)
{
    uint32_t dt = w->going ? ms - w->at : 0;
    int s;

    w->going = 1;
    w->at = ms;
    if (w->anyway)
        return w->now = CHAN_W_GO;
    if (w->hz != l->hz) {               /* the operator turned the dial: another frequency, another wait */
        if (w->hz)
            w->heard = 1;
        w->hz = l->hz;
        w->held = 0;
    }
    if (w->held >= CHAN_GIVE_UP_MS)
        return w->now = CHAN_W_GIVE_UP;
    s = chan_listen_state(l, ms, w->calls && !w->heard ? CHAN_AGAIN_MS : CHAN_FIRST_MS);
    if (s == CHAN_L_FREE)
        return w->now = CHAN_W_GO;
    if (s == CHAN_L_BUSY)
        w->heard = 1;
    if (!w->calls || ms - w->last >= CHAN_REPEAT_MS)
        w->held += dt;
    return w->now = s == CHAN_L_BUSY ? CHAN_W_BUSY : CHAN_W_LISTEN;
}

void chan_wait_sent(struct chan_wait *w, uint32_t ms)
{
    w->calls = 1;
    w->heard = 0;
    w->last = ms;
}

void chan_wait_anyway(struct chan_wait *w)
{
    w->anyway = 1;
}

int chan_wait_offer(const struct chan_wait *w)
{
    return !w->anyway && ((w->now == CHAN_W_BUSY && w->held >= CHAN_ANYWAY_MS) ||
                          (w->now == CHAN_W_LISTEN && w->held >= CHAN_ANYWAY_LATE_MS));
}

/* ------------------------------------------------------------ our own transmission */

int chan_own_step(struct chan_own *o, int tx, int reading, int there_ms)
{
    if (tx)
        o->wait = 1;
    else if (reading && there_ms >= CHAN_OWN_MS)
        o->wait = 0;
    return o->wait;
}
