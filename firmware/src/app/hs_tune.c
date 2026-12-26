/* The hotspot's hand on the receiver in RF MODE AUTO: see hs_tune.h */
#include "lib.h"
#include "radio.h"
#include "hs_core.h"
#include "hs_tune.h"

int hs_tune_hsm(int m)
{
    switch (m) {
    case RADIO_DV: return HSM_DSTAR;
    case RADIO_DMR: return HSM_DMR;
    case RADIO_YSF: return HSM_YSF;
    case RADIO_P25: return HSM_P25;
    case RADIO_NXDN48:
    case RADIO_NXDN96: return HSM_NXDN;
    case RADIO_M17: return HSM_M17;
    }
    return -1;
}

int hs_tune_radio(int m, int n96)
{
    static const uint8_t r[HSM_N] = { RADIO_DV, RADIO_DMR, RADIO_YSF, RADIO_P25, RADIO_NXDN48, RADIO_M17 };

    if (m < 0 || m >= HSM_N)
        return -1;
    return m == HSM_NXDN && n96 ? RADIO_NXDN96 : r[m];
}

const char *hs_tune_text(int st)
{
    static const char *const t[HST_N] = {
        [HST_OFF] = "off", [HST_START] = "starting", [HST_CHANNEL] = "waits: a code plug channel",
        [HST_RUN] = "running", [HST_HAND] = "waits: the operator has the radio",
        [HST_NONE] = "no enabled mode the radio can take", [HST_BACK] = "going back",
    };

    return st >= 0 && st < HST_N ? t[st] : "?";
}

void hs_tune_init(struct hs_tune *t)
{
    memset(t, 0, sizeof *t);
    hs_auto_init(&t->a, HS_AUTO_DWELL_MS, HS_AUTO_SETTLE_MS);
    t->next = -1;
}

int hs_tune_owned(const struct hs_tune *t)
{
    return t->state == HST_RUN || t->state == HST_BACK;
}

/* ask the radio for HSM_* @m, or with @m < 0 for home: 1 asked. A request
 * by somebody else since we last looked: not asked, theirs stands */
static int ask(struct hs_tune *t, uint32_t hz, int mode, const struct hs_tune_ops *ops, uint32_t now)
{
    unsigned seq;

    if (!ops->request(hz, mode, t->seq, &seq))
        return 0;
    t->seq = seq;
    t->hz = hz;
    t->mode = mode;
    t->waiting = 1;
    t->asked_ms = now;
    return 1;
}

/* the enabled modes the radio takes at @hz */
static unsigned usable(const struct hs_tune *t, const struct hs_tune_in *in, const struct hs_tune_ops *ops, uint32_t hz)
{
    unsigned u = 0;

    for (int m = 0; m < HSM_N; m++)
        if ((in->modes & HSM_BIT(m)) && !(t->refused & HSM_BIT(m)) && ops->mode_ok(hs_tune_radio(m, t->n96), hz))
            u |= HSM_BIT(m);
    return u;
}

static void hand(struct hs_tune *t, const struct hs_tune_in *in, uint32_t now)
{
    t->state = HST_HAND;
    t->hands++;
    t->waiting = 0;
    t->next = -1;
    t->hand_ms = now;
    t->seq = in->seq;
    hs_auto_call_end(&t->a, now);
}

/* the last request: carried out (1), still on its way (0), or refused (-1) */
static int settled(struct hs_tune *t, const struct hs_tune_in *in, uint32_t now)
{
    if (!t->waiting)
        return 1;
    if (in->hz == t->hz && in->mode == t->mode) {
        t->waiting = 0;
        t->syncs = in->syncs;           /* this mode's count from here */
        t->sync_ms = now - HS_TUNE_SYNC_MS;
        return 1;
    }
    if (in->keyed) {
        t->asked_ms = now;              /* the radio takes requests after the transmission */
        return 0;
    }
    return now - t->asked_ms < HS_TUNE_WAIT_MS ? 0 : -1;
}

static void stop(struct hs_tune *t)
{
    t->state = HST_OFF;
    t->waiting = 0;
    t->next = -1;
    t->refused = 0;
    t->failed = 0;
    hs_auto_set(&t->a, 0, 0, 0);
}

/* home, or as near as the radio takes it: OFF, or NONE when AUTO gave up
 * (tried again only after LINK off, or with other modes or another FREQ) */
static void home_now(struct hs_tune *t)
{
    unsigned refused = t->refused;
    int failed = t->failed;

    stop(t);
    if (failed) {
        t->state = HST_NONE;
        t->refused = (uint8_t)refused;
    }
}

static void give_up(struct hs_tune *t, uint32_t now)
{
    t->state = HST_BACK;
    t->failed = 1;
    t->tries = 0;
    t->waiting = 0;
    t->next = -1;
    hs_auto_set(&t->a, 0, 0, now);
}

/* AUTO is over: home, if the radio is where AUTO put it */
static void go_back(struct hs_tune *t, const struct hs_tune_in *in, const struct hs_tune_ops *ops, uint32_t now)
{
    int s;

    if (t->state == HST_OFF)
        return;
    if (t->state == HST_START || t->state == HST_CHANNEL || t->state == HST_NONE ||
        (t->state == HST_HAND && (in->hz != t->hz || t->home_hz == t->hz))) {
        stop(t);                        /* never moved, or as the operator set it since */
        return;
    }
    if (t->state != HST_BACK) {
        int was = t->state, moving = t->waiting;

        t->state = HST_BACK;
        t->tries = 0;
        t->next = -1;
        hs_auto_set(&t->a, 0, 0, now);
        if (was == HST_RUN && (in->seq != t->seq || (!t->waiting && (in->hz != t->hz || in->mode != t->mode)))) {
            stop(t);                    /* the operator's, this very moment */
            return;
        }
        t->seq = in->seq;
        t->waiting = 0;
        if (!moving && in->hz == t->home_hz && in->mode == t->home_mode) {
            stop(t);                    /* (moving: still home, but our request away is under way) */
            return;
        }
    } else if (in->seq != t->seq) {
        stop(t);                        /* tuned by hand meanwhile: theirs */
        return;
    }
    if (t->waiting) {
        s = settled(t, in, now);
        if (s > 0) {
            home_now(t);
            return;
        }
        if (!s)
            return;
        t->waiting = 0;
    }
    if (in->keyed)
        return;                         /* after the transmission */
    if (t->tries >= HS_TUNE_TRIES) {
        t->refusals++;
        home_now(t);                    /* the radio does not take it: it stays, and is the operator's */
        return;
    }
    if (ask(t, t->home_hz, t->home_mode, ops, now))
        t->tries++;
}

static void start(struct hs_tune *t, const struct hs_tune_in *in, const struct hs_tune_ops *ops, uint32_t now)
{
    uint32_t hz = in->freq ? in->freq : in->hz;
    int m;

    if (t->state == HST_OFF || in->hz != t->hz || in->mode != t->mode || in->seq != t->seq || in->keyed || !in->rx) {
        /* moving, or keyed: from when it is still */
        t->state = HST_START;
        t->hz = in->hz;
        t->mode = in->mode;
        t->seq = in->seq;
        t->quiet_ms = now;
        return;
    }
    if (in->channel) {
        t->state = HST_CHANNEL;
        t->quiet_ms = now;
        return;
    }
    if (now - t->quiet_ms < HS_TUNE_QUIET_MS)
        return;
    t->n96 = in->mode == RADIO_NXDN96;
    t->refused = 0;
    hs_auto_set(&t->a, usable(t, in, ops, hz), 1, now);
    if (hs_auto_mode(&t->a) < 0) {
        t->state = HST_NONE;
        return;
    }
    t->home_hz = in->hz;
    t->home_mode = in->mode;
    m = hs_auto_mode(&t->a);
    if (hs_tune_hsm(in->mode) >= 0 && (usable(t, in, ops, hz) & HSM_BIT(hs_tune_hsm(in->mode))) && t->a.last < 0) {
        m = hs_tune_hsm(in->mode);      /* nothing heard yet: from the mode it is in */
        hs_auto_put(&t->a, m, now);
    }
    t->state = HST_RUN;                 /* owned from before the radio moves */
    t->next = -1;
    if (hz == in->hz && hs_tune_radio(m, t->n96) == in->mode) {
        t->syncs = in->syncs;
        t->sync_ms = now - HS_TUNE_SYNC_MS;
        return;                         /* there already */
    }
    if (!ask(t, hz, hs_tune_radio(m, t->n96), ops, now)) {
        t->state = HST_OFF;             /* the operator, this very moment: from the start */
        hs_auto_set(&t->a, 0, 0, now);
    }
}

void hs_tune_poll(struct hs_tune *t, const struct hs_tune_in *in, const struct hs_tune_ops *ops, uint32_t now)
{
    uint32_t hz;
    unsigned u;
    int m, s;

    if (!in->on || !(in->modes & HSM_ALL) || t->state == HST_BACK) {
        go_back(t, in, ops, now);       /* BACK is finished even if AUTO is asked for again */
        return;
    }
    if (t->state == HST_NONE) {         /* another FREQ, or other modes: tried again */
        if (usable(t, in, ops, in->freq ? in->freq : in->hz))
            t->state = HST_OFF;
        return;
    }
    if (t->state == HST_OFF || t->state == HST_START || t->state == HST_CHANNEL) {
        start(t, in, ops, now);
        return;
    }
    hz = in->freq ? in->freq : t->hz;
    if (t->state == HST_HAND) {
        if (in->seq != t->seq || in->keyed || in->busy || in->channel || in->hz != hz || hs_tune_hsm(in->mode) < 0) {
            t->seq = in->seq;
            t->hand_ms = now;
            return;
        }
        if (now - t->hand_ms < HS_TUNE_HAND_MS)
            return;
        t->state = HST_RUN;             /* back on the hotspot's frequency, left alone */
        t->hz = in->hz;
        t->mode = in->mode;
        t->refused = 0;
        t->syncs = in->syncs;
        t->sync_ms = now - HS_TUNE_SYNC_MS;
        hs_auto_set(&t->a, usable(t, in, ops, hz), 1, now);
        hs_auto_put(&t->a, hs_tune_hsm(in->mode), now);
        return;
    }
    /* HST_RUN */
    if (in->seq != t->seq || in->channel) {
        hand(t, in, now);
        return;
    }
    s = settled(t, in, now);
    if (!s)
        return;
    if (s < 0) {                        /* not taken: that mode left out, the radio as it is */
        m = hs_tune_hsm(t->mode);
        t->refusals++;
        t->waiting = 0;
        t->hz = in->hz;
        t->mode = in->mode;
        if (m >= 0)
            t->refused |= HSM_BIT(m);
        u = usable(t, in, ops, hz);
        if (!u) {                       /* nothing left: home */
            give_up(t, now);
            return;
        }
        hs_auto_set(&t->a, u, 1, now);
        t->next = (int8_t)hs_auto_mode(&t->a);
    } else if (in->hz != t->hz || in->mode != t->mode) {
        hand(t, in, now);               /* moved with no request (the radio task's own) */
        return;
    }
    if (in->syncs != t->syncs) {        /* the decoder hears its mode: a call may begin */
        t->syncs = in->syncs;
        t->sync_ms = now;
    }
    if (hs_auto_set(&t->a, usable(t, in, ops, hz), 1, now))
        t->next = (int8_t)hs_auto_mode(&t->a);     /* the modes enabled changed */
    if (in->keyed) {
        hs_auto_poll(&t->a, 1, now, 0);
        return;                         /* never a request while keyed */
    }
    if (hs_auto_mode(&t->a) < 0) {      /* the other modes all refused, this one turned off */
        give_up(t, now);
        return;
    }
    m = t->next;
    if (m < 0 && hz != t->hz && !in->busy)
        m = hs_auto_mode(&t->a);        /* SETUP's FREQ changed */
    if (m < 0 && !hs_auto_poll(&t->a, in->busy || now - t->sync_ms < HS_TUNE_SYNC_MS, now, &m))
        return;
    if (hz == in->hz && hs_tune_radio(m, t->n96) == in->mode) {
        t->next = -1;
        t->mode = in->mode;
        t->hz = in->hz;
        return;
    }
    if (ask(t, hz, hs_tune_radio(m, t->n96), ops, now)) {
        t->next = -1;
        t->steps++;
    }                                   /* else the operator's request: seen next tick */
}

void hs_tune_heard(struct hs_tune *t, int m, uint32_t now)
{
    if (t->state != HST_RUN || m < 0 || m >= HSM_N || !hs_auto_is_auto(&t->a))
        return;
    if (m != hs_auto_mode(&t->a)) {     /* the call began as the radio was sent on: back to it */
        if (!(t->a.enabled & HSM_BIT(m)))
            return;
        hs_auto_put(&t->a, m, now);
        t->next = (int8_t)m;
    }
    hs_auto_call_begin(&t->a, now);
}

void hs_tune_over(struct hs_tune *t, uint32_t now)
{
    if (hs_auto_held(&t->a))
        hs_auto_call_end(&t->a, now);
}

int hs_tune_go(struct hs_tune *t, int m, uint32_t now)
{
    if (t->state != HST_RUN || m < 0 || m >= HSM_N || !(t->a.enabled & HSM_BIT(m)) || hs_auto_held(&t->a))
        return -1;
    if (!t->waiting && t->next < 0 && t->mode == hs_tune_radio(m, t->n96))
        return 1;
    if (hs_auto_mode(&t->a) != m || (t->mode != hs_tune_radio(m, t->n96) && t->next < 0)) {
        hs_auto_put(&t->a, m, now);
        t->next = (int8_t)m;
    }
    return 0;
}

int hs_tune_tx_mode(const struct hs_tune *t, int tx_mode)
{
    return hs_auto_is_auto(&t->a) && t->a.last >= 0 && (t->a.enabled & HSM_BIT(t->a.last)) ? t->a.last : tx_mode;
}
