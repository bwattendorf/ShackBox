/* An antenna tuner's tune, the sequence: see tuner.h */
#include "tuner.h"

#define SETTLE_IN_MS 40                 /* the carrier's rise, before its first reading */
#define BEFORE_MS    500                /* @before from what there is by then */
#define STEP_MS      200                /* a poll counts as at most this much of standing still */
#define GOOD         12                 /* SWR 1.2: neither firmware tunes under it */
#define POOR         TUNER_POOR
#define MOVED        3                  /* 0.3 */

static void end(struct tuner *t, int state, int why)
{
    t->state = state;
    t->why = why;
}

void tuner_init(struct tuner *t)
{
    *t = (struct tuner){ .state = TUNER_IDLE, .mw = -1 };
}

int tuner_running(const struct tuner *t)
{
    return t->state == TUNER_ASKED || t->state == TUNER_CARRIER || t->state == TUNER_SETTLED;
}

int tuner_want(const struct tuner *t)
{
    return t->state == TUNER_ASKED || t->state == TUNER_CARRIER;
}

int tuner_left_s(const struct tuner *t)
{
    return !tuner_want(t) || t->on_ms >= TUNER_MAX_MS ? 0 : (TUNER_MAX_MS - t->on_ms + 999) / 1000;
}

int tuner_half_done(const struct tuner *t)
{
    if (t->type == TUNER_BY_HAND)
        return 0;                       /* its knobs stay where they were left */
    if (t->state == TUNER_STOPPED || t->state == TUNER_NO_POWER)
        return t->on_ms > 0;
    return (t->state == TUNER_CUT && t->why == TUNER_W_PROTECT) || (t->state == TUNER_TIMEOUT && t->why == TUNER_W_LONG);
}

int tuner_ask(struct tuner *t, const struct tuner_ask *a)
{
    int why = a->type <= TUNER_OFF || a->type >= TUNER_TYPES ? TUNER_W_OFF
              : !a->open ? TUNER_W_LOCKED
              : !a->tx_on ? TUNER_W_TX_OFF
              : !a->hand ? TUNER_W_HAND
              : a->busy ? TUNER_W_BUSY
              : !a->band_ok || a->hz > TUNER_MAX_HZ ? TUNER_W_BAND
              : a->pct < TUNER_MIN_PCT ? TUNER_W_WEAK : TUNER_W_NONE;

    if (tuner_running(t))
        return 0;
    tuner_init(t);
    if (why != TUNER_W_NONE) {
        end(t, TUNER_REFUSED, why);
        return 0;
    }
    t->state = TUNER_ASKED;
    t->type = a->type;
    t->hz = a->hz;
    t->mode = a->mode;
    t->touches = a->touches;
    return 1;
}

void tuner_stop(struct tuner *t)
{
    if (tuner_want(t))
        end(t, TUNER_STOPPED, TUNER_W_TOUCH);
}

/* what of @in ends it at once, TUNER_W_NONE nothing */
static int stopped_by(const struct tuner *t, const struct tuner_in *in)
{
    return in->closed ? TUNER_W_PAGE
           : !in->tx_on ? TUNER_W_TX_OFF
           : in->ptt ? TUNER_W_PTT
           : in->hz != t->hz || in->mode != t->mode ? TUNER_W_MOVED
           : in->touches != t->touches ? TUNER_W_TOUCH : TUNER_W_NONE;
}

static int apart(int a, int b)
{
    return a > b ? a - b : b - a;
}

/* a reading: @before first, then whether it stands still and has moved */
static void reading(struct tuner *t, int swr, int dt)
{
    int slack = t->ref / 10 > 1 ? t->ref / 10 : 1;     /* 0.1, or a tenth of a high one */

    if (t->ref && apart(swr, t->ref) <= slack) {
        t->still_ms += dt < STEP_MS ? dt : STEP_MS;
        t->agree++;
    } else {
        t->ref = swr;
        t->still_ms = 0;
        t->agree = 1;
    }
    t->swr = swr;
    if (!t->before && (t->agree >= 3 || t->on_ms >= BEFORE_MS))
        t->before = swr;
    if (t->before && apart(swr, t->before) > MOVED && apart(swr, t->before) > t->before / 10)
        t->moved = 1;
}

/* the SWR says that the tuner is done */
static int settled(const struct tuner *t)
{
    if (t->type == TUNER_BY_HAND)       /* a hand rests on the way: only a good one ends it */
        return t->before && t->swr <= TUNER_HAND_GOOD && t->still_ms >= TUNER_HAND_STILL_MS;
    return t->before && t->still_ms >= TUNER_STILL_MS && (t->moved || t->before <= GOOD);
}

static void carrier(struct tuner *t, const struct tuner_in *in)
{
    t->on_ms += in->dt_ms;
    t->mw = in->mw;
    if (t->on_ms >= TUNER_MAX_MS) {
        end(t, TUNER_TIMEOUT, TUNER_W_LONG);
        return;
    }
    if (t->on_ms < SETTLE_IN_MS)
        return;
    t->low_ms = in->mw >= 0 && in->mw < TUNER_MIN_MW ? t->low_ms + in->dt_ms : 0;
    t->dark_ms = in->swr < 10 ? t->dark_ms + in->dt_ms : 0;
    if (in->swr >= 10)
        reading(t, in->swr, in->dt_ms);
    else
        t->still_ms = t->agree = 0;
    if (t->low_ms >= TUNER_LOW_MS)
        end(t, TUNER_NO_POWER, TUNER_W_LOW);
    else if (t->dark_ms >= TUNER_LOW_MS)
        end(t, TUNER_NO_POWER, TUNER_W_NO_READING);
    else if (settled(t)) {
        t->after = t->swr;
        t->wait_ms = 0;
        end(t, TUNER_SETTLED, t->after > POOR ? TUNER_W_POOR : t->moved ? TUNER_W_TUNED : TUNER_W_GOOD);
    } else if (t->type != TUNER_BY_HAND && !t->moved && t->on_ms >= TUNER_START_MS)
        end(t, TUNER_TIMEOUT, TUNER_W_NO_START);
}

void tuner_poll(struct tuner *t, const struct tuner_in *in)
{
    int why = tuner_want(t) ? stopped_by(t, in) : TUNER_W_NONE;

    if (why != TUNER_W_NONE) {
        end(t, TUNER_STOPPED, why);
        return;
    }
    switch (t->state) {
    case TUNER_ASKED:
        t->wait_ms += in->dt_ms;
        if (in->on)
            t->state = TUNER_CARRIER;
        else if (t->wait_ms >= TUNER_WAIT_ON_MS)
            end(t, TUNER_REFUSED, TUNER_W_NO_CARRIER);
        break;
    case TUNER_CARRIER:
        if (in->on)
            carrier(t, in);
        else
            end(t, TUNER_CUT, TUNER_W_PROTECT);
        break;
    case TUNER_SETTLED:                 /* let go: @why is the result's already */
        t->wait_ms += in->dt_ms;
        if (!in->on)
            t->state = TUNER_DONE;
        else if (t->wait_ms >= TUNER_WAIT_OFF_MS)
            end(t, TUNER_CUT, TUNER_W_STUCK);
        break;
    default:
        break;
    }
}

int tuner_pct(int w, int rf_pct, int ceiling_pct)
{
    int p = (w < 1 ? 1 : w > TUNER_W_MAX ? TUNER_W_MAX : w) * 10;

    p = p < rf_pct ? p : rf_pct;
    p = p < ceiling_pct ? p : ceiling_pct;
    return p < 0 ? 0 : p;
}

int tuner_type_of(int saved)
{
    return saved >= TUNER_SAVED_ATU10 && saved < TUNER_SAVED_ATU10 + TUNER_TYPES - 1 ? saved - TUNER_SAVED_ATU10 + 1
                                                                                    : TUNER_OFF;
}

int tuner_type_saved(int type)
{
    return type > TUNER_OFF && type < TUNER_TYPES ? TUNER_SAVED_ATU10 + type - 1 : 0;
}

const char *tuner_name(int type)
{
    return type == TUNER_ATU10 ? "ATU-10" : type == TUNER_T1 ? "T1" : type == TUNER_LDG ? "Z-100+" : 0;
}

int tuner_watts_of(int saved)
{
    return saved >= TUNER_SAVED_1W && saved < TUNER_SAVED_1W + TUNER_W_MAX ? saved - TUNER_SAVED_1W + 1
                                                                          : TUNER_W_DEFAULT;
}

int tuner_watts_saved(int w)
{
    return w >= 1 && w <= TUNER_W_MAX ? TUNER_SAVED_1W + w - 1 : 0;
}

int tuner_bar_pos(int swr)
{
    static const short at[5][2] = { { 10, 0 }, { TUNER_HAND_GOOD, 250 }, { 20, 450 }, { TUNER_POOR, 700 },
                                    { 100, TUNER_BAR_FULL } };
    int i = 0;

    if (swr < 10)
        return -1;
    if (swr >= 100)
        return TUNER_BAR_FULL;
    while (swr > at[i + 1][0])
        i++;
    return at[i][1] + (at[i + 1][1] - at[i][1]) * (swr - at[i][0]) / (at[i + 1][0] - at[i][0]);
}

int tuner_zone(int swr)
{
    return swr < 10 ? TUNER_Z_NONE : swr <= TUNER_HAND_GOOD ? TUNER_Z_GOOD : swr <= POOR ? TUNER_Z_FAIR : TUNER_Z_POOR;
}

void tuner_seen_init(struct tuner_seen *s)
{
    *s = (struct tuner_seen){ .mw = -1 };
}

int tuner_seen_poll(struct tuner_seen *s, const struct tuner *t, const struct tuner_in *in, int ours)
{
    int began = in->on && !s->on, swr = in->swr >= 10 ? in->swr : 0;

    if (!in->on) {
        if (s->on && s->who == TUNER_WHO_OTHER)
            s->after = s->last;         /* where it was left */
        s->on = 0;
        s->swr = 0;
        s->mw = -1;
        return 0;                       /* before, after and best stay */
    }
    if (began) {
        tuner_seen_init(s);
        s->on = 1;
        s->who = tuner_running(t) || ours ? TUNER_WHO_TUNE : TUNER_WHO_OTHER;
    }
    s->on_ms = in->dt_ms > 0 && s->on_ms < TUNER_MAX_MS ? s->on_ms + in->dt_ms : s->on_ms;
    s->mw = in->mw;
    s->swr = swr;
    if (s->who == TUNER_WHO_TUNE) {     /* the sequence's own, as its result's words mean them */
        s->before = t->before;
        s->after = t->after;
    }
    if (!swr || s->on_ms < SETTLE_IN_MS) {
        s->prev = 0;                    /* the carrier's rise, or a gap: nothing to go by */
        return began && s->who == TUNER_WHO_OTHER;
    }
    if (s->who == TUNER_WHO_OTHER && !s->before)
        s->before = swr;
    s->last = swr;
    if (s->prev && (!s->best || (s->prev > swr ? s->prev : swr) < s->best))
        s->best = s->prev > swr ? s->prev : swr;        /* one low reading alone is not a best */
    s->prev = swr;
    return began && s->who == TUNER_WHO_OTHER;
}
