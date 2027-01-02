/* The receiver's readings dated: see rx_look.h */
#include "board.h"
#include "rx_look.h"

void rx_look_turn(struct rx_look *l, const struct rx_look_at *a)
{
    int gap = !l->known || a->now - l->ran > RX_LOOK_GAP_MS * TICKS_PER_MS;

    if (gap || a->hz != l->hz || a->mode != l->mode || a->band != l->band) {
        l->jump = gap || a->mode != l->mode || a->band != l->band;
        l->hz = a->hz;
        l->mode = a->mode;
        l->band = a->band;
        l->from = l->at = a->now;
        l->there = (int8_t)(a->sent != 0);      /* there already: another mode, the same place */
        l->late = 0;
        l->known = 1;
        l->sent_ms = a->sent ? 0 : -1;
    } else if (!l->there && a->sent) {
        l->there = 1;
        l->at = a->sent_at;
        l->sent_ms = (int)((a->sent_at - l->from) / TICKS_PER_MS);
    } else if (l->there && a->now - l->at > RX_LOOK_LONG_MS * TICKS_PER_MS) {
        l->late = 1;                            /* kept, so ticks() going round never makes it new */
    }
    l->ran = a->now;
}

int rx_look_there(const struct rx_look *l, uint32_t asked)
{
    int32_t d = (int32_t)(asked - l->at);

    if (!l->there)
        return -1;
    if (l->late)
        return RX_LOOK_LONG_MS;
    return d < 0 ? -1 : (int)((uint32_t)d / TICKS_PER_MS);
}
