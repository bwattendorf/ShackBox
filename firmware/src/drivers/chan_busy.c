/* Is the channel free, as far as the receiver can tell: see chan_busy.h */
#include "chan_busy.h"
#include "radio.h"
#include "tx_guard.h"

void chan_busy_step(struct chan_busy *b, const struct chan_in *i, int *carrier, int *cc)
{
    int dv = RADIO_MODE_DV(i->mode), fm = i->mode == RADIO_FM;
    int known = (fm ? i->sql > 0 : i->sql >= CHAN_SQL_MID) && i->s >= 0;
    int sig = fm ? i->fm_open : known && i->s > 0;

    *carrier = *cc = TXG_AIR_UNKNOWN;
    if (!i->on || !b->was_on || i->hz != b->hz || i->mode != b->mode || i->own != b->own) {
        b->was_on = i->on;              /* listened to from here */
        b->hz = i->hz;
        b->mode = i->mode;
        b->own = i->own;
        b->since = i->ms;
        b->bursts = i->bursts;
        b->reads = i->reads;
        b->held = b->own_held = b->any_held = b->live = 0;
        return;
    }
    if (i->reads != b->reads) {
        b->reads = i->reads;
        b->read_at = i->ms;
        b->live = 1;
    } else if (b->live && i->ms - b->read_at >= CHAN_STALE_MS) {
        b->live = 0;                    /* they stopped: what the squelch says is old */
    }
    if (sig || (dv && i->call)) {
        b->held = 1;
        b->busy_at = i->ms;
    } else if (!dv || i->ms - b->busy_at >= CHAN_DV_HOLD_MS) {
        b->held = 0;
    }
    if (b->held)
        *carrier = TXG_AIR_BUSY;
    else if (b->live && known && i->ms - b->since >= CHAN_LISTEN_MS)
        *carrier = TXG_AIR_FREE;

    if (i->mode != RADIO_DMR || !i->decodes || i->own < 0 || i->own > CHAN_CC_MAX)
        return;
    if (i->bursts != b->bursts) {
        b->bursts = i->bursts;
        b->any_held = 1;
        b->any_at = i->ms;
        if (i->cc == i->own) {
            b->own_held = 1;
            b->own_at = i->ms;
        }
    }
    if (b->any_held && i->ms - b->any_at >= CHAN_CC_HOLD_MS)
        b->any_held = 0;
    if (b->own_held && i->ms - b->own_at >= CHAN_CC_HOLD_MS)
        b->own_held = 0;
    if (b->own_held)
        *cc = TXG_AIR_BUSY;
    else if (b->live && i->s >= 0 && i->ms - b->since >= CHAN_CC_LISTEN_MS && (!b->held || b->any_held))
        *cc = TXG_AIR_FREE;             /* nothing there, or another's color code */
}
