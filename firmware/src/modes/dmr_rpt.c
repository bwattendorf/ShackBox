/* DMR through a repeater: dmr_rpt.h.
 *
 * The rules, all from ETSI's text:
 *  - 361-1 4.4.1: with a repeater a radio takes its timing entirely from the
 *    repeater's signal; if there is none it first sends the wake-up.
 *  - 361-1 4.5, figures 4.8 and 4.9: a CACH names the channel of the outbound
 *    burst right after it, and of the inbound slot one slot later; its AT bit
 *    says whether that inbound slot is in use.
 *  - 361-1 5.2.2.2 and F: at most N_Wakeup wake-ups, T_SyncWu after each, then
 *    refused; the colour code and the slots within T_TxCCSlot; a free slot
 *    within T_IdleSrch.
 * Of the access rules the most careful one is used: "polite to all". A signal
 * that is not our repeater, or a slot in use, is never sent over. */
#include "dmr_rpt.h"
#include "dmr_l2.h"

#define FRAME   (2 * DMR_RPT_SLOT)
#define AGREE   3                       /* bursts before the clock is believed */
#define OFF_MAX DMR_RPT_MS(1)           /* a burst this far off the clock is another signal */

static int32_t since(uint32_t now, uint32_t then)
{
    return (int32_t)(now - then);
}

/* @t against the frames of @t0, -FRAME/2 .. FRAME/2 */
static int32_t off_frame(uint32_t t, uint32_t t0)
{
    int32_t d = since(t, t0) % (int32_t)FRAME;

    if (d > (int32_t)FRAME / 2)
        d -= (int32_t)FRAME;
    else if (d <= -(int32_t)FRAME / 2)
        d += (int32_t)FRAME;
    return d;
}

void dmr_rpt_wake_make(uint8_t out[12], uint32_t bs, uint32_t src)
{
    uint8_t d[10] = {
        0xB8, 0, 0, 0,                  /* LB 1, PF 0, CSBKO 111000; FID 0; reserved */
        (uint8_t)(bs >> 16 & 0xFF), (uint8_t)(bs >> 8 & 0xFF), (uint8_t)(bs & 0xFF),
        (uint8_t)(src >> 16 & 0xFF), (uint8_t)(src >> 8 & 0xFF), (uint8_t)(src & 0xFF),
    };

    dmr_crc_ccitt_make(d, DMR_MASK_CSBK, out);
}

void dmr_rpt_forget(struct dmr_rpt *r)
{
    r->state = DMR_RPT_OFF;
    r->heard = 0;
    r->agree = 0;
    r->rx_cc = -1;
    r->at = -1;
}

static void to(struct dmr_rpt *r, int state, uint32_t now)
{
    r->state = state;
    r->since = now;
}

void dmr_rpt_begin(struct dmr_rpt *r, uint8_t cc, uint8_t ts, uint32_t now)
{
    r->cc = cc;
    r->ts = ts & 1;
    r->wakes = 0;
    r->at = -1;                         /* read again, for this slot, for this key-up */
    to(r, DMR_RPT_LISTEN, now);
}

void dmr_rpt_end(struct dmr_rpt *r)
{
    r->state = DMR_RPT_OFF;
}

void dmr_rpt_burst(struct dmr_rpt *r, uint32_t t, int tact, uint8_t at, uint8_t tc, int cc)
{
    if (r->state == DMR_RPT_GO)
        return;                         /* sending: the clock is held */
    if (r->heard && since(t, r->last) > (int32_t)DMR_RPT_FRESH) {
        r->agree = 0;                   /* a gap: perhaps another repeater */
        r->rx_cc = -1;
        r->at = -1;
    }
    r->heard = 1;
    r->last = t;
    if (cc >= 0) {
        if (r->rx_cc >= 0 && r->rx_cc != cc)
            r->agree = 0;
        r->rx_cc = cc;
    }
    if (!tact)
        return;
    {
        uint32_t t1 = tc ? t - DMR_RPT_SLOT : t;        /* timeslot 1's burst */
        int32_t off = off_frame(t1, r->t0);

        if (r->agree && off <= (int32_t)OFF_MAX && off >= -(int32_t)OFF_MAX) {
            if (r->agree < AGREE)
                r->agree++;
        } else {
            r->agree = 1;
            r->at = -1;
        }
        r->t0 = t1;                     /* the newest: no drift gathers */
    }
    if ((tc & 1) == r->ts) {
        r->at = at & 1;
        r->at_t = t;
    }
}

/* a repeater's signal is on the air now */
static int on_air(const struct dmr_rpt *r, uint32_t now)
{
    return r->heard && since(now, r->last) <= (int32_t)DMR_RPT_FRESH;
}

int dmr_rpt_step(struct dmr_rpt *r, uint32_t now, int carrier)
{
    int32_t in = since(now, r->since);

    switch (r->state) {
    case DMR_RPT_LISTEN:
        if (on_air(r, now))
            to(r, DMR_RPT_QUALIFY, now);
        else if (!carrier)
            to(r, DMR_RPT_WAKE, now);
        else if (in >= (int32_t)DMR_RPT_T_CC)
            to(r, DMR_RPT_NOT_DMR, now);
        break;
    case DMR_RPT_WAIT:
        if (on_air(r, now) && since(r->last, r->since) >= 0)
            to(r, DMR_RPT_QUALIFY, now);
        else if (in >= (int32_t)DMR_RPT_T_SYNC) {
            if (carrier)                /* something came up, and it is not DMR */
                to(r, DMR_RPT_NOT_DMR, now);
            else
                to(r, r->wakes < DMR_RPT_WAKES ? DMR_RPT_WAKE : DMR_RPT_NO_ANSWER, now);
        }
        break;
    case DMR_RPT_QUALIFY:
        if (r->rx_cc >= 0 && r->rx_cc != r->cc) {
            to(r, DMR_RPT_OTHER_CC, now);
        } else if (!on_air(r, now)) {
            to(r, DMR_RPT_UNCLEAR, now);        /* gone again */
        } else if (r->rx_cc < 0 || r->agree < AGREE) {
            if (in >= (int32_t)DMR_RPT_T_CC)
                to(r, DMR_RPT_UNCLEAR, now);
        } else if (r->at == 0 && since(now, r->at_t) <= (int32_t)DMR_RPT_FRESH) {
            to(r, DMR_RPT_GO, now);
        } else if (in >= (int32_t)DMR_RPT_T_IDLE) {
            to(r, r->at == 1 ? DMR_RPT_BUSY : DMR_RPT_UNCLEAR, now);
        }
        break;
    default:
        break;
    }
    return r->state;
}

void dmr_rpt_wake_sent(struct dmr_rpt *r, uint32_t now)
{
    if (r->state != DMR_RPT_WAKE)
        return;
    r->wakes++;
    to(r, DMR_RPT_WAIT, now);
}

int dmr_rpt_slot(const struct dmr_rpt *r, uint32_t from, uint32_t *t)
{
    uint32_t s = r->t0 + DMR_RPT_SLOT + (r->ts ? DMR_RPT_SLOT : 0);     /* inbound: one slot later */
    int32_t d;

    if (r->state != DMR_RPT_GO)
        return 0;
    d = since(from, s) % (int32_t)FRAME;
    if (d < 0)
        d += (int32_t)FRAME;
    *t = d ? from + (FRAME - (uint32_t)d) : from;
    return 1;
}
