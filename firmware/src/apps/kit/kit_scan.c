/* Scanning a short list of channels: see kit_scan.h */
#include "kit_scan.h"

#define SETTLE_MS 1000                  /* the radio is where it was sent by then */

void kit_scan_start(struct kit_scan *s, int at, uint32_t now_ms)
{
    s->on = 1;
    s->at = at;
    s->heard = 0;
    s->came = s->last = now_ms;
}

void kit_scan_stop(struct kit_scan *s)
{
    s->on = 0;
}

int kit_scan_turn(struct kit_scan *s, int n, int here, int busy, uint32_t now_ms)
{
    if (!s->on)
        return -1;
    if (here != s->at && now_ms - s->came >= SETTLE_MS) {
        s->on = 0;
        return -1;
    }
    if (busy) {
        s->heard = 1;
        s->last = now_ms;
    }
    if (s->heard ? now_ms - s->last < s->hold_ms : now_ms - s->came < s->dwell_ms)
        return -1;
    kit_scan_start(s, (s->at + 1) % n, now_ms);
    return s->at;
}

int kit_scan_next(int n, int at, uint32_t off)
{
    for (int k = 1; k < n; k++)
        if (!(off >> (at + k) % n & 1))
            return (at + k) % n;
    return at;
}
