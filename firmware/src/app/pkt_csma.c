/* The packet link's channel access: see pkt_csma.h */
#include "pkt_csma.h"

void pkt_csma_init(struct pkt_csma *c, int p, int slot_ms, uint32_t seed)
{
    c->p = (uint8_t)(p < 0 ? 0 : p > 255 ? 255 : p);
    c->slot_ms = (uint16_t)(slot_ms < 10 ? 10 : slot_ms > 1000 ? 1000 : slot_ms);
    c->in_slot = 0;
    c->rng = seed ? seed : 1;
}

static int draw(struct pkt_csma *c)     /* 0..255 (xorshift32) */
{
    uint32_t x = c->rng;

    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    c->rng = x;
    return (int)(x >> 24);
}

int pkt_csma_poll(struct pkt_csma *c, int busy, int want, uint32_t dt_ms)
{
    if (busy || !want) {
        c->in_slot = 0;                 /* a whole clear slot from when it clears */
        return 0;
    }
    c->in_slot += dt_ms;
    if (c->in_slot < c->slot_ms)
        return 0;
    c->in_slot = 0;                     /* a slot's end: send with p, else wait another */
    return draw(c) <= c->p;
}

int pkt_dcd(int squelch_open, int hearing, uint32_t since_frame_ms)
{
    return squelch_open || hearing || since_frame_ms <= PKT_DCD_HOLD_MS;
}
